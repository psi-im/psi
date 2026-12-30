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

#include "calldlg.h"
#include "../psimedia/psimedia.h"
#include "../whiteboarding/wbmanager.h"
#include "../whiteboarding/wbview.h"
#include "avcall.h"
#include "callringer.h"
#include "callstage.h"
#include "callview.h"
#include "iconset.h"
#include "mediadevicewatcher.h"
#include "psiaccount.h"
#include "psicon.h"
#include "popupmanager.h"
#include "psiencryptioncontroller.h"
#include "psioptions.h"
#include "screensharecapture.h"
#include "userlist.h"
#include "xmpp_caps.h"
#include "xmpp_client.h"
#include <QElapsedTimer>
#include <QIcon>
#include <QPointer>
#include <QPixmap>
#include <QTimer>
#include <QVBoxLayout>
#include <functional>
#include <utility>
#include <iris/jingle-session.h>
#include <iris/xmpp-im/jingle-rtp.h>
#include <iris/xmpp-im/jingle-sxe.h>
#include <iris/xmpp_encryption.h>

namespace Jingle = XMPP::Jingle;
namespace SXE    = XMPP::Jingle::SXE;

class CallDlg::Private : public QObject {
public:
    explicit Private(CallDlg *dialog) : QObject(dialog), q(dialog), capture(this)
    {
        q->setWindowTitle(tr("Call"));
        q->setWindowIcon(IconsetFactory::icon("psi/avcall").icon());
        q->resize(860, 640);
        auto layout = new QVBoxLayout(q);
        layout->setContentsMargins(0, 0, 0, 0);
        view = new CallView(q);
        layout->addWidget(view);
        // Keep the peer in the native titlebar, not in a second large header.
        // Incoming and outgoing peers share the same native title bar.
        connect(view, &CallView::headingChanged, this, [this] {
            const QString kind = view->whiteboardOnly() ? tr("Whiteboard") : tr("Call");
            const QString peer = view->peer();
            q->setWindowTitle(peer.isEmpty() ? kind : tr("%1 — %2").arg(kind, peer));
        });
        connect(&mediaTimeout, &QTimer::timeout, this, [this] {
            mediaFailed(tr("Timed out while initializing audio and video."));
        });
        mediaTimeout.setSingleShot(true);
        connect(MediaDeviceWatcher::instance(), &MediaDeviceWatcher::capabilitiesChanged, this,
                &Private::resumeMedia, Qt::QueuedConnection);
        connect(MediaDeviceWatcher::instance(), &MediaDeviceWatcher::capabilitiesChanged, this,
                &Private::updateInputDevices);
        connect(view, &CallView::microphoneDeviceSelected, this, [this](const QString &id) {
            if (finished)
                return;
            microphoneId = id;
            if (session)
                session->setAudioInputDevice(id);
            MediaDeviceWatcher::instance()->selectInputDevices(id, std::nullopt);
        });
        connect(view, &CallView::cameraDeviceSelected, this, [this](const QString &id) {
            if (finished)
                return;
            cameraId = id;
            if (session)
                session->setVideoInputDevice(id);
            MediaDeviceWatcher::instance()->selectInputDevices(std::nullopt, id);
        });
        view->setVideoSupported(AvCallManager::isVideoSupported());
        updateSharingSupport();

        connect(view, &CallView::accepted, this, [this] { accept(); });
        connect(view, &CallView::ended, q, &QDialog::close);
        // Before calling, these buttons only choose the initial media. Joining
        // RTP is needed only for an already active whiteboard-only session.
        connect(view, &CallView::microphoneChanged, this, [this](bool enabled) {
            if (active && !session && enabled) {
                upgradeMedia();
                return;
            }
            if (session)
                session->setMicrophoneEnabled(enabled);
        });
        connect(view, &CallView::cameraChanged, this, [this](bool enabled) {
            if (active && !session && enabled) {
                upgradeMedia();
                return;
            }
            if (session)
                session->setCameraEnabled(enabled);
        });
        connect(view, &CallView::shareRequested, this, [this] {
            if (finished)
                return;
            if (capture.selecting() || !capture.source().isEmpty())
                capture.stop();
            else
                withMedia([this] { capture.select(q); });
        });
        connect(&capture, &ScreenShareCapture::ready, this, [this](const QString &, const QString &label) {
            if (finished) {
                capture.stop();
                return;
            }
            shareLabel = label;
            view->setSharePrepared(label);
            startSelectedScreen();
        });
        connect(&capture, &ScreenShareCapture::stopped, this, [this] {
            if (session)
                session->stopScreenSharing();
            shareLabel.clear();
            view->setSharing(false);
        });
        connect(view, &CallView::whiteboardChanged, this, &Private::toggleWhiteboard);
        connect(view->stage(), &CallStage::mainTileChanged, this, [this](QWidget *tile) {
            if (wbView)
                wbView->setPreview(tile != wbView);
        });
        connect(&capture, &ScreenShareCapture::selectingChanged, view, &CallView::setShareSelecting);
        connect(&capture, &ScreenShareCapture::failed, this, &Private::notifyError);
        connect(&timer, &QTimer::timeout, this, [this] { view->setDuration(elapsed.elapsed() / 1000); });
    }

