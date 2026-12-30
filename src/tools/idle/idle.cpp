/*
 * idle.cpp - detect desktop idle time
 * Copyright (C) 2003  Justin Karneges
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 */

#include "idle.h"

#include <QCursor>
#include <QElapsedTimer>
#include <QTimer>
#include <memory>

class Idle::Private {
public:
    std::shared_ptr<IdlePlatform> platform;
    QPoint                        lastMousePos;
    QElapsedTimer                 idleSince;
    QElapsedTimer                 startTime;
    QTimer                        checkTimer;
};

Idle::Idle() : d(new Private) { connect(&d->checkTimer, &QTimer::timeout, this, &Idle::doCheck); }

Idle::~Idle()
{
    stop();
    delete d;
}

bool Idle::isActive() const { return d->checkTimer.isActive(); }
bool Idle::usingPlatform() const { return d->platform != nullptr; }

void Idle::start()
{
    if (isActive())
        return;

    // OS hooks are shared only while there are active consumers.
    static std::weak_ptr<IdlePlatform> shared;
    d->platform = shared.lock();
    if (!d->platform) {
        auto candidate = std::make_shared<IdlePlatform>();
        if (candidate->init()) {
            d->platform = candidate;
            shared      = candidate;
        }
    }
    if (!d->platform) {
        d->lastMousePos = QCursor::pos();
        d->idleSince.start();
    }
    d->startTime.start();
    d->checkTimer.start(5000);
}

void Idle::stop()
{
    if (!isActive())
        return;
    d->checkTimer.stop();
    d->platform.reset();
}

void Idle::doCheck()
{
    if (!isActive())
        return;
    if (d->platform) {
        const int seconds = d->platform->secondsIdle();
        if (seconds < 0) {
            emit idleUnavailable();
            return;
        }
        emit secondsIdle(int(qMin<qint64>(seconds, d->startTime.elapsed() / 1000)));
        return;
    }
    const auto pos = QCursor::pos();
    if (pos != d->lastMousePos) {
        d->lastMousePos = pos;
        d->idleSince.restart();
    }
    emit secondsIdle(int(d->idleSince.elapsed() / 1000));
}
