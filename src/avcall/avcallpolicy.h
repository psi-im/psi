// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef AVCALLPOLICY_H
#define AVCALLPOLICY_H

#include <QPointer>
#include <iris/jingle-session.h>
#include <iris/jingle.h>
#include <iris/xmpp-im/jingle-rtp.h>
#include <iris/xmpp-im/xmpp_jinglemessage.h>

namespace AvCallPolicy {

using Origin = XMPP::Jingle::Origin;

// Content names also become RTP MIDs. Keep the audio-/camera-/screen- prefixes
// used by the UI, with disjoint role namespaces and a per-call counter.
// A 7-digit base36 quint32 plus the longest prefix and role marker fits 16 bytes.
class ContentNameGenerator {
public:
    QString next(const QString &prefix, XMPP::Jingle::Session *session = nullptr)
    {
        const auto role = session ? session->role() : Origin::Initiator;
        QString name;
        do {
            name = prefix + roleMarker(role) + QString::number(++sequence_, 36);
        } while (session && (session->content(name, Origin::Initiator) || session->content(name, Origin::Responder)));
        return name;
    }

    static QString roleMarker(Origin role)
    {
        return role == Origin::Responder ? QStringLiteral("r-") : QStringLiteral("i-");
    }

private:
    quint32 sequence_ = 0;
};

// Older Iris returned shared pad handles; newer Iris returns pads owned by their session.
#ifdef IRIS_JINGLE_PAD_OWNERSHIP
inline XMPP::Jingle::ApplicationManagerPad *rawPad(XMPP::Jingle::ApplicationManagerPad *pad) { return pad; }
#else
inline XMPP::Jingle::ApplicationManagerPad *rawPad(const XMPP::Jingle::ApplicationManagerPad::Ptr &pad)
{
    return pad.data();
}
#endif

inline bool mediaTypeSupported(bool backendAvailable, bool probeComplete, bool secureRtp, bool hasModes)
{
    return backendAvailable && probeComplete && secureRtp && hasModes;
}

// Resolve automatic selections at call setup, after the provider has enumerated
// devices. An empty ID disables the corresponding device in PsiMedia.
template<typename Device> QString selectedOrDefaultDevice(const QList<Device> &devices, const QString &selected = {})
{
    if (!selected.isEmpty())
        return selected;
    QString first;
    for (const auto &device : devices) {
        const auto id = device.id();
        if (id.isEmpty())
            continue;
        if (device.isDefault())
            return id;
        if (first.isEmpty())
            first = id;
    }
    return first;
}

// XEP-0353 sections 3.3 and 3.5. Only the responder can reject a proposal.
inline XMPP::Jingle::MessageInitiation endProposal(const QString &id, Origin role)
{
    using Jmi           = XMPP::Jingle::MessageInitiation;
    const bool outgoing = role == Origin::Initiator;
    Jmi        result(outgoing ? Jmi::Action::Retract : Jmi::Action::Reject, id);
    result.setReason(outgoing ? QStringLiteral("cancel") : QStringLiteral("busy"),
                     outgoing ? QStringLiteral("Cancelled") : QStringLiteral("Busy"));
    return result;
}

// XEP-0353: only the resource that proceeded has a session to finish.
// Local hangup and Session::terminated can arrive in either order.
class JmiCompletion {
public:
    void proceed(const QString &id) { id_ = id; }
    bool proceeded() const { return !id_.isEmpty(); }

    template<typename Send> void finish(QObject *owner, bool active, Send send)
    {
        if (!proceeded() || sent_)
            return;
        using Jmi = XMPP::Jingle::MessageInitiation;
        Jmi message(Jmi::Action::Finish, id_);
        message.setReason(active ? QStringLiteral("success") : QStringLiteral("expired"),
                          active ? QStringLiteral("Success") : QStringLiteral("Session ended before activation"));
        // Sending can reenter the termination handler or destroy the call.
        QPointer<QObject> guard(owner);
        sent_ = true;
        if (!send(message) && guard)
            sent_ = false;
    }

private:
    QString id_;
    bool    sent_ = false;
};

// XEP-0166: normal hangup is success; only an unanswered request is declined/cancelled.
inline XMPP::Jingle::Reason::Condition hangupReason(bool active, bool incoming)
{
    using Reason = XMPP::Jingle::Reason;
    return active ? Reason::Success : (incoming ? Reason::Decline : Reason::Cancel);
}

inline Origin peerRole(Origin localRole)
{
    return localRole == Origin::Initiator ? Origin::Responder : Origin::Initiator;
}

inline bool allowsSender(Origin senders, Origin role) { return senders == Origin::Both || senders == role; }

inline Origin withoutLocalSender(Origin senders, Origin localRole)
{
    const auto remoteRole = peerRole(localRole);
    if (senders == Origin::Both)
        return remoteRole;
    if (senders == localRole)
        return Origin::None;
    return senders;
}

inline Origin sendersForCaptureAvailability(Origin desiredWithCapture, Origin localRole, bool captureAvailable)
{
    return captureAvailable ? desiredWithCapture : withoutLocalSender(desiredWithCapture, localRole);
}

inline bool shouldTransmit(bool hasMedia, bool captureConsent, bool senderAllowed, bool captureAvailable)
{
    return hasMedia && captureConsent && senderAllowed && captureAvailable;
}

// Application policy for content-add in an established call. Incoming offers
// remain Created until the application decides to prepare their answer; Pending
// is a signaling state reached later, not an invitation to accept the offer.
// A session that started without media (a whiteboard) also accepts added audio, for receiving.
inline void prepareIncomingContent(XMPP::Jingle::RTP::Application *content, bool callActive, bool acceptAudio = false)
{
    namespace Jingle = XMPP::Jingle;
    namespace RTP    = Jingle::RTP;
    if (!callActive || !content || !content->isRemote() || content->state() != Jingle::State::Created)
        return;
    if (content->media() != QLatin1String("video") && !(acceptAudio && content->media() == QLatin1String("audio"))) {
        content->remove(Jingle::Reason::UnsupportedApplications);
        return;
    }
    QPointer<RTP::Application> guard(content);
    auto                       pad = static_cast<RTP::Pad *>(rawPad(content->pad()));
    pad->directionController()->setLocalSending(content, false);
    if (guard)
        content->prepare();
}

} // namespace AvCallPolicy

#endif // AVCALLPOLICY_H
