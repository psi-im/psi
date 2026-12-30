// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QObject>
#include <QPointer>
#include <QTimer>
#include <functional>
#include <memory>

// GUI-thread lifetime shared by all accounts, settings pages and RTP pads.
// A lease keeps the provider alive, never a capabilities query.
class MediaRuntime : public QObject {
public:
    using Lease = std::shared_ptr<const void>;

    bool enabled() const { return bool(start_); }
    bool running() const { return running_; }

    void enable(std::function<bool()> start, std::function<void()> stop)
    {
        start_ = std::move(start);
        stop_  = std::move(stop);
    }

    void disable()
    {
        start_ = {};
        stopIfIdle();
    }

    Lease acquire()
    {
        if (!enabled() || starting_)
            return {};
        if (auto lease = lease_.lock())
            return lease;
        if (!running_) {
            starting_ = true;
            running_  = start_();
            starting_ = false;
            if (!running_)
                return {};
        }
        // Never destroy GStreamer in a provider callback or halfway through
        // an RTP destructor. A new consumer in the same turn cancels teardown.
        Lease lease(this, [guard = QPointer<MediaRuntime>(this)](const void *) {
            if (guard)
                QTimer::singleShot(0, guard, &MediaRuntime::stopIfIdle);
        });
        lease_ = lease;
        return lease;
    }

private:
    void stopIfIdle()
    {
        if (running_ && lease_.expired()) {
            running_ = false;
            stop_();
        }
    }

    std::function<bool()>     start_;
    std::function<void()>     stop_;
    std::weak_ptr<const void> lease_;
    bool                      starting_ = false;
    bool                      running_  = false;
};
