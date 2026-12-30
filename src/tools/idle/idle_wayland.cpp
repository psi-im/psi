// SPDX-License-Identifier: MIT
// Adapted from MatterLeast WaylandIdleSource.
#include "idle_wayland.h"

#include "ext-idle-notify-v1-client.h"
#include <QElapsedTimer>
#include <QTimer>
#include <algorithm>
#include <cerrno>
#include <cstring>
#include <memory>
#include <poll.h>
#include <wayland-client.h>

namespace {
// Use an independent connection, not Qt's private Wayland API or its event
// queue. All dispatch is nonblocking on the existing one-second sample timer.
class WaylandIdle {
public:
    WaylandIdle()
    {
        clock.start();
        QObject::connect(&timer, &QTimer::timeout, &timer, [this] { sample(clock.elapsed()); });
        timer.start(1000);
        sample(0);
    }

    int seconds()
    {
        const auto now = clock.elapsed();
        sample(now);
        if (!_confirmed || _lastSync < 0 || now - _lastSync > 2500)
            return -1;
        // The first idled event gives a lower bound, never a pre-start timestamp.
        if (_idleSince >= 0)
            return int((now - _idleSince + WatchTimeoutMs) / 1000);
        return 0;
    }

    ~WaylandIdle() { reset(); }

private:
    static constexpr int WatchTimeoutMs = 1000;
    QElapsedTimer        clock;
    QTimer               timer;
    bool                 _confirmed = false;
    qint64               _idleSince = -1;

    void sample(qint64 now)
    {
        _now = now;
        if (!_display) {
            if (now < _retryAt)
                return;
            _display = wl_display_connect(nullptr);
            if (!_display) {
                _retryAt = now + RetryMs;
                return;
            }
            _connectedAt = now;
            _registry    = wl_display_get_registry(_display);
            if (!_registry) {
                reset();
                return;
            }
            static const wl_registry_listener listener { global, removed };
            wl_registry_add_listener(_registry, &listener, this);
        }

        if (now - (_lastSync >= 0 ? _lastSync : _connectedAt) > 5000 || !pump() || _invalid) {
            reset();
            return;
        }
        // A sync is also a liveness fence: a hung or disconnected compositor
        // must not leave the last "active" state valid indefinitely.
        if (!_sync) {
            if (!verifyIdle()) {
                reset();
                return;
            }
            _sync = wl_display_sync(_display);
            if (!_sync) {
                reset();
                return;
            }
            _syncObservesWatch = _notification != nullptr;
            static const wl_callback_listener listener { synced };
            wl_callback_add_listener(_sync, &listener, this);
        }
        if (wl_display_flush(_display) < 0 && errno != EAGAIN) {
            reset();
            return;
        }
    }

    static constexpr int RetryMs = 30000;

    bool pump()
    {
        while (wl_display_prepare_read(_display) != 0) {
            if (wl_display_dispatch_pending(_display) < 0)
                return false;
        }
        if (wl_display_flush(_display) < 0 && errno != EAGAIN) {
            wl_display_cancel_read(_display);
            return false;
        }
        pollfd    fd { wl_display_get_fd(_display), POLLIN, 0 };
        const int ready = poll(&fd, 1, 0);
        if (ready < 0 || (fd.revents & (POLLERR | POLLHUP | POLLNVAL))) {
            wl_display_cancel_read(_display);
            return ready < 0 && errno == EINTR;
        }
        if (ready > 0 && (fd.revents & POLLIN)) {
            if (wl_display_read_events(_display) < 0)
                return false;
        } else {
            wl_display_cancel_read(_display);
        }
        return wl_display_dispatch_pending(_display) >= 0;
    }

    void reset()
    {
        // The connection is dedicated to this source. Destroy local proxies
        // without sending requests to a possibly broken compositor.
        if (_sync)
            wl_proxy_destroy(reinterpret_cast<wl_proxy *>(_sync));
        if (_probe)
            wl_proxy_destroy(reinterpret_cast<wl_proxy *>(_probe));
        if (_notification)
            wl_proxy_destroy(reinterpret_cast<wl_proxy *>(_notification));
        if (_notifier)
            wl_proxy_destroy(reinterpret_cast<wl_proxy *>(_notifier));
        if (_seat)
            wl_proxy_destroy(reinterpret_cast<wl_proxy *>(_seat));
        if (_registry)
            wl_proxy_destroy(reinterpret_cast<wl_proxy *>(_registry));
        if (_display)
            wl_display_disconnect(_display);
        _display      = nullptr;
        _registry     = nullptr;
        _seat         = nullptr;
        _notifier     = nullptr;
        _notification = nullptr;
        _probe        = nullptr;
        _probeSince   = -1;
        _sync         = nullptr;
        _seatName = _notifierName = 0;
        _lastSync                 = -1;
        _syncObservesWatch        = false;
        _invalid                  = false;
        _confirmed                = false;
        _idleSince                = -1;
        _retryAt                  = _now + RetryMs;
    }