    void prepareMedia()
    {
        if (mediaLease || !AvCallManager::isSupported())
            return;
        auto watcher = MediaDeviceWatcher::instance();
        mediaLease = watcher->acquire();
        if (!mediaLease)
            return;
        const auto config = watcher->configuration();
        microphoneId = config.audioInDeviceId;
        cameraId = config.videoInDeviceId;
        AvCallManager::setAudioOutDevice(config.audioOutDeviceId);
        AvCallManager::setAudioInDevice(microphoneId);
        AvCallManager::setVideoInDevice(cameraId);
        AvCallManager::setBasePort(PsiOptions::instance()->getOption("options.p2p.bytestreams.listen-port").toInt());
        AvCallManager::setExternalAddress(PsiOptions::instance()->getOption("options.p2p.bytestreams.external-address").toString());
        updateInputDevices();
    }

    void releaseMedia()
    {
        mediaTimeout.stop();
        pendingMedia = {};
        remoteMediaPending = false;
        mediaLease.reset();
    }

    void rejectRemoteMedia()
    {
        if (!wbSession || session)
            return;
        const auto contents = wbSession->contentList().values();
        for (auto content : contents) {
            if (content->isRemote() && content->state() == Jingle::State::Created
                && dynamic_cast<Jingle::RTP::Application *>(content))
                content->remove(Jingle::Reason::UnsupportedApplications);
        }
    }

    void mediaFailed(const QString &error)
    {
        releaseMedia();
        view->setConnecting(false);
        if (incoming && session && !active) {
            finished = true;
            stopRinging();
            view->setFinished();
            session->reject();
        }
        if (active && !session) {
            rejectRemoteMedia();
            view->setMicrophoneChecked(false);
            view->setCameraEnabled(false);
        }
        notifyError(error);
    }

    void resumeMedia()
    {
        if (!pendingMedia || finished)
            return;
        auto watcher = MediaDeviceWatcher::instance();
        if (!mediaLease || !watcher->backendEnabled() || !PsiMedia::isSupported()) {
            mediaFailed(tr("PsiMedia could not start. Check GStreamer and its plugins."));
            return;
        }
        if (!watcher->featuresReady() || !watcher->cryptoReady())
            return;
        mediaTimeout.stop();
        const auto error = AvCallManager::unsupportedReason();
        if (!error.isEmpty()) {
            mediaFailed(error);
            return;
        }
        auto resume = std::exchange(pendingMedia, {});
        if (remoteMediaPending) {
            remoteMediaPending = false;
            if (!joinMedia())
                rejectRemoteMedia();
        }
        if (!finished)
            resume();
    }

    void withMedia(std::function<void()> ready)
    {
        if (finished || pendingMedia)
            return;
        prepareMedia();
        pendingMedia = std::move(ready);
        mediaTimeout.start(15000);
        resumeMedia();
    }

    void upgradeMedia()
    {
        withMedia([this] {
            if (!view->microphoneEnabled() && !view->cameraEnabled())
                return;
            if (!joinMedia()) {
                view->setMicrophoneChecked(false);
                view->setCameraEnabled(false);
                return;
            }
            session->setMicrophoneEnabled(view->microphoneEnabled());
            session->setCameraEnabled(view->cameraEnabled());
        });
    }

    void updateInputDevices()
    {
        const auto choices = [](const QList<PsiMedia::Device> &devices) {
            QList<CallView::InputDevice> result;
            for (const auto &device : devices)
                result.append({ device.id(), device.name(), device.isDefault() });
            return result;
        };
        auto *watcher = MediaDeviceWatcher::instance();
        view->setInputDevices(choices(watcher->audioInputDevices()), microphoneId,
                              choices(watcher->videoInputDevices()), cameraId);
    }

    XMPP::Jid capabilityPeer() const
    {
        if (auto jingle = jingleSession())
            return jingle->peer();
        return XMPP::Jid(view->peer());
    }

    void updateAvailability()
    {
        const auto peer = capabilityPeer();
        if (finished || !peer.isValid())
            return;
        view->setMediaAvailable(view->whiteboardOnly() ? mediaAvailable(peer) : account->callUsesMedia(peer));
        view->setVideoSupported(AvCallManager::isVideoSupported());
        updateSharingSupport();
        updateWhiteboardSupport();
    }

    void updatePeerAvailability(const XMPP::Jid &jid)
    {
        const auto peer = capabilityPeer();
        if (peer.isValid() && peer.compare(jid, false))
            updateAvailability();
    }

    void updateSharingSupport()
    {
        const bool supported = active && session ? session->screenSharingSupported()
            : AvCallManager::isVideoSupported() && (!mediaLease || ScreenShareCapture::available());
        view->setSharingSupported(supported);
    }

