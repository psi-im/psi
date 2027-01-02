// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QObject>
#include <QTimer>
#include <functional>
#include <utility>

// One watchdog per stream. Inbound traffic (including IQ errors and SM
// acknowledgements) proves liveness. Writing to a TCP buffer does not.
class ConnectionHealth : public QObject {
public:
    struct Operations {
        std::function<void()> ping;
        std::function<void()> changed;
        std::function<void()> disconnect;
        std::function<bool()> authenticated;
        std::function<bool()> managed;
        std::function<bool(int)> probeSM;
    };

    ConnectionHealth(QObject *parent, Operations operations) : QObject(parent), ops(std::move(operations))
    {
        timer.setSingleShot(true);
        timer.setTimerType(Qt::PreciseTimer);
        connect(&timer, &QTimer::timeout, this, &ConnectionHealth::elapsed);
    }

    bool interrupted() const { return state == Silent || state == Resuming; }

    bool timedOut() const { return state == Silent && !timer.isActive(); }

    void enable(bool on)
    {
        if (enabled == on)
            return;
        enabled = on;
        if (state != Resuming)
            received();
    }

    void received()
    {
        if (state == Resuming && !ops.authenticated())
            return;
        const bool recovered = interrupted();
        state                = Idle;
        if (enabled)
            timer.start(20000);
        else
            timer.stop();
        if (recovered)
            ops.changed();
    }

    void networkChanged(bool offline)
    {
        if (!enabled || state == Resuming || !ops.authenticated())
            return;
        if (state == Idle) {
            const int timeoutMs = offline ? 4000 : 10000;
            // Iris owns the deadline and the unacknowledged queue for SM.
            // Set the state first, as the stream may signal synchronously.
            timer.stop();
            state = ProbingSM;
            if (ops.probeSM && ops.probeSM(timeoutMs))
                return;
            state = Probing;
            timer.start(timeoutMs);
            ops.ping();
        } else if (offline && state == ProbingSM) {
            ops.probeSM(4000);
        } else if (offline && state == Probing && timer.remainingTime() > 4000) {
            timer.start(4000);
        } else if (!offline && state == Silent) {
            // A replacement route can reach the same server.
            ops.ping();
        }
    }

    void resuming()
    {
        // Iris owns the resumable queue and reconnect budget. A quiet
        // resume intentionally does not emit authenticated() a second time.
        state = Resuming;
        timer.start(1000);
        ops.changed();
    }

private:
    void elapsed()
    {
        switch (state) {
        case Idle:
            networkChanged(false);
            break;
        case ProbingSM:
            break;
        case Probing:
            if (ops.managed()) {
                state = Silent;
                // Allow Iris its full SM acknowledgement cycle before falling
                // back to the account reconnect path if SM never takes over.
                timer.start(85000);
                ops.changed();
                break;
            }
            [[fallthrough]];
        case Silent:
            state = Silent;
            ops.disconnect();
            break;
        case Resuming:
            if (ops.authenticated())
                received();
            else
                timer.start(1000);
            break;
        }
    }
    enum State { Idle, ProbingSM, Probing, Silent, Resuming } state = Idle;
    bool       enabled                                   = false;
    QTimer     timer { this };
    Operations ops;
};
