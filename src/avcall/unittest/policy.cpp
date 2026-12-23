// SPDX-License-Identifier: GPL-2.0-or-later
#include "../avcallpolicy.h"

#include <QDomDocument>
#include <QSet>
#include <cstdio>
#include <cstdlib>

namespace Policy = AvCallPolicy;
using Origin     = Policy::Origin;

static void check(bool condition, const char *message)
{
    if (condition)
        return;
    std::fprintf(stderr, "%s\n", message);
    std::abort();
}

static Origin expectedWithoutLocal(Origin senders, Origin localRole)
{
    if (senders == Origin::None)
        return Origin::None;
    if (senders == Origin::Both)
        return localRole == Origin::Initiator ? Origin::Responder : Origin::Initiator;
    if (senders == localRole)
        return Origin::None;
    return senders;
}

int main()
{
    // Adding media to a live call must not produce a MID rejected by WebRTC.
    // Prefixes distinguish camera and screen in the receive UI; names cannot
    // repeat when a removed source is added again during the same call.
    Policy::ContentNameGenerator names;
    QSet<QString>                issued;
    const QStringList            prefixes { "audio-", "camera-", "screen-" };
    for (int i = 0; i < 1024; ++i) {
        for (const auto &prefix : prefixes) {
            const auto name = names.next(prefix);
            check(name.startsWith(prefix), "media source classification prefix lost");
            check(!name.isEmpty() && name.toUtf8().size() <= 16, "media content name exceeds WebRTC MID limit");
            check(name.toLatin1() == name.toUtf8(), "locally generated MID is not ASCII");
            check(!issued.contains(name), "content name reused during the same call");
            issued.insert(name);
        }
    }

    QDomDocument doc;
    const auto   id      = QStringLiteral("test-call");
    const auto   retract = Policy::endProposal(id, Origin::Initiator).toXml(&doc);
    check(retract.tagName() == QLatin1String("retract") && retract.attribute(QStringLiteral("id")) == id,
          "the caller did not retract its original proposal");
    check(!retract.firstChildElement(QStringLiteral("reason")).firstChildElement(QStringLiteral("cancel")).isNull(),
          "the caller did not include the cancel reason");
    const auto reject = Policy::endProposal(id, Origin::Responder).toXml(&doc);
    check(reject.tagName() == QLatin1String("reject") && reject.attribute(QStringLiteral("id")) == id,
          "the callee did not reject the incoming proposal");
    check(!reject.firstChildElement(QStringLiteral("reason")).firstChildElement(QStringLiteral("busy")).isNull(),
          "the callee did not include the busy reason");

    QObject owner;
    Policy::JmiCompletion session;
    QList<QDomElement> sent;
    auto record = [&](const XMPP::Jingle::MessageInitiation &m) {
        sent.append(m.toXml(&doc));
        return true;
    };
    session.finish(&owner, false, record);
    check(sent.isEmpty(), "an unanswered proposal also emitted finish");
    session.proceed(id);
    session.finish(&owner, true, [&](const XMPP::Jingle::MessageInitiation &m) {
        session.finish(&owner, false, record); // synchronous termination while sending
        return record(m);
    });
    check(sent.size() == 1, "hangup must finish before the call dialog can disappear");
    session.finish(&owner, false, record); // late Session::terminated
    check(sent.size() == 1 && sent.first().tagName() == QLatin1String("finish")
              && sent.first().attribute(QStringLiteral("id")) == id
              && !sent.first().firstChildElement("reason").firstChildElement("success").isNull(),
          "duplicate finish or incorrect session id/reason on local hangup");

    Policy::JmiCompletion pending;
    pending.proceed(id);
    pending.finish(&owner, false, [](const auto &) { return false; });
    pending.finish(&owner, false, record);
    check(sent.size() == 2 && !sent.last().firstChildElement("reason").firstChildElement("expired").isNull(),
          "failed handoff prevented retry for a session that never activated");

    struct Device {
        QString name;
        bool    preferred;
        QString id() const { return name; }
        bool    isDefault() const { return preferred; }
    };
    const auto    speaker = QStringLiteral("speaker");
    const auto    headset = QStringLiteral("headset");
    QList<Device> outputs { { speaker, false }, { headset, true } };
    check(Policy::selectedOrDefaultDevice(outputs, {}) == headset, "fresh profile did not use the default speaker");
    check(Policy::selectedOrDefaultDevice(outputs, speaker) == speaker, "explicit speaker selection was lost");
    outputs.removeLast();
    check(Policy::selectedOrDefaultDevice(outputs) == speaker, "no fallback when the provider marks no default");
    check(Policy::selectedOrDefaultDevice(outputs, headset) == headset, "redirected a configured headset to speakers");
    outputs.clear();
    check(Policy::selectedOrDefaultDevice(outputs).isEmpty(), "invented a device without a playback sink");
    outputs = { { {}, true }, { speaker, false } };
    check(Policy::selectedOrDefaultDevice(outputs) == speaker, "an empty device ID disabled playback");

    using Reason = XMPP::Jingle::Reason;
    check(Policy::hangupReason(true, false) == Reason::Success, "active outgoing call did not finish successfully");
    check(Policy::hangupReason(true, true) == Reason::Success, "active incoming call did not finish successfully");
    check(Policy::hangupReason(false, false) == Reason::Cancel, "unanswered outgoing call was not cancelled");
    check(Policy::hangupReason(false, true) == Reason::Decline, "unanswered incoming call was not declined");

    check(Policy::ContentNameGenerator::roleMarker(Origin::Initiator) == QStringLiteral("i-"),
          "initiator role marker lost");
    check(Policy::ContentNameGenerator::roleMarker(Origin::Responder) == QStringLiteral("r-"),
          "responder role marker lost");
    for (const auto &prefix : prefixes) {
        const auto suffix = QString::number(quint32(0xffffffffu), 36);
        const auto initiatorName = prefix + Policy::ContentNameGenerator::roleMarker(Origin::Initiator) + suffix;
        const auto responderName = prefix + Policy::ContentNameGenerator::roleMarker(Origin::Responder) + suffix;
        check(initiatorName != responderName && initiatorName.toUtf8().size() <= 16
                  && responderName.toUtf8().size() <= 16,
              "role namespaces overlap or exceed MID limit");
    }

    const Origin roles[]      = { Origin::Initiator, Origin::Responder };
    const Origin directions[] = { Origin::None, Origin::Both, Origin::Initiator, Origin::Responder };

    // Codec/media capability is independent of capture-device presence. The
    // production gate intentionally has no microphone/camera input parameter.
    for (int backendAvailable = 0; backendAvailable <= 1; ++backendAvailable) {
        for (int probeComplete = 0; probeComplete <= 1; ++probeComplete) {
            for (int secureRtp = 0; secureRtp <= 1; ++secureRtp) {
                for (int hasModes = 0; hasModes <= 1; ++hasModes) {
                    const bool expected = backendAvailable && probeComplete && secureRtp && hasModes;
                    check(Policy::mediaTypeSupported(backendAvailable, probeComplete, secureRtp, hasModes) == expected,
                          "media capability gate truth table mismatch");
                }
            }
        }
    }
    check(Policy::mediaTypeSupported(true, true, true, true),
          "usable audio modes were not advertised without a capture dependency");

    check(Policy::peerRole(Origin::Initiator) == Origin::Responder, "initiator peer role is not responder");
    check(Policy::peerRole(Origin::Responder) == Origin::Initiator, "responder peer role is not initiator");

    for (const auto localRole : roles) {
        for (const auto senders : directions) {
            const bool expectedAllowed = senders == Origin::Both || senders == localRole;
            check(Policy::allowsSender(senders, localRole) == expectedAllowed, "sender permission matrix mismatch");

            const auto withoutCapture = expectedWithoutLocal(senders, localRole);
            check(Policy::withoutLocalSender(senders, localRole) == withoutCapture,
                  "local sender removal matrix mismatch");
            check(Policy::sendersForCaptureAvailability(senders, localRole, false) == withoutCapture,
                  "no-capture direction matrix mismatch");
            check(Policy::sendersForCaptureAvailability(senders, localRole, true) == senders,
                  "capture availability did not restore the desired direction");

            // No microphone/camera may never leave the local role authorized to
            // send, regardless of the original direction.
            check(!Policy::allowsSender(withoutCapture, localRole),
                  "no-capture direction still authorizes the local sender");

            // Restoring capture must preserve the peer's original direction: a
            // remote-only offer stays remote-only instead of being promoted to both.
            check(Policy::allowsSender(Policy::sendersForCaptureAvailability(senders, localRole, true), localRole)
                      == expectedAllowed,
                  "capture restoration changed the peer-authorized direction");
        }
    }

    // Outgoing audio starts receive-only when no microphone exists, for either
    // Jingle role. This is the concrete no-mic invariant used by AvCall.
    check(Policy::sendersForCaptureAvailability(Origin::Both, Origin::Initiator, false) == Origin::Responder,
          "initiator without microphone did not become receive-only");
    check(Policy::sendersForCaptureAvailability(Origin::Both, Origin::Responder, false) == Origin::Initiator,
          "responder without microphone did not become receive-only");

    // The media transmit gate is deliberately a pure conjunction. Device loss
    // therefore stops capture immediately even before content-modify is ACKed,
    // while device gain cannot start capture unless senders already authorize it.
    for (int hasMedia = 0; hasMedia <= 1; ++hasMedia) {
        for (int consent = 0; consent <= 1; ++consent) {
            for (int senderAllowed = 0; senderAllowed <= 1; ++senderAllowed) {
                for (int captureAvailable = 0; captureAvailable <= 1; ++captureAvailable) {
                    const bool expected = hasMedia && consent && senderAllowed && captureAvailable;
                    check(Policy::shouldTransmit(hasMedia, consent, senderAllowed, captureAvailable) == expected,
                          "transmit gate truth table mismatch");
                }
            }
        }
    }

    check(!Policy::shouldTransmit(true, true, true, false),
          "device loss did not synchronously close the transmit gate");
    check(!Policy::shouldTransmit(true, true, false, true), "device gain bypassed negotiated senders");
    check(Policy::shouldTransmit(true, true, true, true), "fully authorized media did not open the transmit gate");

    return 0;
}