    void startSelectedScreen()
    {
        const auto source = capture.source();
        if (!active || finished || source.isEmpty() || (session && session->screenSharing()))
            return;
        // Selection owns only consent and a source lease. Negotiation/capture
        // use the ordinary content-add path once the call has been accepted.
        const QPointer<Private> guard(this);
        if (!session && !joinMedia()) {
            if (guard)
                capture.stop();
            return;
        }
        if (!guard || finished || capture.source() != source)
            return;
        // Reusing an active content can emit screenSharingStarted synchronously.
        // Set the pending state first so it cannot overwrite that confirmation.
        view->setSharing(true, shareLabel, true);
        const bool started = session->startScreenSharing(source, capture.sourceLease());
        if (!guard || capture.source() != source)
            return;
        if (!started)
            capture.stop();
    }

    ~Private() override
    {
        if (whiteboard)
            whiteboard->disconnect(this);
        if (wbSession) {
            wbSession->disconnect(this);
            if (!proposalId.isEmpty())
                account->wbManager()->finish(proposalId, active);
            if (wbSession->state() < Jingle::State::Finishing)
                wbSession->terminate(active || !incoming ? Jingle::Reason::Success : Jingle::Reason::Decline);
        } else if (!proposalId.isEmpty() && !finished && account->wbManager()) {
            // A proposal without a session yet: decline it, or withdraw our own.
            if (incoming)
                account->wbManager()->reject(proposalId);
            else
                account->wbManager()->retract(proposalId);
        }
        capture.stop();
        if (session) {
            session->disconnect(this);
            if (!finished)
                session->reject();
            session->setIncomingVideo(nullptr);
            session->setIncomingPresentation(nullptr);
            session->unlink();
            session->deleteLater();
        }
    }

    void bind(AvCall *call)
    {
        session = call;
        // A normal incoming/outgoing call already owns media, unlike an idle whiteboard.
        if (!view->whiteboardOnly())
            view->setMediaSessionAvailable(true);
        session->setAudioInputDevice(microphoneId);
        session->setVideoInputDevice(cameraId);
        connect(call, &AvCall::ringing, this, [this] { ring(CallRinger::Outgoing); });
        connect(call, &AvCall::activated, this, [this] {
            stopRinging();
            active = true;
            view->setConnecting(false);
            view->setActive(true);
            view->setMediaSessionAvailable(true);
            view->setWhiteboardOnly(false);
            updateAvailability();

            session->setIncomingVideo(view->remoteVideo());
            session->setIncomingPresentation(view->remotePresentation());
            // Media joining a running whiteboard session keeps the session's duration.
            if (!timer.isActive()) {
                elapsed.start();
                timer.start(1000);
            }
            if (auto jingle = session->jingleSession()) {
                watchSecurity(jingle);
                watchSession(jingle);
                updateWhiteboardSupport();
                if (whiteboardWanted && !whiteboard)
                    addWhiteboard(jingle);
            }
            startSelectedScreen();
        });
        connect(call, &AvCall::error, this, [this] {
            stopRinging();
            finished = true;
            releaseMedia();
            active   = false;
            capture.stop();
            timer.stop();
            view->setConnecting(false);
            view->setFinished();
            const QString error = refusedForSecurity() ? securityRefusal()
                                    : (session && !session->errorString().isEmpty() ? session->errorString()
                                                                                   : tr("Call failed"));
            notifyError(error);
            updateWhiteboard();
        });
        connect(call, &AvCall::cancelled, this, [this] {
            stopRinging();
            finished = true;
            releaseMedia();
            active   = false;
            capture.stop();
            timer.stop();
            view->setFinished();

            updateWhiteboard();
        });
        connect(call, &AvCall::screenSharingChanged, this, [this](bool sharing) {
            if (!sharing) {
                capture.stop();
                view->setSharing(false);
            }
        });
        connect(call, &AvCall::mediaControlError, this, &Private::notifyError);
        connect(call, &AvCall::incomingVideoRemoved, view, &CallView::hideRemoteVideo);
        connect(call, &AvCall::cameraEnabledChanged, view, &CallView::setCameraEnabled);
        connect(call, &AvCall::microphoneEnabledChanged, view, &CallView::setMicrophoneChecked);
        connect(call, &AvCall::screenSharingStarted, this, [this] {
            if (!capture.source().isEmpty() && session && session->screenSharing())
                view->setSharing(true, shareLabel);
        });
        connect(call, &AvCall::sessionAboutToStart, this, &Private::startWhiteboardWithCall);
    }

    SXE::Application *offeredWhiteboard(Jingle::Session *jingle) const
    {
        for (auto content : jingle->contentList())
            if (auto app = qobject_cast<SXE::Application *>(content); app && app->state() == Jingle::State::Created)
                return app;
        return nullptr;
    }

