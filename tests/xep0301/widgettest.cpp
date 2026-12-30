// SPDX-License-Identifier: GPL-2.0-or-later
#include "rtt/rttcontroller.h"
#include "rtt/rttsharing.h"
#include <QTemporaryDir>
#include "rtt/rttsendqueue.h"
#include <QApplication>
#include <QEventLoop>
#include <iostream>
#include <stdexcept>
using namespace PsiRtt;
using namespace XMPP::Rtt;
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
        Controller widget({ [&] { return context; }, [&] { return draft; },
                            [&](const QString &peer, const Packet &p) { sentPeer = peer; sent.push_back(p); return true; } });
        widget.poll(); check(sent.empty(), "default opt out");
        {
            using Sharing = ContactSettings::RttSharing;
            QTemporaryDir dir;
            check(dir.isValid(), "temporary profile");
            const QString bare = QStringLiteral("bob@example.test");
            ChatContext c = context;
            bool listed = true;
            int deliveries = 0;
            Controller::Host host { [&] { return c; }, [&] { return draft; },
                [&](const QString &, const Packet &) { ++deliveries; return true; } };
            {
                ContactSettings settings(dir.path(), "alice");
                Controller first(host);
                bindSharing(first, settings, bare, c, [&] { return listed; });
                check(!first.sharing(), "new contacts start opted out");
                first.action()->trigger();
                check(settings.rttSharing(bare) == Sharing::Enabled, "explicit opt-in is remembered");
                first.reset(false);
                check(settings.flush(), "save sharing across logout");
            }
            c.peer = bare + "/phone";
            c.supported = false;
            deliveries = 0;
            {
                ContactSettings settings(dir.path(), "alice");
                Controller second(host);
                bindSharing(second, settings, bare, c, [&] { return listed; });
                check(second.sharing() && !deliveries, "restore across resources without bypassing caps");
                c.supported = true;
                second.poll();
                check(deliveries == 2, "supported resource receives init and new");
                c.encrypted = true;
                second.poll();
                restoreSharing(second, settings, bare, true);
                check(settings.rttSharing(bare) == Sharing::EncryptedOnly, "upgrade remembered policy");
                c.encrypted = false;
                second.poll();
                check(!second.sharing(), "downgrade stops sharing");
            }
            {
                deliveries = 0;
                ContactSettings settings(dir.path(), "alice");
                Controller reopened(host);
                bindSharing(reopened, settings, bare, c, [&] { return listed; });
                check(!reopened.sharing() && !deliveries, "reopening cannot downgrade encrypted consent");
                c.encrypted = true;
                c.encryptedTransport = true;
                reopened.poll();
                restoreSharing(reopened, settings, bare, true);
                check(reopened.sharing() && deliveries == 2, "encrypted sharing resumes when protected");
                auto guard = reopened.deliveryGuard();
                settings.rosterRemoved(bare);
                check(!reopened.sharing() && !guard(), "roster removal revokes outstanding deliveries");
                listed = false;
                reopened.action()->trigger();
                check(reopened.sharing() && settings.rttSharing(bare) == Sharing::Off, "stranger stays session-only");
                reopened.action()->trigger();
                listed = true;
                reopened.action()->trigger();
                check(settings.rttSharing(bare) == Sharing::EncryptedOnly, "protected opt-in");
                reopened.action()->trigger();
                check(settings.rttSharing(bare) == Sharing::Off, "explicit opt-out clears preference");
            }
            ContactSettings after(dir.path(), "alice");
            check(!after.hasRosterSettings(), "no consent after restart");
        }
        int idleContextReads = 0;
        ChatContext idleContext { QStringLiteral("bob@example.test/desktop"), true, false, true, true };
        Controller idle({ [&] { ++idleContextReads; return idleContext; }, [] { return QString(); },
                          [](const QString &, const Packet &) { return true; } });
        const auto readsAfterInit = idleContextReads;
        QEventLoop idleWait;
        QTimer::singleShot(150, &idleWait, &QEventLoop::quit);
        idleWait.exec();
        check(idleContextReads == readsAfterInit, "idle chat does not poll its context");
        widget.enableSharing(true); widget.poll();
        check(sent.size() == 2 && sent[0].event == Event::Init && sent[1].event == Event::New, "explicit activation");
        context.encrypted = true; widget.poll();
        check(widget.sharing() && sent.size() == 2, "encryption pauses without changing choice or leaking");
        context.encrypted = false; widget.poll();
        check(!widget.sharing() && sent.size() == 2, "encrypted consent never resumes in plaintext");
        widget.enableSharing(true);
        check(widget.sharing() && sent.size() == 4, "fresh opt in authorizes plaintext after downgrade");
        check(widget.finalPeer() == context.peer, "final message uses the active RTT resource");
        // Retiring a resource must revoke its data queue and address the new draft separately.
        QString retiredPeer;
        std::function<bool()> retiredGuard;
        ChatContext routeContext = context;
        Controller routed({ [&] { return routeContext; }, [&] { return draft; },
            [](const QString &, const Packet &) { return true; }, {}, {},
            [&](const QString &peer, const QString &, std::function<bool()> guard) {
                retiredPeer = peer;
                retiredGuard = std::move(guard);
            } });
        routed.enableSharing(true);
        const auto oldPeer = routeContext.peer;
        auto oldGuard = routed.deliveryGuard();
        routeContext.peer = QStringLiteral("bob@example.test/phone");
        routed.poll();
        check(!oldGuard() && retiredPeer == oldPeer && retiredGuard && retiredGuard(),
              "old resource is cancelled independently of the new draft");
        check(routed.finalPeer() == routeContext.peer, "final body follows the replacement resource");
        const auto previousCancel = retiredGuard;
        routeContext.peer = oldPeer;
        routed.poll();
        check(!previousCancel(), "late cancel cannot clear a newly resumed resource");
        routeContext.encrypted = true;
        routeContext.encryptedTransport = true;
        routeContext.encryptionMethod = QStringLiteral("test-provider");
        routed.poll();
        oldGuard = routed.deliveryGuard();
        check(oldGuard(), "encrypted RTT delivery active on original resource");
        routeContext.peer = QStringLiteral("bob@example.test/unsupported");
        routeContext.encryptedTransport = false;
        routeContext.supported = false;
        routed.poll();
        check(!oldGuard() && retiredPeer == oldPeer && retiredGuard && retiredGuard(),
              "unsupported replacement resource still permits secure cancellation of old draft");
        check(routed.finalPeer().isEmpty() && routed.sharing(),
              "unsupported replacement pauses sharing without revoking same-contact choice");
        const auto secureCancel = retiredGuard;
        routeContext.encryptionMethod = QStringLiteral("other-provider");
        routed.poll();
        check(!secureCancel(), "method change revokes retired cancellation");
        widget.enableSharing(true); context.peer = QStringLiteral("bob@example.test/phone"); widget.poll();
        check(widget.sharing(), "same-contact resource switch retains local choice");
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
        check(widget.previewText().isEmpty() && widget.sharing(), "remote cancel does not change local choice");
        widget.receive(first, Packet { Event::New, 46, { { Kind::Insert, U"waiting at logout", {}, 1 } } }, false);
        check(!widget.previewText().isEmpty(), "draft visible before graceful logout");
        const auto beforeLogout = widget.deliveryGuard();
        context.connected = false; widget.poll();
        check(!beforeLogout(), "logout revokes pending delivery");
        check(widget.sharing() && widget.previewText().isEmpty(), "disconnect clears transient state but retains choice");
        context.connected = true; context.supported = false; widget.poll(); widget.enableSharing(true);
        sent.clear(); widget.poll();
        check(widget.sharing() && sent.empty(), "choice is allowed before capability but sends nothing");
        widget.enableSharing(false);
        widget.receive(context.peer, Packet { Event::Init, 0, {} }, false); widget.poll();
        check(!widget.sharing(), "incoming init never opts user in");
        widget.enableSharing(true); check(widget.sharing(), "implicit capability permits explicit opt in");
        sent.clear();
        context.eligible = false; widget.poll();
        check(widget.sharing() && sent.size() == 1 && sent.front().event == Event::Cancel,
              "correction or command mode cancels the active draft without sharing text");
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
        widget.peerChanged(live); context.peer = live; widget.poll();
        check(widget.sharing(), "bare to resolved full JID preserves opt in");
        widget.peerChanged(QStringLiteral("bob@example.test")); context.peer = QStringLiteral("bob@example.test");
        widget.receive(live, {}, true); widget.poll();
        check(widget.sharing() && widget.previewText().isEmpty(), "final body and bare normalization retain capability");
        widget.enableSharing(false); widget.poll(); widget.enableSharing(true);
        check(widget.sharing(), "sharing remains available after final body");
        widget.peerChanged(QStringLiteral("bob@example.test/other"));
        context.peer = QStringLiteral("bob@example.test/other"); widget.poll();
        check(widget.sharing(), "different endpoint of same contact retains choice while waiting");
        widget.reset(); context.peer = QStringLiteral("bob@example.test"); context.connected = false;
        context.supported = false; sent.clear(); widget.poll();
        check(widget.sharingControlEnabled(), "control stays enabled while offline without a resource");
        widget.enableSharing(true); widget.poll();
        check(widget.sharing() && sent.empty(), "opt in before connection sends nothing");
        context.connected = true; widget.poll();
        check(widget.sharingControlEnabled() && widget.sharing() && sent.empty(), "waiting for peer retains choice");
        widget.receive(live, Packet { Event::Init, 0, {} }, false); widget.poll();
        check(widget.sharing() && sent.size() == 2 && sentPeer == live,
              "later peer capability activates previously requested sharing");
        widget.receive(live, Packet { Event::Cancel, 0, {} }, false); widget.poll();
        check(widget.sharing(), "peer can stop independently without turning local sharing off");
        widget.enableSharing(false); sent.clear();
        widget.receive(live, Packet { Event::Init, 0, {} }, false); widget.poll();
        check(!widget.sharing() && sent.empty(), "later peer activation never opts local user in");
        widget.peerChanged(QStringLiteral("carol@example.test/device"));
        context.peer = QStringLiteral("carol@example.test/device"); widget.poll();
        check(!widget.sharing(), "different contact starts without consent");
        std::vector<Draft> bubbles;
        context = { QStringLiteral("bob@example.test"), true, false, false, true };
        draft = QStringLiteral("My unfinished text");
        Controller bubbleWidget({ [&] { return context; }, [&] { return draft; },
            [](const QString &, const Packet &) { return true; },
            [&](const std::vector<Draft> &current) { bubbles = current; } });
        check(bubbles.empty(), "unchecked sharing has no local RTT bubble");
        bubbleWidget.enableSharing(true); bubbleWidget.poll();
        check(bubbles.size() == 1 && bubbles[0].local && bubbles[0].text == draft,
              "local draft bubble appears before peer readiness");
        bubbleWidget.receive(live, Packet { Event::New, 20, { { Kind::Insert, U"Remote draft", {}, 1 } } }, false);
        bubbleWidget.poll();
        check(bubbles.size() == 2 && !bubbles[0].local && bubbles[1].local, "both sides have distinct live bubbles");
        context.connected = false; bubbleWidget.poll();
        check(bubbles.empty() && bubbleWidget.sharing() && draft == QStringLiteral("My unfinished text"),
              "logout clears both previews without clearing composer or consent");
        context.connected = true; bubbleWidget.poll();
        bubbleWidget.receive(live, Packet { Event::New, 21, { { Kind::Insert, U"Remote draft", {}, 1 } } }, false);
        bubbleWidget.committed();
        check(bubbles.size() == 1 && !bubbles[0].local, "local commit removes only the local bubble");
        draft.clear(); bubbleWidget.receive(live, {}, true);
        check(bubbles.empty(), "remote final body removes its bubble");
        check(bubbleWidget.action()->isCheckable(), "sharing is a normal checkable action");
        bubbleWidget.enableSharing(true); context.peer = live; context.supported = true;
        context.encrypted = true; context.encryptedTransport = true; bubbleWidget.poll();
        auto consent = bubbleWidget.deliveryGuard();
        check(consent(), "OMEMO 2 transport permits encrypted sharing");
        bubbleWidget.enableSharing(false);
        check(!consent(), "unchecking revokes queued encryption");
        bubbleWidget.enableSharing(true);
        check(!consent(), "re-enabling cannot revive old consent");
        consent = bubbleWidget.deliveryGuard(); bubbleWidget.committed();
        check(!consent(), "final body revokes queued encryption");
        consent = bubbleWidget.deliveryGuard(); context.encryptedTransport = false;
        check(!consent(), "legacy or unavailable encryption invalidates delivery before poll");
        context.encryptedTransport = true;
        consent = bubbleWidget.deliveryGuard(); context.eligible = false;
        check(!consent(), "correction mode invalidates queued delivery immediately");
        context.eligible = true;
        context.encrypted = false;
        check(!consent(), "downgrade revokes pending ciphertext before poll");
        bubbleWidget.poll();
        check(!bubbleWidget.sharing(), "downgrade requires fresh plaintext consent");
        bubbleWidget.enableSharing(true);
        consent = bubbleWidget.deliveryGuard(); bubbleWidget.deliveryFailed();
        check(!consent() && bubbleWidget.sharing(), "failure pauses delivery without revoking user's choice");

        std::int64_t now = 0;
        int failures = 0;
        std::vector<std::uint32_t> started;
        std::vector<SendQueue::Guard> guards;
        std::vector<SendQueue::Done> completions;
        auto queue = std::make_shared<SendQueue>(
            [&](const QString &, const Packet &packet, SendQueue::Guard guard, SendQueue::Done done) {
                started.push_back(packet.sequence); guards.push_back(std::move(guard)); completions.push_back(std::move(done));
            }, [&] { return now; }, [&] { ++failures; });
        const auto allowed = [] { return true; };
        queue->enqueue(live, { Event::New, 1, {} }, allowed);
        queue->enqueue(live, { Event::Edit, 2, {} }, allowed);
        check(started.size() == 1 && guards[0](), "encryption jobs are serialized");
        (SendQueue::Done { completions[0] })(true);
        check(started.size() == 2 && started[1] == 2, "queued edit starts after preceding completion");
        queue->invalidate();
        check(!guards[1](), "invalidated in-flight ciphertext cannot be sent");
        queue->enqueue(live, { Event::New, 3, {} }, allowed);
        (SendQueue::Done { completions[1] })(false);
        check(failures == 0 && started.back() == 3, "obsolete completion does not fail new consent epoch");
        now = 2001;
        check(!guards.back()(), "slow encryption cannot deliver an expired draft");
        (SendQueue::Done { completions.back() })(false);
        check(failures == 1, "current failure is reported once");
        now = 3000;
        queue->enqueue(live, { Event::New, 4, {} }, allowed);
        for (int i = 0; i < 8; ++i)
            check(queue->enqueue(live, { Event::Edit, static_cast<std::uint32_t>(i + 5), {} }, allowed), "bounded queue accepts eight waiting packets");
        check(!queue->enqueue(live, { Event::Edit, 13, {} }, allowed) && !guards.back()(),
              "queue overflow revokes all pending delivery rather than leaking partial edits");
        (SendQueue::Done { completions.back() })(false);
        queue->enqueue(live, { Event::New, 14, {} }, allowed);
        const auto orphan = guards.back(); queue.reset();
        check(!orphan(), "destroyed chat queue cannot send later ciphertext");
        std::cout << "PASS: " << checks << " native Controller and asynchronous delivery checks\n";
    } catch (const std::exception &error) { std::cerr << "FAIL: " << error.what() << '\n'; return 1; }
}
