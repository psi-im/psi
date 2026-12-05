// SPDX-License-Identifier: GPL-2.0-or-later
#include "rtt/rttsession.h"
#include <iostream>
#include <random>
#include <stdexcept>
using namespace PsiRtt;
static int checks = 0;
static void check(bool passed, const char *description)
{
    ++checks;
    if (!passed) throw std::runtime_error(description);
}
static Packet textPacket(Event event, std::uint32_t seq, std::u32string text)
{
    return { event, seq, { { Kind::Insert, std::move(text), {}, 1 } } };
}
int main()
{
    try {
        Receiver r;
        check(r.receive(textPacket(Event::Edit, 0, U"orphan")) == Result::OutOfSync, "orphan edit");
        check(r.receive(textPacket(Event::New, 42, U"A\U0001f600B")) == Result::Applied, "new");
        r.receive({ Event::Edit, 43, { { Kind::Erase, {}, 2, 1 } } });
        check(r.text() == U"AB", "erase one supplementary code point");
        r.receive({ Event::Edit, 44, { { Kind::Insert, U"e\u0301", 1, 1 } } });
        check(r.text() == U"Ae\u0301B", "combining code points preserved");
        const auto beforeGap = r.text();
        check(r.receive(textPacket(Event::Edit, 46, U"lost")) == Result::OutOfSync, "gap");
        check(r.text() == beforeGap, "gap preserves draft");
        check(r.receive(textPacket(Event::Edit, 45, U"late")) == Result::OutOfSync, "ignore until reset");
        r.receive(textPacket(Event::Reset, 99, U"recovered"));
        check(r.text() == U"recovered" && r.synchronized(), "reset replaces draft");
        check(r.receive(textPacket(Event::Edit, 99, U"duplicate")) == Result::OutOfSync, "duplicate rejected");
        r.receive(textPacket(Event::New, 0, U"AB"));
        r.receive({ Event::Edit, 1, { { Kind::Insert, U"C", 99999, 1 }, { Kind::Insert, U"X", -2, 1 },
                                    { Kind::Erase, {}, -1, 500 }, { Kind::Erase, {}, {}, -3 } } });
        check(r.text() == U"XABC", "clip positions and negative count");
        r.receive({ Event::Edit, 2, { { Kind::Erase, {}, 2, 99999 }, { Kind::Wait, {}, {}, 999999 } } });
        check(r.text() == U"BC", "excess erase and waits");
        r.receive({ Event::Unknown, 0, {} });
        check(r.text() == U"BC", "unknown event ignored");
        r.receive({ Event::Init, 0, {} });
        check(r.text() == U"BC", "init does not erase existing text");
        r.receive({ Event::Cancel, 0, {} });
        check(r.text().empty() && !r.synchronized(), "cancel clears transient state");
        r.receive(textPacket(Event::New, MaxSequence, U"wrap"));
        check(r.receive(textPacket(Event::Edit, 0, U"!")) == Result::OutOfSync, "no implicit edit rollover");
        r.receive(textPacket(Event::Reset, 0, U"wrap!"));
        check(r.text() == U"wrap!", "explicit new baseline at boundary");
        r.finish(); // Ordinary body is authoritative; host appends that exactly once.
        check(r.text().empty() && !r.synchronized(), "body clears draft");
        r.receive(textPacket(Event::New, 0, U"safe"));
        check(r.receive(textPacket(Event::Edit, 1, std::u32string(MaxText + 1, U'x'))) == Result::Rejected,
              "bound hostile allocation");
        check(r.text() == U"safe" && !r.synchronized(), "reject transactionally");
        check(!validText(std::u32string(1, char32_t(0xd800))), "reject surrogate scalar");
        check(!validText(std::u32string(1, char32_t(0))), "reject XML null");

        Sender a(123), b(456);
        Receiver atA, atB;
        check(!a.update(U"private", 0), "default opt out");
        a.setPolicy(true, false, false);
        check(!a.update(U"private", 0), "capability gate");
        a.setPolicy(true, true, true);
        check(!a.update(U"private", 0), "encryption gate");
        a.setPolicy(true, true, false);
        b.setPolicy(true, true, false);
        auto p = a.update(U"Hi \U0001f600", 0);
        check(p && p->event == Event::New, "first draft starts new");
        atB.receive(*p);
        check(atB.text() == U"Hi \U0001f600", "Alice to Bob");
        check(!a.update(U"Hi Bob", 699), "700ms throttle");
        p = a.update(U"Hi Bob", 700);
        atB.receive(*p);
        check(atB.text() == U"Hi Bob", "replace draft span");
        check(!a.update(U"Hi Bob", 1400), "no idle traffic");
        atA.receive(*b.update(U"Hello Alice", 0));
        check(atA.text() == U"Hello Alice" && atB.text() == U"Hi Bob", "independent bidirectional peers");
        // Drop one packet, then verify refresh repairs synchronization.
        a.update(U"Hi Bob!", 1400);
        atB.receive(*a.update(U"Hi Bob!!", 2100));
        check(!atB.synchronized() && atB.text() == U"Hi Bob", "dropped packet detected");
        p = a.update(U"Hi Bob!!!", 10500);
        check(p && p->event == Event::Reset, "ten second refresh during edits");
        atB.receive(*p);
        check(atB.synchronized() && atB.text() == U"Hi Bob!!!", "refresh recovery");
        atB.receive(*a.update(U"", 11200));
        check(atB.text().empty(), "delete entire draft");
        a.setPolicy(true, true, true);
        check(!a.update(U"secret", 12000), "policy rechecked during conversation");
        a.setPolicy(true, true, false);
        p = a.update(U"fresh", 12000);
        check(p && p->event == Event::New, "policy change resets session");
        a.finish(); atB.finish();
        p = a.update(U"next", 12001);
        check(p && p->event == Event::New, "next committed message starts new");
        check(!a.update(std::u32string(MaxText + 1, U'x'), 13000), "sender text limit");
        Sender boundary(MaxSequence); boundary.setPolicy(true, true, false);
        Receiver boundaryReceiver;
        boundaryReceiver.receive(*boundary.update(U"last", 0));
        p = boundary.update(U"first", 700);
        check(p && p->event == Event::Reset && p->sequence == 0, "sender resets at 31-bit boundary");
        check(boundaryReceiver.receive(*p) == Result::Applied && boundaryReceiver.text() == U"first", "boundary recovery");

        // Deterministic randomized editing covers replacement spans and Unicode
        // independently of the sender's diff: receiver must match the source.
        Sender sender(987); Receiver receiver;
        sender.setPolicy(true, true, false);
        std::mt19937 random(301);
        const std::u32string alphabet = U"ab <>&\n\U0001f600\u0301\u05d0\u4e2d";
        std::u32string source;
        for (int i = 0; i < 10000; ++i) {
            const auto position = source.empty() ? 0 : random() % (source.size() + 1);
            if (!source.empty() && random() % 3 == 0)
                source.erase(std::min(position, source.size() - 1), 1);
            else
                source.insert(position, 1, alphabet[random() % alphabet.size()]);
            auto packet = sender.update(source, std::int64_t(i) * SendInterval);
            if (packet) check(receiver.receive(*packet) == Result::Applied, "random packet applies");
            check(receiver.text() == source, "random source equals receiver");
        }
        std::cout << "PASS: " << checks << " checks; 10000 deterministic Unicode edits; two independent peers\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << "FAIL after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