    // The whiteboard travels in the call's session-initiate and session-accept, so the two sides do not
    // both add one once the call runs. An offered whiteboard is joined unless it was switched off.
    void startWhiteboardWithCall(Jingle::Session *jingle)
    {
        if (jingle->role() == Jingle::Origin::Initiator) {
            if (whiteboardWanted && !whiteboard && whiteboardCapable(jingle->peer()))
                addWhiteboard(jingle);
            return;
        }
        auto app = offeredWhiteboard(jingle);
        if (!app || (whiteboardChosen && !whiteboardWanted))
            return; // AvCall declines it
        app->prepare();
        bindWhiteboard(app);
    }

    void accept()
    {
        if (finished || active)
            return;
        stopRinging();
        // Like an encrypted chat message, an encrypted call first asks about the contact's undecided OMEMO devices.
        if (!trustAsked) {
            trustAsked      = true;
            auto controller = account->encryptionController();
            if (controller
                && controller->requestJingleTrustDecision(XMPP::Jid(view->peer()), q,
                                                          [guard = QPointer<CallDlg>(q), this] {
                                                              if (guard)
                                                                  accept();
                                                          })) {

                return;
            }
        }
        updateAvailability();
        requiresEndToEnd = endToEndRequired(XMPP::Jid(view->peer()));
        joined           = true;
        if (view->whiteboardOnly()) {
            if (capture.source().isEmpty() && !capture.selecting())
                releaseMedia();
            acceptWhiteboard();
            return;
        }
        if (!incoming && startsAsWhiteboard()) {
            // No audio or video chosen, or none possible: the session carries only the whiteboard, hidden
            // until someone switches it on unless it was chosen. Media can join it once it runs.
            whiteboardSenders = whiteboardWanted ? Jingle::Origin::Both : Jingle::Origin::None;
            view->setWhiteboardOnly(true);
            view->setMediaAvailable(mediaAvailable(XMPP::Jid(view->peer())));
            if (capture.source().isEmpty() && !capture.selecting())
                releaseMedia();
            acceptWhiteboard();
            return;
        }
        view->setConnecting(true);
        withMedia([this] { acceptMedia(); });
    }

    void acceptMedia()
    {
        if (!incoming) {
            const auto target
                = outgoingTarget(XMPP::Jid(view->peer()), [this](const XMPP::Jid &full) { return callCapable(full); });
            if (!target.isValid()) {
                view->setConnecting(false);
                notifyError(tr("The contact cannot be called."));
                return;
            }

            bind(account->avCallManager()->createOutgoing());
            session->setMicrophoneEnabled(view->microphoneEnabled());
            session->setCameraEnabled(view->cameraEnabled());
            // A proposal to the contact's devices announces the whiteboard with the call.
            if (whiteboardWanted && target.resource().isEmpty() && account->canWhiteboard(target))
                session->setProposalCompanions({ { SXE::NS_SVG_WHITEBOARD, SXE::Proposal {} } });
            const auto           caps = account->client()->capsManager()->features(target);
            AvCall::PeerFeatures features;
            if (caps.hasJingleIce())
                features |= AvCall::IceTransport;
            if (caps.hasJingleIceUdp())
                features |= AvCall::IceUdpTransport;
            // A proposal rings back once a device answers <ringing/>; a direct session rings right away.
            if (!target.resource().isEmpty())
                ring(CallRinger::Outgoing);
            session->connectToJid(target, view->cameraEnabled() ? AvCall::Both : AvCall::Audio, view->bitrate(),
                                  features);
        } else if (session) {

            session->setMicrophoneEnabled(view->microphoneEnabled());
            session->setCameraEnabled(view->cameraEnabled());
            session->accept(session->mode(), view->bitrate());
        }
    }

    // An outgoing call without chosen microphone, camera or screen starts as a whiteboard; with nothing chosen it is
    // an audio call, unless there is no media for the contact.
    bool startsAsWhiteboard() const
    {
        const XMPP::Jid peer(view->peer());
        const bool      media  = account->callUsesMedia(peer);
        const bool      chosen
            = media && (view->microphoneEnabled() || view->cameraEnabled() || !capture.source().isEmpty());
        if (chosen || (media && !whiteboardWanted))
            return false;
        return account->canWhiteboard(peer) || !peer.resource().isEmpty();
    }

    // Where an outgoing session goes. A full JID (a group chat occupant or a resource chosen explicitly) is used as
    // is. A bare JID stays bare when proposals (XEP-0353) are enabled, so all of the contact's devices ring; the
    // protocol deliberately has no discovery feature. Without proposals, the capable resource with the highest
    // priority.
    XMPP::Jid outgoingTarget(const XMPP::Jid &peer, const std::function<bool(const XMPP::Jid &)> &capable) const
    {
        if (!peer.isValid() || !peer.resource().isEmpty())
            return peer;
        const bool          proposals = account->client()->jingleManager()->messageInitiationEnabled();
        const UserListItem *item      = account->find(peer);
        if (!item || item->userResourceList().isEmpty())
            return proposals ? peer : XMPP::Jid();
        const UserResource *best = nullptr;
        for (const auto &resource : item->userResourceList()) {
            if (capable(peer.withResource(resource.name())) && (!best || resource.priority() > best->priority()))
                best = &resource;
        }
        if (!best)
            return {};
        return proposals ? peer : peer.withResource(best->name());
    }

