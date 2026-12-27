// SPDX-License-Identifier: GPL-2.0-or-later
#include "../devicepairing.h"
#include <cstdio>
#include <cstdlib>

using namespace MediaDevices;

static void check(bool ok, const char *message)
{
    if (!ok) {
        std::fprintf(stderr, "%s\n", message);
        std::abort();
    }
}

int main()
{
    const Devices calls { { "v4l2src device=/dev/video1", "USB Camera" },
                          { "v4l2src device=\"/dev/video10\"", "USB Camera" } };
    const Devices qt { { "/dev/video10", "USB Camera" }, { "/dev/video1", "USB Camera" } };
    check(counterpart(calls[0].id, calls, qt) == qt[1].id, "Match whole device paths");
    check(counterpart(qt[0].id, qt, calls) == calls[1].id, "Match quoted paths in reverse");
    check(counterpart(calls[0].id, { calls[0] }, { qt[0] }).isEmpty(), "Conflicting paths override identical names");
    check(counterpart("unplugged", calls, qt).isEmpty(), "Do not reassign an absent device");

    const Devices windows { { "wasapi2sink device=\"{0.0.0.00000000}.{ABCD}\"", "Windows" } };
    const Devices endpoints { { "{0.0.0.00000000}.{abcd}", "Qt" } };
    check(counterpart(windows[0].id, windows, endpoints) == endpoints[0].id, "Windows audio endpoint");
    const Devices    audio { { "pulsesrc device=usb.mic", "Studio Mic" }, { "pulsesrc", "Default" } };
    const QByteArray binary("mic\0id", 6);
    const Devices    inputs { { binary, "  STUDIO   mic " }, { "fallback", "Default" } };
    check(resolve({ audio[0].id, { } }, audio, inputs).qt == binary, "Import legacy call preferences");
    check(resolve({ { }, binary }, audio, inputs).calls == audio[0].id, "Resolve a Qt-only preference");
    check(resolve({ audio[1].id, { } }, audio, inputs).qt.isEmpty(), "Do not bind a default alias");
    check(resolve({ { }, { } }, audio, inputs).qt.isEmpty(), "Respect system defaults");
    check(resolve({ audio[0].id, { }, true }, audio, inputs).qt.isEmpty(), "Independent system default");
    check(resolve({ audio[0].id, binary }, audio, { }).qt == binary, "Preserve a disconnected endpoint");
    check(resolve({ audio[0].id, "manual", true }, audio, inputs).qt == "manual", "Preserve separate devices");

    const Devices ambiguous { { "a", "Studio Mic" }, { "b", "Studio Mic" } };
    check(counterpart(binary, inputs, ambiguous).isEmpty(), "Reject duplicate target labels");
    check(counterpart("a", ambiguous, inputs).isEmpty(), "Reject duplicate source labels");
    const Devices exact { { "usb.mic", "Different description" }, { "a", "Studio Mic" } };
    check(counterpart(audio[0].id, audio, exact) == "usb.mic", "Prefer native IDs over labels");
    check(counterpart("a", exact, audio).isEmpty(), "Do not steal a stronger match");
}
