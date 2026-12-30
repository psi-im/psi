// SPDX-License-Identifier: GPL-2.0-or-later
#include "../mediaruntime.h"
#include <QCoreApplication>

static void check(bool ok, const char *message)
{
    if (!ok)
        qFatal("%s", message);
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    MediaRuntime     runtime;
    int              starts = 0, stops = 0;
    bool             fail  = false;
    auto             start = [&] {
        ++starts;
        check(!runtime.acquire(), "Recursive startup");
        return !fail;
    };
    auto stop = [&] { ++stops; };

    check(!runtime.enabled() && !runtime.acquire(), "Disabled provider started");
    runtime.enable(start, stop);
    for (int i = 0; i < 1000; ++i)
        check(runtime.enabled() && !runtime.running(), "Caps changed while idle");
    check(!starts, "Query started the provider");

    auto settings    = runtime.acquire();
    auto outgoing    = runtime.acquire();
    auto incomingPad = runtime.acquire();
    check(settings && outgoing && incomingPad && starts == 1, "Consumers did not share a provider");
    settings.reset();
    outgoing.reset();
    app.processEvents();
    check(!stops, "Stopped a live RTP pad");
    incomingPad.reset();
    check(!stops, "Stopped in a media callback");
    auto next = runtime.acquire();
    app.processEvents();
    check(starts == 1 && !stops, "Stale teardown stopped the next call");
    next.reset();
    app.processEvents();
    check(stops == 1 && runtime.enabled() && !runtime.running(), "Idle monitor or missing caps");

    fail = true;
    check(!runtime.acquire() && !runtime.running() && runtime.enabled(), "Failure poisoned capabilities");
    fail       = false;
    auto retry = runtime.acquire();
    check(retry && starts == 3, "Retry failed");
    runtime.disable();
    check(!runtime.enabled() && !runtime.acquire() && stops == 1, "Disabled during a live call");
    retry.reset();
    app.processEvents();
    check(stops == 2 && !runtime.running(), "Disabled provider was not retired");

    runtime.enable(start, stop);
    runtime.acquire();
    runtime.disable();
    app.processEvents();
    check(stops == 3, "Shutdown raced queued release");
}