    bool whiteboardCapable(const XMPP::Jid &full) const
    {
        return account->wbManager() && account->wbManager()->checkSupport(full);
    }

    bool callCapable(const XMPP::Jid &full) const
    {
        // Resources whose capabilities are not known yet are tried, as before.
        return account->canCall(full) || account->client()->capsManager()->features(full).isEmpty();
    }

    void updateWhiteboardSupport()
    {
        Jingle::Session *jingle    = jingleSession();
        const bool       supported = (whiteboard && whiteboard->state() < Jingle::State::Finishing)
            || (jingle && offeredWhiteboard(jingle))
            || (session && session->proposedCompanions().contains(SXE::NS_SVG_WHITEBOARD))
            || (jingle ? account->canWhiteboard(jingle->peer()) : account->canWhiteboard(XMPP::Jid(view->peer())));
        // In a whiteboard-only session the whiteboard is the session; it cannot be chosen away before it starts.
        view->setWhiteboardSupported(supported && (!view->whiteboardOnly() || active));
    }

    Jingle::Session *jingleSession() const { return session ? session->jingleSession() : wbSession.data(); }

    void acceptWhiteboard()
    {
        if (finished || active)
            return;
        if (incoming && !proposalId.isEmpty() && !wbSession) {
            // Accepting a proposal: the session follows from the proposing side.
            if (!account->wbManager()->proceed(proposalId)) {
                notifyError(tr("Unable to accept the whiteboard invitation."));
                return;
            }
            joined = true;
            view->setConnecting(true);

            return;
        }
        if (incoming) {
            if (!wbSession || !whiteboard || wbSession->state() >= Jingle::State::Finishing)
                return;
            joined = true;
            view->setConnecting(true);

            wbSession->accept();
            updateWhiteboard();
            return;
        }

        const auto target = outgoingTarget(XMPP::Jid(view->peer()),
                                           [this](const XMPP::Jid &full) { return whiteboardCapable(full); });
        if (!target.isValid() || (!target.resource().isEmpty() && !whiteboardCapable(target))) {
            notifyError(tr("The contact does not support whiteboards."));
            return;
        }
        if (target.resource().isEmpty()) {
            // The invitation rings all devices; the first one that accepts gets the session.
            proposalId = account->wbManager()->propose(target);
            if (proposalId.isEmpty()) {
                notifyError(tr("Unable to send the whiteboard invitation."));
                return;
            }
            view->setConnecting(true);

            return;
        }
        startWhiteboardSession(target, QString());
    }

    void startWhiteboardSession(const XMPP::Jid &target, const QString &sid)
    {
        auto jingleManager = account->client()->jingleManager();
        auto jingle        = sid.isEmpty() ? jingleManager->newSession(target) : jingleManager->newSession(target, sid);
        if (jingle && account && account->encryptionController())
            account->encryptionController()->configureJingleSession(jingle);
        auto app = jingle
            ? qobject_cast<SXE::Application *>(jingle->newContent(SXE::NS_SVG_WHITEBOARD, whiteboardSenders))
            : nullptr;
        if (!app) {
            delete jingle;
            if (!sid.isEmpty())
                account->wbManager()->finish(sid, false);
            notifyError(tr("Unable to create a whiteboard."));
            return;
        }
        view->setConnecting(true);

        ring(CallRinger::Outgoing);
        jingle->addContent(app);
        bindWhiteboardSession(jingle);
        bindWhiteboard(app);
        jingle->initiate();
    }

    // A session that carries only a whiteboard: its lifetime is the dialog's call state.
    void bindWhiteboardSession(Jingle::Session *jingle)
    {
        wbSession = jingle;
        if (jingle->role() == Jingle::Origin::Responder && account && account->encryptionController())
            account->encryptionController()->configureJingleSession(jingle);
        watchSecurity(jingle);
        connect(jingle, &Jingle::Session::activated, this, [this] {
            stopRinging();
            active = true;
            updateAvailability();
            view->setConnecting(false);
            view->setActive(true);

            // A whiteboard alone must not start the media backend.
            if (!capture.source().isEmpty())
                startSelectedScreen();
            elapsed.start();
            timer.start(1000);
            updateWhiteboardSupport();
            updateWhiteboard();
        });
        connect(jingle, &Jingle::Session::terminated, this, [this] {
            stopRinging();
            const bool wasActive = active;
            if (!proposalId.isEmpty())
                account->wbManager()->finish(proposalId, wasActive);
            finished = true;
            releaseMedia();
            active   = false;
            capture.stop();
            timer.stop();
            view->setConnecting(false);
            view->setFinished();
            if (refusedForSecurity())
                notifyError(securityRefusal());
            else if (!wasActive)
                notifyError(tr("The invitation was declined or failed"));
            updateWhiteboard();
        });
        watchSession(jingle);
    }

