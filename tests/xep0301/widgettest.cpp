// SPDX-License-Identifier: GPL-2.0-or-later
#include "rtt/rttchatwidget.h"
#include <QApplication>
#include <iostream>
#include <stdexcept>
using namespace PsiRtt;
int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    int checks = 0;
    const auto check = [&checks](bool value, const char *description) {
        ++checks; if (!value) throw std::runtime_error(description);
    };
    try {
        ChatContext context { QStringLiteral("bob@example.test/desktop"), true, false, true, true };
        QString draft = QStringLiteral("private");
        QString sentPeer;
        std::vector<Packet> sent;
        ChatWidget widget({ [&] { return context; }, [&] { return draft; },
                            [&](const QString &peer, const Packet &p) { sentPeer = peer; sent.push_back(p); return true; } });
        widget.poll(); check(sent.empty(), "default opt out");
        widget.enableSharing(true); widget.poll();
        check(sent.size() == 2 && sent[0].event == Event::Init && sent[1].event == Event::New, "explicit activation");
        context.encrypted = true; widget.poll();
        check(!widget.sharing() && sent.size() == 2, "encryption disables without leaking");
        context.encrypted = false; widget.poll();
        check(!widget.sharing(), "no automatic reactivation after encryption");
        widget.enableSharing(true); context.peer = QStringLiteral("bob@example.test/phone"); widget.poll();
        check(!widget.sharing(), "resource switch revokes consent");
        const auto first = QStringLiteral("bob@example.test/desktop");
        const auto second = QStringLiteral("bob@example.test/phone");
        widget.receive(first, Packet { Event::New, 1, { { Kind::Insert, U"A\U0001f600B", {}, 1 } } }, false);
        widget.receive(second, Packet { Event::New, 45, { { Kind::Insert, U"independent", {}, 1 } } }, false);
        check(widget.previewText().contains(qString(U"A\U0001f600B")) && widget.previewText().contains("independent"), "separate resources");
        widget.receive(first, Packet { Event::Edit, 2, { { Kind::Erase, {}, 2, 1 } } }, false);
        check(widget.previewText().contains("AB") && !widget.previewText().contains(qString(U"\U0001f600")), "code point erase");
        widget.receive(first, {}, true);
        check(!widget.previewText().contains(first) && widget.previewText().contains(second), "body clears only sender resource");
        widget.receive(second, Packet { Event::Cancel, 0, {} }, false);
        check(widget.previewText().isEmpty() && !widget.sharing(), "remote cancel");
        widget.enableSharing(true); context.connected = false; widget.poll();
        check(!widget.sharing() && widget.previewText().isEmpty(), "disconnect clears state");
        context.connected = true; context.supported = false; widget.poll(); widget.enableSharing(true);
        check(!widget.sharing(), "no advertised or implicit capability");
        widget.receive(context.peer, Packet { Event::Init, 0, {} }, false); widget.poll();
        check(!widget.sharing(), "incoming init never opts user in");
        widget.enableSharing(true); check(widget.sharing(), "implicit capability permits explicit opt in");
        context.eligible = false; widget.poll();
        check(!widget.sharing(), "correction or command mode blocks RTT");
        widget.reset(); context.eligible = true; context.supported = true;
        draft = qString(U"e\u0301\r\nX"); sent.clear(); widget.enableSharing(true); widget.poll();
        Receiver receiver; for (const auto &packet : sent) receiver.receive(packet);
        check(receiver.text() == U"\u00e9\nX", "NFC and line-end preprocessing before diffs");
        widget.reset(); context.supported = false; widget.poll();
        for (int i = 0; i < 8; ++i)
            widget.receive(QStringLiteral("bob@example.test/unknown%1").arg(i), Packet { Event::Unknown, 0, {} }, false);
        widget.receive(context.peer, Packet { Event::Init, 0, {} }, false);
        widget.enableSharing(true);
        check(widget.sharing(), "ignored events cannot consume resource slots");
        widget.reset(); context.peer = QStringLiteral("bob@example.test"); context.supported = false; widget.poll();
        const auto live = QStringLiteral("bob@example.test/live");
        widget.receive(live, Packet { Event::New, 9, { { Kind::Insert, U"live", {}, 1 } } }, false);
        widget.enableSharing(true);
        check(widget.sharing() && sentPeer == live, "implicit discovery resolves a bare conversation");
        check(widget.previewText().contains(QStringLiteral("live")), "implicit resource promotion preserves draft");
        std::cout << "PASS: " << checks << " native ChatWidget policy checks\n";
    } catch (const std::exception &error) { std::cerr << "FAIL: " << error.what() << '\n'; return 1; }
}