    // KWin v1 can leave a notification latched in the idle state when an
    // inhibitor starts, even across input. Keep listening for resumed while
    // a second, initially active watch checks whether the seat is still idle.
    // A fresh watch that stays active during playback replaces the stale one.
    bool verifyIdle()
    {
        if (!_notification || ext_idle_notifier_v1_get_version(_notifier) >= 2)
            return true;
        if (_probe) {
            if (_idleSince < 0) {
                ext_idle_notification_v1_destroy(_probe);
                _probe = nullptr;
            } else if (_probeSince >= 0 && _now - _probeSince >= 2 * WatchTimeoutMs) {
                ext_idle_notification_v1_destroy(_notification);
                _notification = _probe;
                _probe        = nullptr;
                _idleSince    = -1;
            }
        } else if (_idleSince >= 0) {
            _probe = ext_idle_notifier_v1_get_idle_notification(_notifier, WatchTimeoutMs, _seat);
            if (!_probe)
                return false;
            _probeSince = -1;
            listen(_probe);
        }
        return true;
    }

    void listen(ext_idle_notification_v1 *watch)
    {
        static const ext_idle_notification_v1_listener listener { idled, resumed };
        ext_idle_notification_v1_add_listener(watch, &listener, this);
    }

    void arm()
    {
        if (_notification || !_seat || !_notifier)
            return;
        if (ext_idle_notifier_v1_get_version(_notifier)
            >= EXT_IDLE_NOTIFIER_V1_GET_INPUT_IDLE_NOTIFICATION_SINCE_VERSION) {
            _notification = ext_idle_notifier_v1_get_input_idle_notification(_notifier, WatchTimeoutMs, _seat);
        } else {
            // v1 includes compositor inhibitors, e.g. a visible video player.
            _notification = ext_idle_notifier_v1_get_idle_notification(_notifier, WatchTimeoutMs, _seat);
        }
        if (!_notification) {
            _invalid = true;
            return;
        }

        listen(_notification);
    }

    static void global(void *data, wl_registry *registry, uint32_t name, const char *interface, uint32_t version)
    {
        auto &self = *static_cast<WaylandIdle *>(data);
        if (!self._seat && std::strcmp(interface, wl_seat_interface.name) == 0) {
            self._seat     = static_cast<wl_seat *>(wl_registry_bind(registry, name, &wl_seat_interface, 1));
            self._seatName = name;
            // We never obtain input devices or inspect input events.
            static const wl_seat_listener listener { [](void *, wl_seat *, uint32_t) { },
                                                     [](void *, wl_seat *, const char *) { } };
            if (self._seat)
                wl_seat_add_listener(self._seat, &listener, &self);
        } else if (!self._notifier && std::strcmp(interface, ext_idle_notifier_v1_interface.name) == 0) {
            self._notifier = static_cast<ext_idle_notifier_v1 *>(
                wl_registry_bind(registry, name, &ext_idle_notifier_v1_interface, std::min(version, uint32_t(2))));
            self._notifierName = name;
        }
        self.arm();
    }

    static void removed(void *data, wl_registry *, uint32_t name)
    {
        auto &self = *static_cast<WaylandIdle *>(data);
        if (name == self._seatName || name == self._notifierName)
            self._invalid = true;
    }

    static void synced(void *data, wl_callback *callback, uint32_t)
    {
        auto &self = *static_cast<WaylandIdle *>(data);
        wl_callback_destroy(callback);
        self._sync     = nullptr;
        self._lastSync = self._now;
        if (self._probe && self._probeSince < 0)
            self._probeSince = self._now;
        if (self._syncObservesWatch)
            self._confirmed = true;
        if (!self._notification)
            self._invalid = true; // No idle protocol or usable seat.
    }

    static void idled(void *data, ext_idle_notification_v1 *watch)
    {
        auto &self = *static_cast<WaylandIdle *>(data);
        if (watch == self._probe) {
            // Confirm continuity without changing the original threshold time.
            ext_idle_notification_v1_destroy(watch);
            self._probe = nullptr;
        } else {
            self._idleSince = self._now;
        }
    }

    static void resumed(void *data, ext_idle_notification_v1 *) { static_cast<WaylandIdle *>(data)->_idleSince = -1; }

    wl_display               *_display      = nullptr;
    wl_registry              *_registry     = nullptr;
    wl_seat                  *_seat         = nullptr;
    ext_idle_notifier_v1     *_notifier     = nullptr;
    ext_idle_notification_v1 *_notification = nullptr;
    ext_idle_notification_v1 *_probe        = nullptr;
    qint64                    _probeSince   = -1;
    wl_callback              *_sync         = nullptr;
    uint32_t                  _seatName = 0, _notifierName = 0;
    qint64                    _now = 0, _retryAt = 0, _connectedAt = 0, _lastSync = -1;
    bool                      _syncObservesWatch = false, _invalid = false;
};

} // namespace

std::function<int()> makeWaylandIdleReader()
{
    return [reader = std::make_shared<WaylandIdle>()] { return reader->seconds(); };
}