    // Contents added by the peer: a whiteboard is accepted like added media.
    void watchSession(Jingle::Session *jingle)
    {
        // Qt::UniqueConnection does not work with lambdas: remember the session instead.
        if (watchedSession == jingle)
            return;
        watchedSession = jingle;
        connect(jingle, &Jingle::Session::newContentReceived, this, [this, jingle] {
            const auto contents = jingle->contentList().values();
            for (auto content : contents) {
                if (!content->isRemote() || content->state() != Jingle::State::Created)
                    continue;
                auto app = qobject_cast<SXE::Application *>(content);
                if (app && app != whiteboard) {
                    app->prepare();
                    bindWhiteboard(app);
                } else if (!app && jingle == wbSession && !session) {
                    // Media added by the peer to a whiteboard session: AvCall accepts it for receiving.
                    if (!dynamic_cast<Jingle::RTP::Application *>(content)) {
                        content->remove(Jingle::Reason::UnsupportedApplications);
                    } else {
                        remoteMediaPending = true;
                        withMedia([] { });
                    }
                }
            }
        });
    }

    bool mediaAvailable(const XMPP::Jid &peer) const
    {
        return AvCallManager::isSupported() && account->avCallManager() && account->canCall(peer);
    }

    // Media for a session that started as a whiteboard: AvCall joins the session and adds or accepts RTP
    // contents.
    bool joinMedia()
    {
        if (session)
            return true;
        if (!wbSession || !active || finished || !mediaAvailable(wbSession->peer()))
            return false;
        auto call = account->avCallManager()->joinSession(wbSession);
        if (!call) {
            notifyError(tr("Audio and video are not available."));
            return false;
        }
        bind(call);
        session->setIncomingVideo(view->remoteVideo());
        session->setIncomingPresentation(view->remotePresentation());
        return true;
    }

    void ring(CallRinger::Kind kind, bool playNow = true)
    {
        if (!ringer)
            ringer = new CallRinger(account, kind, playNow, this);
    }

    // Use Psi's configured notification provider (including native DBus
    // popups when enabled) instead of keeping stale errors in the call window.
    void notifyError(const QString &message)
    {
        if (message.isEmpty() || !account || !account->psi())
            return;
        account->psi()->popupManager()->doPopup(
            account, XMPP::Jid(view->peer()), IconsetFactory::iconPtr("status/error"),
            tr("Call error"), QPixmap(), IconsetFactory::iconPtr("psi/avcall"),
            message, false, PopupManager::AlertAvCall);
    }

    void stopRinging() { delete ringer.data(); }

    // Answers to the proposal of this dialog.
    void watchProposals()
    {
        auto wb = account->wbManager();
        connect(wb, &WbManager::proposalRinging, this, [this](const QString &id) {
            if (id == proposalId && !wbSession) {

                ring(CallRinger::Outgoing);
            }
        });
        connect(wb, &WbManager::proposalAccepted, this, [this](const QString &id, const XMPP::Jid &peer) {
            if (id != proposalId || wbSession || finished)
                return;
            view->setPeer(peer.full());

            startWhiteboardSession(peer, id);
        });
        connect(wb, &WbManager::proposalSession, this, [this](const QString &id, SXE::Application *app) {
            if (id != proposalId || wbSession || finished)
                return;
            auto jingle = app->pad()->session();
            bindWhiteboardSession(jingle);
            bindWhiteboard(app);
            jingle->accept();
        });
        connect(wb, &WbManager::proposalClosed, this, [this](const QString &id, const QString &message) {
            if (id != proposalId || wbSession || finished)
                return;
            stopRinging();
            finished = true;
            releaseMedia();
            capture.stop();
            view->setConnecting(false);
            view->setFinished();
            notifyError(message);
        });
    }

    void addWhiteboard(Jingle::Session *jingle)
    {
        auto app = qobject_cast<SXE::Application *>(jingle->newContent(SXE::NS_SVG_WHITEBOARD));
        if (!app) {
            view->setWhiteboardEnabled(false);
            notifyError(tr("Unable to add a whiteboard to this call."));
            return;
        }
        // A content-add refused without an answer (one that crossed the peer's and lost the tie-break)
        // is tried once more, unless the peer's whiteboard took its place.
        QPointer<Jingle::Session> session(jingle);
        connect(app, &Jingle::Application::stateChanged, this,
                [this, session, last = app->state()](Jingle::State state) mutable {
                    const bool refused = state == Jingle::State::Finished && last == Jingle::State::Unacked;
                    last               = state;
                    if (!refused || whiteboardRetried)
                        return;
                    QTimer::singleShot(0, this, [this, session] {
                        if (!session || finished || !active || whiteboardRetried || liveWhiteboard(session))
                            return;
                        whiteboardRetried = true;
                        addWhiteboard(session);
                    });
                });
        jingle->addContent(app);
        bindWhiteboard(app);
    }

