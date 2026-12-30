// SPDX-License-Identifier: GPL-2.0-or-later
#include "idle.h"
#include <QGuiApplication>
#include <QTimer>
#include <cstdio>

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    Idle            idle;
    int             tick    = 0;
    int             seconds = -1;
    QObject::connect(&idle, &Idle::secondsIdle, [&](int value) { seconds = value; });
    QObject::connect(&idle, &Idle::idleUnavailable, [&] { seconds = -1; });
    idle.start();
    if (!idle.usingPlatform())
        return 1;

    QTimer timer;
    timer.setTimerType(Qt::PreciseTimer);
    QObject::connect(&timer, &QTimer::timeout, [&] {
        ++tick;
        // Exercise the real check between regular five-second polls.
        idle.start();
        QMetaObject::invokeMethod(&idle, "doCheck", Qt::DirectConnection);
        std::printf("%d %d\n", tick, seconds);
        std::fflush(stdout);
        if (tick == 31) {
            idle.stop();
            idle.start();
        }
        if (tick == 37)
            app.quit();
    });
    timer.start(1000);
    return app.exec();
}
