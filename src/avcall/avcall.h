/*
 * Copyright (C) 2009  Barracuda Networks, Inc.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 */

#ifndef AVCALL_H
#define AVCALL_H

#include "iris/xmpp-im/xmpp_jinglemessage.h"
#include "iris/xmpp.h"

#include <QObject>
#include <memory>

class AvCallManagerPrivate;
class AvCallPrivate;
class PsiAccount;
class QHostAddress;

namespace PsiMedia {
class VideoWidget;
}

namespace XMPP {
class Jid;
namespace Jingle {
    class Session;
}
}

class AvCall : public QObject {
    Q_OBJECT

public:
    enum Mode { Audio, Video, Both };

    enum PeerFeature { IceTransport = 0x1, IceUdpTransport = 0x2 };
    Q_DECLARE_FLAGS(PeerFeatures, PeerFeature)

    AvCall(const AvCall &from);
    ~AvCall() override;

    XMPP::Jid jid() const;
    Mode      mode() const;

    void connectToJid(const XMPP::Jid &jid, Mode mode, int kbps = -1, PeerFeatures features = IceUdpTransport);
    void accept(Mode mode, int kbps = -1);
    void reject();

    void setIncomingVideo(PsiMedia::VideoWidget *widget);
    void setIncomingPresentation(PsiMedia::VideoWidget *widget);
    void setMicrophoneEnabled(bool enabled);
    void setCameraEnabled(bool enabled);
    // Empty ID follows the system default; selection does not unmute capture.
    void    setAudioInputDevice(const QString &id);
    void    setVideoInputDevice(const QString &id);
    QString audioInputDevice() const;
    QString videoInputDevice() const;
    bool startScreenSharing(const QString &source, std::shared_ptr<const void> sourceLease = {});
    void stopScreenSharing();
    bool screenSharing() const;
    bool screenSharingSupported() const;

    QString errorString() const;
    // The Jingle session of the call once it exists; other contents (a whiteboard) can be added to it.
    XMPP::Jingle::Session *jingleSession() const;
    // Descriptions of other applications (a whiteboard) proposed with an outgoing call to a bare JID.
    void setProposalCompanions(const QList<XMPP::Jingle::MessageInitiation::Description> &descriptions);
    // Applications the peer proposed with an incoming call, before its session comes.
    QStringList proposedCompanions() const;

    // if we use deleteLater() on a call, then it won't detach from the
    //   manager until the deletion resolves.  use unlink() to immediately
    //   detach, and then call deleteLater().
    void unlink();

signals:
    void activated();
    // A device of the contact rings for the outgoing proposal (XEP-0353 <ringing/>).
    void ringing();
    void error();
    void cancelled();
    void screenSharingChanged(bool sharing);
    void screenSharingStarted();
    void cameraEnabledChanged(bool enabled);
    void microphoneEnabledChanged(bool enabled);
    void incomingVideoRemoved(bool presentation);
    void mediaControlError(const QString &message);
    // Right before session-initiate or session-accept: the owner may add other contents (a whiteboard)
    // or answer the offered ones. Offered contents other than media that nobody prepared are declined.
    void sessionAboutToStart(XMPP::Jingle::Session *session);

private:
    friend class AvCallPrivate;
    friend class AvCallManager;
    friend class AvCallManagerPrivate;
    AvCall();

    AvCallPrivate *d {};
};
Q_DECLARE_OPERATORS_FOR_FLAGS(AvCall::PeerFeatures)

class AvCallManager : public QObject {
    Q_OBJECT

public:
    explicit AvCallManager(PsiAccount *pa);
    ~AvCallManager() override;

    AvCall *createOutgoing();
    AvCall *takeIncoming();
    // Media for a running session that started without it (a whiteboard). The call adds audio or video
    // with content-add and accepts media added by the peer; the session stays owned by its creator.
    AvCall *joinSession(XMPP::Jingle::Session *session);
    // Applications besides media an incoming call may carry (a whiteboard); its owner answers them
    // on AvCall::sessionAboutToStart.
    void setCompanionApplications(const QStringList &namespaces);

    static void    config();
    static bool    isSupported();
    static bool    isAudioSupported();
    static bool    isVideoSupported();
    static QString unsupportedReason();
    static QString capabilityDiagnosticText();

    void setSelfAddress(const QHostAddress &addr);
    void setStunBindService(const QString &host, int port);
    void setStunRelayUdpService(const QString &host, int port, const QString &user, const QString &pass);
    void setStunRelayTcpService(const QString &host, int port, const XMPP::AdvancedConnector::Proxy &proxy,
                                const QString &user, const QString &pass);
    void setAllowIpExposure(bool allow = true);

    static void setBasePort(int port);
    static void setExternalAddress(const QString &host);
    static void setAudioOutDevice(const QString &id);
    static void setAudioInDevice(const QString &id);
    static void setVideoInDevice(const QString &id);

signals:
    void incomingReady();

private:
    friend class AvCallManagerPrivate;
    friend class AvCall;
    friend class AvCallPrivate;

    AvCallManagerPrivate *d;
};

#endif // AVCALL_H