    static SXE::Application *liveWhiteboard(Jingle::Session *jingle)
    {
        for (auto content : jingle->contentList())
            if (auto app = qobject_cast<SXE::Application *>(content); app && app->state() < Jingle::State::Finishing)
                return app;
        return nullptr;
    }

    // The policy for the contact: Options > Security and the chat's encryption choice.
    bool endToEndRequired(const XMPP::Jid &peer) const
    {
        return account && account->encryptionController()
            && account->encryptionController()->jingleEndToEndRequired(peer);
    }

    // The protection of the session, shown under the status.
    void watchSecurity(Jingle::Session *jingle)
    {
        requiresEndToEnd = jingle->isEndToEndRequired();
        connect(jingle, &Jingle::Session::peerAuthenticationChanged, this, &Private::updateSecurity,
                Qt::UniqueConnection);
        updateSecurity();
    }

    void updateSecurity()
    {
        auto jingle = jingleSession();
        if (!jingle) {
            if (!finished)
                view->setSecurity({}, false);
            return;
        }
        const auto auth    = jingle->peerAuthentication();
        const auto trust   = XMPP::EncryptionTrustLevel(auth.trustLevel);
        const bool trusted = trust == XMPP::EncryptionTrustLevel::AutomaticallyTrusted
            || trust == XMPP::EncryptionTrustLevel::ManuallyTrusted
            || trust == XMPP::EncryptionTrustLevel::Authenticated;
        verifiedEndToEnd = auth.isValid() && trusted;
        // A whiteboard that only has the message transport goes through the server, maybe protected.
        const auto messages = whiteboard ? qobject_cast<SXE::Transport *>(whiteboard->transport().data()) : nullptr;
        const bool throughServer = messages;
        if (throughServer && !messages->encryption().isEmpty())
            view->setSecurity(tr("End-to-end encrypted with OMEMO; the whiteboard goes through the server"), true,
                              true);
        else if (auth.isValid() && trusted)
            view->setSecurity(tr("End-to-end encrypted, verified with OMEMO"), true);
        else if (auth.isValid())
            view->setSecurity(tr("Encrypted, but the contact's OMEMO device is not trusted"), false);
        else if (throughServer)
            view->setSecurity(tr("Not end-to-end encrypted: the whiteboard goes through the server"), false);
        else if (active)
            view->setSecurity(tr("Encrypted, not verified end-to-end"), false);
        else
            view->setSecurity({}, false);
    }

    bool    refusedForSecurity() const { return requiresEndToEnd && !verifiedEndToEnd; }
    QString securityRefusal() const
    {
        return tr("Refused: the encryption could not be verified with a trusted OMEMO device of the contact. "
                  "See Options > Security.");
    }

    void bindWhiteboard(SXE::Application *app)
    {
        if (wbView) {
            view->stage()->removeTile(wbView);
            wbView = nullptr;
            delete wbDocument;
        }
        whiteboard = app;
        // The dialog keeps the document, so the drawing can be saved after the session. It is a child
        // created after the view, so the dialog deletes it after the whiteboard tile.
        wbDocument = app->document();
        wbDocument->setParent(q);
        wbView = new WbView(wbDocument);
        view->stage()->addTile(wbView, tr("Whiteboard"), CallStage::WhiteboardPriority);
        connect(app, &SXE::Application::syncStateChanged, this, &Private::updateWhiteboard);
        connect(app, &Jingle::Application::sendersChanged, this, &Private::updateWhiteboard);
        connect(app, &Jingle::Application::stateChanged, this, &Private::updateWhiteboard);
        connect(app, &QObject::destroyed, this, &Private::updateWhiteboard, Qt::QueuedConnection);
        updateWhiteboard();
    }

    void updateWhiteboard()
    {
        updateSecurity();
        if (!wbView)
            return;
        const bool live = whiteboard && whiteboard->state() < Jingle::State::Finishing && !finished;
        const bool on   = live && whiteboard->senders() != Jingle::Origin::None;
        // Senders 'none' hides the board for both participants; after the session it stays for saving.
        const bool shown = live ? on && (joined || whiteboard->isHost()) : finished;
        view->stage()->setTileVisible(wbView, shown);
        const bool synchronized
            = live && (whiteboard->isHost() || whiteboard->syncState() == SXE::Application::SyncState::Synchronized);
        wbView->setEditable(synchronized && whiteboard->mayEdit(whiteboard->pad()->session()->role()));
        view->setWhiteboardEnabled(on);
    }

    void toggleWhiteboard(bool enabled)
    {
        if (finished)
            return;
        if (!active) {
            whiteboardWanted = enabled;
            whiteboardChosen = true;
            return;
        }
        if (!whiteboard || whiteboard->state() >= Jingle::State::Finishing) {
            if (enabled && jingleSession())
                addWhiteboard(jingleSession());
            return;
        }
        if (!whiteboard->requestSenders(enabled ? Jingle::Origin::Both : Jingle::Origin::None))
            updateWhiteboard();
    }

    CallDlg           *q;
    PsiAccount        *account = nullptr;
    CallView          *view    = nullptr;
    QPointer<AvCall>   session;
    MediaRuntime::Lease mediaLease;
    QTimer mediaTimeout;
    bool remoteMediaPending = false;
    std::function<void()> pendingMedia;
    ScreenShareCapture capture;
    QTimer             timer;
    QElapsedTimer      elapsed;
    bool               incoming = false;
    bool               active   = false;
    bool               finished = false;
    QString            shareLabel;
    QString            microphoneId;
    QString            cameraId;

    QPointer<SXE::Application> whiteboard;
    QPointer<SXE::Document>    wbDocument;
    QPointer<Jingle::Session>  wbSession;
    QPointer<Jingle::Session>  watchedSession;
    QString                    proposalId;
    QPointer<CallRinger>       ringer;
    bool                       requiresEndToEnd  = false;
    bool                       verifiedEndToEnd  = false;
    WbView                    *wbView            = nullptr;
    bool                       whiteboardWanted  = false;
    bool                       whiteboardChosen  = false; // the user switched it before the call started
    bool                       whiteboardRetried = false;
    Jingle::Origin             whiteboardSenders = Jingle::Origin::Both;
    bool                       joined            = false;
    bool                       trustAsked        = false;
};

CallDlg::CallDlg(PsiAccount *account, QWidget *parent) : QDialog(parent), d(new Private(this))
{
    d->account = account;
    connect(MediaDeviceWatcher::instance(), &MediaDeviceWatcher::capabilitiesChanged, d,
            &Private::updateAvailability);
    connect(account->client()->capsManager(), &XMPP::CapsManager::capsChanged, d,
            &Private::updatePeerAvailability);
    connect(account, static_cast<void (PsiAccount::*)(const XMPP::Jid &, bool)>(&PsiAccount::updateContact), d,
            [this](const XMPP::Jid &jid, bool) { d->updatePeerAvailability(jid); });
    if (account->wbManager())
        d->watchProposals();
    account->dialogRegister(this);
}
CallDlg::~CallDlg()
{
    d->account->dialogUnregister(this);
    delete d;
}
void CallDlg::acceptIncoming()
{
    if (d->incoming)
        d->accept();
}
void CallDlg::setOutgoing(const XMPP::Jid &jid)
{
    if (d->account->callUsesMedia(jid))
        d->prepareMedia();
    if (!jid.resource().isEmpty())
        d->account->client()->capsManager()->requestCaps(jid);
    d->view->setPeer(jid.full());
    d->view->setIncoming(false);
    d->updateAvailability();
}
void CallDlg::setOutgoingWhiteboard(const XMPP::Jid &jid)
{
    setWindowTitle(tr("Whiteboard"));
    setWindowIcon(IconsetFactory::icon("psi/whiteboard").icon());
    d->view->setWhiteboardOnly(true);
    d->view->setWhiteboardEnabled(true);
    if (!jid.resource().isEmpty())
        d->account->client()->capsManager()->requestCaps(jid);
    d->view->setPeer(jid.full());
    d->view->setIncoming(false);
    d->updateAvailability();
}
void CallDlg::setIncoming(AvCall *session)
{
    d->prepareMedia();
    d->incoming = true;
    d->bind(session);
    d->view->setPeer(session->jid().full());
    d->view->setIncoming(true);

    d->updateAvailability();
    // A whiteboard offered with the call is shown as chosen; a call proposal shows it once the session comes.
    if (auto jingle = session->jingleSession();
        (jingle && d->offeredWhiteboard(jingle)) || session->proposedCompanions().contains(SXE::NS_SVG_WHITEBOARD)) {
        d->whiteboardWanted = true;
        d->view->setWhiteboardEnabled(true);
    }
    d->ring(CallRinger::Incoming, false);
}
void CallDlg::setIncomingWhiteboard(XMPP::Jingle::SXE::Application *whiteboard)
{
    auto jingle = whiteboard->pad()->session();
    setWindowTitle(tr("Whiteboard"));
    setWindowIcon(IconsetFactory::icon("psi/whiteboard").icon());
    d->incoming = true;
    d->view->setWhiteboardOnly(true);
    d->view->setPeer(jingle->peer().full());
    d->view->setIncoming(true);

    d->bindWhiteboardSession(jingle);
    d->bindWhiteboard(whiteboard);
    d->updateAvailability();
    d->ring(CallRinger::Incoming, false);
}
void CallDlg::setIncomingWhiteboardProposal(const XMPP::Jid &peer, const QString &proposalId)
{
    setWindowTitle(tr("Whiteboard"));
    setWindowIcon(IconsetFactory::icon("psi/whiteboard").icon());
    d->incoming   = true;
    d->proposalId = proposalId;
    d->view->setWhiteboardOnly(true);
    d->view->setWhiteboardEnabled(true);
    d->view->setPeer(peer.full());
    d->view->setIncoming(true);

    d->updateAvailability();
    d->ring(CallRinger::Incoming, false);
}
