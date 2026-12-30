/*
 * Copyright (C) 2026  Psi Project
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 */

#include "psimediajingle.h"

#include "../psimedia/psimedia.h"
#include "avcallpolicy.h"

#include <iris/xmpp-im/jingle-rtp.h>
#include <iris/jingle-session.h>

#include <QMetaObject>
#include <QPointer>
#include <QSet>
#include <QTimer>

#include <algorithm>
#include <optional>
#include <utility>

bool PsiMediaJingleCapabilities::supportsMedia(const QString &media) const
{
    return available() && ((media == QLatin1String("audio") && audio) || (media == QLatin1String("video") && video));
}

QStringList PsiMediaJingleCapabilities::mediaTypes() const
{
    if (!backendAvailable || !probeComplete || !secureRtp)
        return {};
    QStringList result;
    if (audio)
        result.append(QStringLiteral("audio"));
    if (video)
        result.append(QStringLiteral("video"));
    return result;
}

QString PsiMediaJingleCapabilities::unavailableReason() const
{
    if (!backendAvailable)
        return QStringLiteral("The psimedia provider is unavailable.");
    if (!probeComplete)
        return QStringLiteral("Media codec capabilities are not available yet.");
    if (!secureRtp)
        return QStringLiteral("DTLS-SRTP is unavailable in the current Iris/QCA/libSRTP configuration.");
    if (!audio && !video)
        return QStringLiteral("The media backend reported no usable RTP audio or video codecs.");
    return {};
}

namespace {
namespace RTP = XMPP::Jingle::RTP;

constexpr auto    MidUri                 = "urn:ietf:params:rtp-hdrext:sdes:mid";
constexpr auto    RtcpFbNackPliParameter = "rtcp-fb-nack-pli";
constexpr quint16 DefaultMidExtensionId  = 1;

bool isPliFeedback(const RTP::Feedback &feedback)
{
    return feedback.type.compare(QLatin1String("nack"), Qt::CaseInsensitive) == 0
        && feedback.subtype.compare(QLatin1String("pli"), Qt::CaseInsensitive) == 0 && feedback.parameters.isEmpty();
}

bool feedbackListIsPliOnly(const QList<RTP::Feedback> &feedback)
{
    return std::all_of(feedback.cbegin(), feedback.cend(), isPliFeedback);
}

bool descriptionOffersPli(const RTP::Description &description, const RTP::PayloadType &payload)
{
    if (description.media != QLatin1String("video")
        || payload.name.compare(QLatin1String("VP8"), Qt::CaseInsensitive) != 0)
        return false;
    return std::any_of(description.feedback.cbegin(), description.feedback.cend(), isPliFeedback)
        || std::any_of(payload.feedback.cbegin(), payload.feedback.cend(), isPliFeedback);
}

RTP::Feedback pliFeedback()
{
    RTP::Feedback feedback;
    feedback.type    = QStringLiteral("nack");
    feedback.subtype = QStringLiteral("pli");
    return feedback;
}

RTP::MediaError backendError(const QString &text) { return { RTP::MediaError::Code::Backend, text }; }

RTP::MediaError unsupportedError(const QString &text) { return { RTP::MediaError::Code::Unsupported, text }; }

std::optional<RTP::PayloadType> toRtpPayload(const PsiMedia::PayloadInfo &input)
{
    if (input.id() < 0 || input.id() > 127 || input.name().isEmpty())
        return {};

    RTP::PayloadType result;
    result.id   = quint8(input.id());
    result.name = input.name();
    if (input.clockrate() > 0)
        result.clockrate = quint32(input.clockrate());
    if (input.channels() > 0)
        result.channels = quint8(input.channels());
    if (input.ptime() > 0)
        result.ptime = quint32(input.ptime());
    if (input.maxptime() > 0)
        result.maxptime = quint32(input.maxptime());
    for (const auto &parameter : input.parameters())
        result.parameters.insert(parameter.name, parameter.value);
    return result;
}

std::optional<QList<PsiMedia::PayloadInfo>> toPsiPayloads(const RTP::Description &description)
{
    QList<PsiMedia::PayloadInfo> result;
    for (const auto &payload : description.payloads) {
        if (payload.id > 127 || payload.name.isEmpty())
            return {};
        PsiMedia::PayloadInfo out;
        out.setId(payload.id);
        out.setName(payload.name);
        out.setClockrate(payload.clockrate ? int(*payload.clockrate) : -1);
        out.setChannels(payload.channels ? int(*payload.channels) : -1);
        out.setPtime(payload.ptime ? int(*payload.ptime) : -1);
        out.setMaxptime(payload.maxptime ? int(*payload.maxptime) : -1);
        QList<PsiMedia::PayloadInfo::Parameter> parameters;
        for (auto it = payload.parameters.cbegin(); it != payload.parameters.cend(); ++it) {
            PsiMedia::PayloadInfo::Parameter parameter;
            parameter.name  = it.key();
            parameter.value = it.value();
            parameters.append(parameter);
        }
        if (descriptionOffersPli(description, payload)) {
            PsiMedia::PayloadInfo::Parameter parameter;
            parameter.name  = QString::fromLatin1(RtcpFbNackPliParameter);
            parameter.value = QStringLiteral("true");
            parameters.append(parameter);
        }
        out.setParameters(parameters);
        result.append(out);
    }
    if (result.isEmpty())
        return {};
    return result;
}

bool isSupportedMidExtension(const RTP::HeaderExtension &extension)
{
    return extension.id >= 1 && extension.id <= 255 && extension.uri == QLatin1String(MidUri)
        && extension.senders == XMPP::Jingle::Origin::Both && extension.parameters.isEmpty();
}

std::optional<RTP::HeaderExtension> midAnswerForOffer(const RTP::Description &offer)
{
    QSet<quint16> usedIds;
    for (const auto &extension : offer.headerExtensions) {
        if (extension.id >= 1 && extension.id <= 255)
            usedIds.insert(extension.id);
    }

    for (const auto &extension : offer.headerExtensions) {
        if (extension.uri != QLatin1String(MidUri) || extension.senders != XMPP::Jingle::Origin::Both
            || !extension.parameters.isEmpty())
            continue;

        if (extension.id >= 1 && extension.id <= 255)
            return extension;

        // RFC 8285 extended offer IDs are capability alternatives. Remap one
        // to a free provider-supported wire ID in the answer.
        if (extension.id >= 4096 && extension.id <= 4351) {
            for (quint16 id = 1; id <= 255; ++id) {
                if (usedIds.contains(id))
                    continue;
                auto answer = extension;
                answer.id   = id;
                return answer;
            }
        }
    }
    return {};
}

bool hasUnsupportedAnswerFeatures(const RTP::Description &answer)
{
    if (answer.feedbackTrrInt || answer.extmapAllowMixed || !answer.extensions.isEmpty())
        return true;
    if (!answer.feedback.isEmpty()
        && (answer.media != QLatin1String("video") || !feedbackListIsPliOnly(answer.feedback)))
        return true;
    for (const auto &extension : answer.headerExtensions) {
        if (!isSupportedMidExtension(extension))
            return true;
    }
    for (const auto &payload : answer.payloads) {
        if (payload.feedbackTrrInt || !payload.extensions.isEmpty())
            return true;
        if (!payload.feedback.isEmpty()
            && (answer.media != QLatin1String("video")
                || payload.name.compare(QLatin1String("VP8"), Qt::CaseInsensitive) != 0
                || !feedbackListIsPliOnly(payload.feedback)))
            return true;
    }
    return false;
}

bool payloadMatchesBackend(const RTP::PayloadType &accepted, const RTP::PayloadType &actual)
{
    return accepted.id == actual.id && accepted.name.compare(actual.name, Qt::CaseInsensitive) == 0
        && accepted.clockrate == actual.clockrate && accepted.channels == actual.channels
        && accepted.ptime == actual.ptime && accepted.maxptime == actual.maxptime
        && accepted.parameters == actual.parameters;
}

bool descriptionMatchesBackend(const RTP::Description &accepted, const RTP::Description &actual)
{
    if (accepted.media != actual.media || accepted.rtcpMux != actual.rtcpMux || hasUnsupportedAnswerFeatures(accepted)
        || accepted.payloads.size() != actual.payloads.size())
        return false;

    for (const auto &payload : accepted.payloads) {
        const auto it = std::find_if(actual.payloads.cbegin(), actual.payloads.cend(),
                                     [&](const auto &candidate) { return candidate.id == payload.id; });
        if (it == actual.payloads.cend() || !payloadMatchesBackend(payload, *it))
            return false;
    }
    return true;
}

class BackendSession;

class Endpoint final : public RTP::MediaEndpoint {
public:
    Endpoint(BackendSession *session, QString media, QString name);
    ~Endpoint() override;

    RTP::Description                localOffer() const override { return prepared_.value_or(RTP::Description {}); }
    std::optional<RTP::Description> makeAnswer(const RTP::Description &) const override { return {}; }
    bool acceptsAnswer(const RTP::Description &, const RTP::Description &answer) const override
    {
        return !hasUnsupportedAnswerFeatures(answer);
    }
    bool configure(const RTP::Description &, const RTP::Description &) override { return false; }
    void stop() override;

    const QString  &media() const { return media_; }
    const QString  &name() const { return name_; }
    BackendSession *session() const { return session_; }
    void            setPrepared(RTP::Description description) { prepared_ = std::move(description); }

private:
    friend class BackendSession;
    void backendUnavailable();
    void invalidateSession();

    BackendSession                 *session_ = nullptr;
    QString                         media_;
    QString                         name_;
    std::optional<RTP::Description> prepared_;
    bool                            stopped_ = false;
};

class BackendSession final : public RTP::MediaSession {
public:
    explicit BackendSession(QStringList mediaTypes, BackendSession *owner = nullptr) :
        mediaTypes_(std::move(mediaTypes)), rtp_(PsiMedia::RtpSession::Mode::Secure), owner_(owner)
    {
        if (!rtp_.isValid() || !rtp_.isSecure()) {
            state_ = State::Failed;
            return;
        }

        // Negotiation is intentionally device-independent. Capture gets enabled
        // only by AvCall after the Jingle session has been accepted.
        rtp_.setAudioInputDevice(QString());
        rtp_.setVideoInputDevice(QString());
        connect(&rtp_, &PsiMedia::RtpSession::started, this, [this] {
            if (state_ != State::Starting || !running_ || await_ != Await::Started)
                return;
            state_ = State::Running;
            finishRunning({});
        });
        connect(&rtp_, &PsiMedia::RtpSession::preferencesUpdated, this, [this] {
            if (state_ != State::Running || !running_ || await_ != Await::Preferences)
                return;
            finishRunning({});
        });
        connect(&rtp_, &PsiMedia::RtpSession::stopped, this, [this] {
            if (state_ == State::Stopped || state_ == State::Failed)
                return;
            const bool expected = state_ == State::Stopping;
            state_              = State::Stopped;
            revokeEndpoints();
            if (expected) {
                deferred_.reset();
                running_.reset();
                await_ = Await::None;
                return;
            }
            const auto error = backendError(QStringLiteral("psimedia RTP session stopped unexpectedly"));
            failDeferred(error);
            failCurrentAndCall(error);
        });
        connect(&rtp_, &PsiMedia::RtpSession::error, this, [this] {
            // GstRtpSessionContext has already destroyed its live control before
            // this signal. Capture the provider error while its context still
            // carries lastStatus, then make the adapter terminal before any
            // completion/runtime callback can synchronously tear the call down.
            const auto code  = rtp_.errorCode();
            const auto error = backendError(QStringLiteral("psimedia RTP session error (%1)").arg(int(code)));
            if (state_ == State::Failed || state_ == State::Stopped)
                return;
            state_ = State::Failed;
            revokeEndpoints();
            failDeferred(error);
            failCurrentAndCall(error);
        });
    }

    void retainBackend(std::shared_ptr<const void> lease) { backendLease_ = std::move(lease); }

    ~BackendSession() override
    {
        cancelAll();
        children_.clear(); // codec contexts leave the shared RTP owner before it is destroyed
        detachSecureRtpPacketIo();
        invalidateEndpoints();
        deferred_.reset();
        running_.reset();
        await_ = Await::None;

        // The real psimedia provider requires a live control for stop(). It has
        // no idempotent stop contract and destroys that control before error()/
        // stopped(). Disconnect first, and request stop only while our state
        // proves that the control created by start() is still live. The provider
        // context destructor performs its own synchronous cleanup afterwards.
        rtp_.disconnect(this);
        if (state_ == State::Starting || state_ == State::Running) {
            state_ = State::Stopping;
            rtp_.stop();
        }
    }

    std::unique_ptr<RTP::MediaEndpoint> createEndpoint(const QString &name, const QString &media) override
    {
        if (!mediaTypes_.contains(media) || isTerminalOrStopping() || ownerForContent(name))
            return {};
        if (media == QLatin1String("video") && !owner_ && rtp_.supportsGroupedCapture()) {
            auto child = std::make_unique<BackendSession>(QStringList { media }, this);
            if (!child->rtp_.shareSecureGroupsWith(&rtp_))
                return {};
            child->configurePolicy(QString(), fileInput_, loopFile_, maximumBitrate_);
            auto childPointer = child.get();
            connect(child.get(), &RTP::MediaSession::runtimeError, this,
                    [this, childPointer](const RTP::MediaError &error) {
                        const auto               endpoints = childPointer->endpoints_;
                        QPointer<BackendSession> guard(this);
                        for (auto endpoint : endpoints) {
                            emit endpointError(endpoint, error);
                            if (!guard)
                                return;
                        }
                    });
            auto result = child->createEndpoint(name, media);
            if (result)
                children_.push_back(std::move(child));
            return result;
        }
        for (auto endpoint : endpoints_)
            if (endpoint && endpoint->media() == media)
                return {};
        return std::make_unique<Endpoint>(this, media, name);
    }

    bool supportsGroupedCapture() const { return rtp_.supportsGroupedCapture(); }

    bool setContentLease(const QString &name, std::shared_ptr<const void> lease)
    {
        auto owner = ownerForContent(name);
        if (!owner || owner->isTerminalOrStopping())
            return false;
        owner->captureLease_ = std::move(lease);
        return true;
    }

    BackendSession *ownerForContent(const QString &name)
    {
        for (auto endpoint : endpoints_)
            if (endpoint && endpoint->name() == name)
                return this;
        for (const auto &child : children_)
            if (auto owner = child->ownerForContent(name))
                return owner;
        return nullptr;
    }

    bool setContentCapture(const QString &name, bool enabled, const QString &source)
    {
        auto owner = ownerForContent(name);
        if (!owner || owner->state_ != State::Running)
            return false;
        for (auto endpoint : owner->endpoints_) {
            if (endpoint->name() != name)
                continue;
            if (endpoint->media() == QLatin1String("video")) {
                const auto selected = enabled ? source : QString();
                if (owner->videoCaptureSource_ != selected) {
                    owner->videoCaptureSource_ = selected;
                    owner->rtp_.setVideoInputDevice(selected);
                }
                if (enabled && !source.isEmpty())
                    owner->rtp_.transmitVideo();
                else
                    owner->rtp_.pauseVideo();
            } else {
                const auto selected = enabled ? source : QString();
                if (owner->audioCaptureSource_ != selected) {
                    owner->audioCaptureSource_ = selected;
                    owner->rtp_.setAudioInputDevice(selected);
                }
                if (enabled && !source.isEmpty())
                    owner->rtp_.transmitAudio();
                else
                    owner->rtp_.pauseAudio();
            }
            return true;
        }
        return false;
    }

    bool setContentVideoProfile(const QString &name, const QSize &size, int fps)
    {
        auto owner = ownerForContent(name);
        if (!owner || owner->videoEnabled_ || !size.isValid() || fps <= 0)
            return false;
        owner->videoPreference_.setSize(size);
        owner->videoPreference_.setFps(fps);
        return true;
    }

    bool setContentVideoOutput(const QString &name, PsiMedia::VideoWidget *widget)
    {
        auto owner = ownerForContent(name);
        if (!owner)
            return false;
        owner->setVideoOutput(widget);
        return true;
    }

    bool configureSecureRtpEndpoints(const QList<RTP::SecureRtpEndpoint> &endpoints) override
    {
        QHash<BackendSession *, QList<RTP::SecureRtpEndpoint>> routes;
        routes.insert(this, {});
        for (const auto &child : children_)
            routes.insert(child.get(), {});
        for (const auto &endpoint : endpoints) {
            auto owner = ownerForContent(endpoint.contentName);
            // Older providers/tests may omit the name when only one codec path exists.
            if (!owner && endpoint.contentName.isEmpty() && children_.empty())
                owner = this;
            if (!owner) {
                qWarning("psi media content=%s endpoint=%s route rejected: codec owner unavailable",
                         qUtf8Printable(endpoint.contentName), endpoint.endpointId.toHex().constData());
                return false;
            }
            routes[owner].append(endpoint);
        }
        QHash<BackendSession *, QList<RTP::SecureRtpEndpoint>> previous;
        for (auto it = routes.cbegin(); it != routes.cend(); ++it)
            previous.insert(it.key(), it.key()->configuredEndpoints_);
        for (auto it = routes.cbegin(); it != routes.cend(); ++it) {
            if (it.key()->applyEndpointRoutes(it.value()))
                continue;
            qWarning("psi media owner=%p route update rejected endpoints=%d; restoring previous routes",
                     static_cast<void *>(it.key()), int(it.value().size()));
            for (auto old = previous.cbegin(); old != previous.cend(); ++old)
                old.key()->applyEndpointRoutes(old.value());
            return false;
        }
        return true;
    }

    bool applyEndpointRoutes(const QList<RTP::SecureRtpEndpoint> &endpoints)
    {
        // Empty is teardown and remains valid after failure. New routing state
        // must never revive a terminal backend.
        if (!endpoints.isEmpty() && isTerminalOrStopping()) {
            qWarning("psi media owner=%p route rejected: codec session terminal or stopping",
                     static_cast<void *>(this));
            return false;
        }

        QList<PsiMedia::SecureRtpEndpoint> out;
        out.reserve(endpoints.size());
        for (const auto &endpoint : endpoints) {
            PsiMedia::SecureRtpEndpoint item;
            item.endpointId     = endpoint.endpointId;
            item.associationId  = endpoint.associationId;
            item.media          = endpoint.media;
            item.mid            = endpoint.mid;
            item.midExtensionId = endpoint.midExtensionId;
            item.incomingPayloadTypes.reserve(endpoint.incomingPayloadTypes.size());
            for (auto payload : endpoint.incomingPayloadTypes)
                item.incomingPayloadTypes.append(int(payload));
            item.incomingSsrcs.reserve(endpoint.incomingSsrcs.size());
            for (auto ssrc : endpoint.incomingSsrcs)
                item.incomingSsrcs.append(ssrc);
            item.localSsrcs.reserve(endpoint.localSsrcs.size());
            for (auto ssrc : endpoint.localSsrcs)
                item.localSsrcs.append(ssrc);
            out.append(std::move(item));
        }
        if (!rtp_.configureSecureEndpoints(out))
            return false;
        configuredEndpoints_ = endpoints;
        return true;
    }

    bool configureSecureRtpAssociation(const RTP::SecureRtpParameters &parameters) override
    {
        if (isTerminalOrStopping() || !parameters.isValid())
            return false;

        // SecureRtpSessionContext's ABI accepts QByteArray for plugin
        // compatibility. Keep those non-secure copies scoped to the synchronous
        // configure call and overwrite them immediately afterwards.
        auto localMasterKey   = parameters.localMasterKey.toByteArray();
        auto localMasterSalt  = parameters.localMasterSalt.toByteArray();
        auto remoteMasterKey  = parameters.remoteMasterKey.toByteArray();
        auto remoteMasterSalt = parameters.remoteMasterSalt.toByteArray();

        const bool configured
            = rtp_.configureSecureAssociation(parameters.associationId, parameters.epoch, parameters.profile,
                                              localMasterKey, localMasterSalt, remoteMasterKey, remoteMasterSalt);

        localMasterKey.fill('\0');
        localMasterSalt.fill('\0');
        remoteMasterKey.fill('\0');
        remoteMasterSalt.fill('\0');
        return configured;
    }

    void invalidateSecureRtpAssociation(const QByteArray &associationId, quint64 epoch) override
    {
        rtp_.invalidateSecureAssociation(associationId, epoch);
    }

    bool receiveProtectedRtpPacket(const RTP::SecureRtpPacket &packet) override
    {
        if (isTerminalOrStopping())
            return false;
        PsiMedia::SecureRtpPacket in;
        in.associationId = packet.associationId;
        in.epoch         = packet.epoch;
        in.rawValue      = packet.data;
        in.type
            = packet.kind == RTP::PacketKind::Rtp ? PsiMedia::RtpPacket::Type::Rtp : PsiMedia::RtpPacket::Type::Rtcp;
        return rtp_.receiveProtectedPacket(in);
    }

    bool attachSecureRtpPacketIo(ProtectedPacketWriter writer) override
    {
        detachSecureRtpPacketIo();
        if (!writer || !rtp_.isSecure() || isTerminalOrStopping())
            return false;

        protectedWriter_ = std::move(writer);
        rtp_.setProtectedPacketHandler([this](const PsiMedia::SecureRtpPacket &packet) {
            if (!protectedWriter_ || isTerminalOrStopping())
                return;
            RTP::SecureRtpPacket out;
            out.associationId = packet.associationId;
            out.epoch         = packet.epoch;
            out.data          = packet.rawValue;
            out.kind = packet.type == PsiMedia::RtpPacket::Type::Rtp ? RTP::PacketKind::Rtp : RTP::PacketKind::Rtcp;
            const auto               writer = protectedWriter_;
            QPointer<BackendSession> guard(this);
            writer(out);
            if (!guard)
                return;
        });
        rtp_.setSecureRuntimeErrorHandler([this](const QByteArray &associationId, quint64 epoch,
                                                 PsiMedia::SecureRtpError error) {
            Q_UNUSED(associationId)
            Q_UNUSED(epoch)
            if (isTerminalOrStopping())
                return;
            const auto failure = backendError(QStringLiteral("psimedia secure RTP runtime error (%1)").arg(int(error)));
            state_             = State::Failed;
            revokeEndpoints();
            failDeferred(failure);
            failCurrentAndCall(failure);
        });
        return true;
    }

    void detachSecureRtpPacketIo() override
    {
        protectedWriter_ = {};
        rtp_.setProtectedPacketHandler({});
        rtp_.setSecureRuntimeErrorHandler({});
    }

    void pause(const QString &media)
    {
        if (state_ != State::Running)
            return;
        if (media == QLatin1String("audio"))
            rtp_.pauseAudio();
        else if (media == QLatin1String("video"))
            rtp_.pauseVideo();
    }

    void configurePolicy(const QString &audioOutputDevice, const QString &fileInput, bool loopFile,
                         int maximumSendingBitrate)
    {
        if (isTerminalOrStopping())
            return;
        if (!audioOutputDevice.isEmpty())
            rtp_.setAudioOutputDevice(audioOutputDevice);
        if (!fileInput.isEmpty()) {
            fileInput_ = fileInput;
            loopFile_  = loopFile;
            rtp_.setFileInput(fileInput);
            rtp_.setFileLoopEnabled(loopFile);
        }
        for (const auto &child : children_)
            child->configurePolicy(QString(), fileInput, loopFile, maximumSendingBitrate);
        if (maximumSendingBitrate >= 0) {
            maximumBitrate_ = maximumSendingBitrate;
            rtp_.setMaximumSendingBitrate(maximumSendingBitrate);
        }
    }

    void setVideoOutput(PsiMedia::VideoWidget *widget)
    {
        if (!owner_ && !children_.empty()) {
            children_.front()->setVideoOutput(widget);
            return;
        }
        if (isTerminalOrStopping())
            return;
#ifdef QT_GUI_LIB
        rtp_.setVideoOutputWidget(widget);
#else
        Q_UNUSED(widget)
#endif
    }

    bool startTransmit(bool liveInput, bool audio, const QString &audioInputDevice, bool video,
                       const QString &videoInputDevice)
    {
        bool transmitting = false;
        if (!owner_ && !children_.empty()) {
            transmitting = children_.front()->startTransmit(liveInput, false, QString(), video, videoInputDevice);
            video        = false;
        }
        if (state_ != State::Running)
            return transmitting;
        if (liveInput) {
            rtp_.setAudioInputDevice(audio ? audioInputDevice : QString());
            rtp_.setVideoInputDevice(video ? videoInputDevice : QString());
        }

        if (audio && (liveInput ? !audioInputDevice.isEmpty() : rtp_.canTransmitAudio())) {
            rtp_.transmitAudio();
            transmitting = true;
        } else {
            rtp_.pauseAudio();
        }
        if (video && (liveInput ? !videoInputDevice.isEmpty() : rtp_.canTransmitVideo())) {
            rtp_.transmitVideo();
            transmitting = true;
        } else {
            rtp_.pauseVideo();
        }
        return transmitting;
    }

    void stopTransmit()
    {
        for (const auto &child : children_)
            child->stopTransmit();
        if (state_ != State::Running)
            return;
        rtp_.pauseAudio();
        rtp_.pauseVideo();
        rtp_.setAudioInputDevice(QString());
        rtp_.setVideoInputDevice(QString());
    }

    void registerEndpoint(Endpoint *endpoint) { endpoints_.insert(endpoint); }

    void unregisterEndpoint(Endpoint *endpoint)
    {
        endpoints_.remove(endpoint);
        if (owner_) {
            QPointer<BackendSession> guard(owner_);
            QTimer::singleShot(0, owner_, [guard] {
                if (!guard)
                    return;
                auto &children = guard->children_;
                children.erase(std::remove_if(children.begin(), children.end(),
                                              [](const auto &child) { return child->endpoints_.isEmpty(); }),
                               children.end());
            });
        }
        if (deferred_ && deferred_->endpoint == endpoint)
            deferred_.reset();
        if (running_ && running_->endpoint == endpoint)
            running_->cancelled = true;
    }

protected:
    void beginPrepareLocalOffer(RTP::MediaOperation::Id id, RTP::MediaEndpoint *base,
                                PrepareCompletion completion) override
    {
        Pending operation;
        operation.id                = id;
        operation.kind              = Kind::PrepareOffer;
        operation.endpoint          = checkedEndpoint(base);
        operation.prepareCompletion = std::move(completion);
        submit(std::move(operation));
    }

    void beginPrepareAnswer(RTP::MediaOperation::Id id, RTP::MediaEndpoint *base, const RTP::Description &remote,
                            PrepareCompletion completion) override
    {
        Pending operation;
        operation.id                = id;
        operation.kind              = Kind::PrepareAnswer;
        operation.endpoint          = checkedEndpoint(base);
        operation.remote            = remote;
        operation.prepareCompletion = std::move(completion);
        submit(std::move(operation));
    }

    void beginApplyNegotiation(RTP::MediaOperation::Id id, RTP::MediaEndpoint *base, const RTP::Description &local,
                               const RTP::Description &remote, ApplyCompletion completion) override
    {
        Pending operation;
        operation.id              = id;
        operation.kind            = Kind::Apply;
        operation.endpoint        = checkedEndpoint(base);
        operation.local           = local;
        operation.remote          = remote;
        operation.applyCompletion = std::move(completion);
        submit(std::move(operation));
    }

    void cancelMediaOperation(RTP::MediaOperation::Id id) override
    {
        for (const auto &child : children_)
            child->cancelMediaOperation(id);
        if (deferred_ && deferred_->id == id) {
            deferred_.reset();
            return;
        }
        if (running_ && running_->id == id)
            running_->cancelled = true;
    }

    void timeoutMediaOperation(RTP::MediaOperation::Id id) override
    {
        for (const auto &child : children_)
            child->timeoutMediaOperation(id);
        if (isTerminalOrStopping())
            return;
        const bool ownsRunning  = running_ && running_->id == id;
        const bool ownsDeferred = deferred_ && deferred_->id == id;
        if (!ownsRunning && !ownsDeferred)
            return;

        // psimedia completion signals carry no operation ID. Once one of them
        // misses its deadline, reusing this backend could map a late started/
        // preferencesUpdated signal to newer work. Fail closed without calling
        // stop()/pause(): the real provider may already have destroyed control.
        const RTP::MediaError error { RTP::MediaError::Code::Timeout,
                                      QStringLiteral("psimedia RTP operation timed out") };
        state_ = State::Failed;
        await_ = Await::None;
        running_.reset();
        deferred_.reset();
        revokeEndpoints();
        queueRuntimeError(error);
    }

private:
    enum class Kind { PrepareOffer, PrepareAnswer, Apply };
    enum class Await { None, Started, Preferences };
    enum class State { Unstarted, Starting, Running, Stopping, Stopped, Failed };

    struct Pending {
        RTP::MediaOperation::Id         id       = 0;
        Kind                            kind     = Kind::PrepareOffer;
        Endpoint                       *endpoint = nullptr;
        std::optional<RTP::Description> local;
        std::optional<RTP::Description> remote;
        PrepareCompletion               prepareCompletion;
        ApplyCompletion                 applyCompletion;
        bool                            cancelled = false;
    };

    bool isTerminalOrStopping() const
    {
        return state_ == State::Stopping || state_ == State::Stopped || state_ == State::Failed;
    }

    Endpoint *checkedEndpoint(RTP::MediaEndpoint *base)
    {
        auto endpoint = dynamic_cast<Endpoint *>(base);
        if (!endpoint)
            return nullptr;
        auto owner = ownerForContent(endpoint->name());
        return owner && endpoint->session() == owner && owner->endpoints_.contains(endpoint) ? endpoint : nullptr;
    }

    void submit(Pending operation)
    {
        if (operation.endpoint && operation.endpoint->session() != this) {
            operation.endpoint->session()->submit(std::move(operation));
            return;
        }
        if (!operation.endpoint || !endpoints_.contains(operation.endpoint)) {
            complete(std::move(operation), backendError(QStringLiteral("Invalid psimedia RTP endpoint")));
            return;
        }
        if (isTerminalOrStopping()) {
            complete(std::move(operation), backendError(QStringLiteral("psimedia RTP backend is no longer available")));
            return;
        }
        if (running_) {
            // A cancelled psimedia start/update cannot be interrupted. Iris has
            // already cancelled its operation, but this signal-without-id must be
            // drained before the next operation can be mapped safely.
            if (deferred_) {
                complete(std::move(operation),
                         backendError(QStringLiteral("psimedia RTP deferred operation queue is full")));
                return;
            }
            deferred_ = std::move(operation);
            return;
        }
        start(std::move(operation));
    }

    void start(Pending operation)
    {
        if (!operation.endpoint || !endpoints_.contains(operation.endpoint)) {
            complete(std::move(operation), backendError(QStringLiteral("Invalid psimedia RTP endpoint")));
            return;
        }
        if (isTerminalOrStopping()) {
            complete(std::move(operation), backendError(QStringLiteral("psimedia RTP backend is no longer available")));
            return;
        }

        bool changed = false;
        if (operation.kind == Kind::PrepareOffer || operation.kind == Kind::PrepareAnswer)
            changed |= enableLocal(operation.endpoint->media());

        if (operation.kind == Kind::PrepareAnswer || operation.kind == Kind::Apply) {
            if (!operation.remote) {
                complete(std::move(operation), unsupportedError(QStringLiteral("Missing remote RTP description")));
                return;
            }
            auto remote = toPsiPayloads(*operation.remote);
            if (!remote) {
                complete(std::move(operation), unsupportedError(QStringLiteral("Unsupported remote RTP payloads")));
                return;
            }
            changed |= setRemote(operation.endpoint->media(), *remote);
        }

        if (state_ == State::Unstarted) {
            running_ = std::move(operation);
            await_   = Await::Started;
            state_   = State::Starting;
            rtp_.start();
            return;
        }
        if (state_ != State::Running) {
            complete(std::move(operation), backendError(QStringLiteral("psimedia RTP backend is not runnable")));
            return;
        }
        if (changed) {
            running_ = std::move(operation);
            await_   = Await::Preferences;
            rtp_.updatePreferences();
            return;
        }
        complete(std::move(operation), {});
    }

    bool enableLocal(const QString &media)
    {
        if (media == QLatin1String("audio")) {
            if (audioEnabled_)
                return false;
            QList<PsiMedia::AudioParams> preferences;
            preferences.append(PsiMedia::AudioParams());
            rtp_.setLocalAudioPreferences(preferences);
            audioEnabled_ = true;
            return true;
        }
        if (media == QLatin1String("video")) {
            if (videoEnabled_)
                return false;
            QList<PsiMedia::VideoParams> preferences;
            preferences.append(videoPreference_);
            rtp_.setLocalVideoPreferences(preferences);
            videoEnabled_ = true;
            return true;
        }
        return false;
    }

    bool setRemote(const QString &media, const QList<PsiMedia::PayloadInfo> &payloads)
    {
        if (media == QLatin1String("audio")) {
            if (audioRemote_ == payloads)
                return false;
            audioRemote_ = payloads;
            rtp_.setRemoteAudioPreferences(payloads);
            return true;
        }
        if (media == QLatin1String("video")) {
            if (videoRemote_ == payloads)
                return false;
            videoRemote_ = payloads;
            rtp_.setRemoteVideoPreferences(payloads);
            return true;
        }
        return false;
    }

    std::optional<RTP::Description> backendDescription(Endpoint               *endpoint,
                                                       const RTP::Description *remoteOffer = nullptr) const
    {
        if (!endpoint || !endpoints_.contains(endpoint) || state_ != State::Running)
            return {};
        const auto payloads
            = endpoint->media() == QLatin1String("audio") ? rtp_.localAudioPayloadInfo() : rtp_.localVideoPayloadInfo();
        RTP::Description result;
        result.media   = endpoint->media();
        result.rtcpMux = true;
        if (remoteOffer) {
            if (auto mid = midAnswerForOffer(*remoteOffer))
                result.headerExtensions.append(*mid);
        } else {
            RTP::HeaderExtension mid;
            mid.id      = DefaultMidExtensionId;
            mid.uri     = QString::fromLatin1(MidUri);
            mid.senders = XMPP::Jingle::Origin::Both;
            result.headerExtensions.append(std::move(mid));
        }
        for (const auto &payload : payloads) {
            auto converted = toRtpPayload(payload);
            if (!converted)
                return {};
            if (result.media == QLatin1String("video")
                && converted->name.compare(QLatin1String("VP8"), Qt::CaseInsensitive) == 0) {
                bool enablePli = !remoteOffer;
                if (remoteOffer) {
                    const auto offered
                        = std::find_if(remoteOffer->payloads.cbegin(), remoteOffer->payloads.cend(),
                                       [&](const auto &candidate) { return candidate.id == converted->id; });
                    enablePli = offered != remoteOffer->payloads.cend() && descriptionOffersPli(*remoteOffer, *offered);
                }
                if (enablePli)
                    converted->feedback.append(pliFeedback());
            }
            result.payloads.append(*converted);
        }
        return result.payloads.isEmpty() ? std::nullopt : std::optional<RTP::Description>(std::move(result));
    }

    std::optional<RTP::Description> preparedDescription(Endpoint               *endpoint,
                                                        const RTP::Description *remoteOffer = nullptr)
    {
        auto result = backendDescription(endpoint, remoteOffer);
        if (result)
            endpoint->setPrepared(*result);
        return result;
    }

    bool appliedLocalMatchesBackend(Endpoint *endpoint, const std::optional<RTP::Description> &local) const
    {
        if (!local)
            return false;
        const auto actual = backendDescription(endpoint);
        return actual && descriptionMatchesBackend(*local, *actual);
    }

    void finishRunning(RTP::MediaError error)
    {
        if (!running_)
            return;
        auto operation = std::move(*running_);
        running_.reset();
        await_ = Await::None;
        if (operation.cancelled) {
            startDeferred();
            return;
        }
        complete(std::move(operation), std::move(error));
    }

    void complete(Pending operation, RTP::MediaError error)
    {
        QPointer<BackendSession> guard(this);
        if (operation.kind == Kind::Apply) {
            if (!error && !appliedLocalMatchesBackend(operation.endpoint, operation.local)) {
                error = unsupportedError(
                    QStringLiteral("Negotiated local RTP payloads do not match the psimedia backend"));
            }
            auto completion = std::move(operation.applyCompletion);
            if (completion)
                completion(std::move(error));
        } else {
            std::optional<RTP::Description> description;
            if (!error) {
                const RTP::Description *remoteOffer
                    = operation.kind == Kind::PrepareAnswer && operation.remote ? &*operation.remote : nullptr;
                description = preparedDescription(operation.endpoint, remoteOffer);
            }
            if (!error && !description)
                error = unsupportedError(QStringLiteral("psimedia produced no usable RTP payloads"));
            auto completion = std::move(operation.prepareCompletion);
            if (completion)
                completion(std::move(description), std::move(error));
        }
        if (guard)
            guard->startDeferred();
    }

    void failDeferred(const RTP::MediaError &error)
    {
        if (!deferred_)
            return;
        auto operation = std::move(*deferred_);
        deferred_.reset();
        complete(std::move(operation), error);
    }

    void startDeferred()
    {
        if (running_ || !deferred_)
            return;
        if (isTerminalOrStopping()) {
            deferred_.reset();
            return;
        }
        auto operation = std::move(*deferred_);
        deferred_.reset();
        start(std::move(operation));
    }

    void queueRuntimeError(const RTP::MediaError &error)
    {
        // Keep runtimeError behind any operation-scoped completion already queued
        // by MediaSession. The extra hop keeps sibling teardown out of the first
        // queued completion turn.
        QPointer<BackendSession> guard(this);
        QTimer::singleShot(0, this, [guard, error] {
            if (!guard)
                return;
            QTimer::singleShot(0, guard, [guard, error] {
                if (guard)
                    emit guard->runtimeError(error);
            });
        });
    }

    void failCurrentAndCall(const RTP::MediaError &error)
    {
        const bool               hadRunning = running_.has_value();
        QPointer<BackendSession> guard(this);
        if (hadRunning)
            finishRunning(error);
        if (!guard)
            return;
        if (!hadRunning) {
            emit runtimeError(error);
            return;
        }
        guard->queueRuntimeError(error);
    }

    void revokeEndpoints()
    {
        const auto endpoints = endpoints_;
        for (auto endpoint : endpoints) {
            if (endpoint)
                endpoint->backendUnavailable();
        }
    }

    void invalidateEndpoints()
    {
        const auto endpoints = endpoints_;
        endpoints_.clear();
        for (auto endpoint : endpoints) {
            if (endpoint)
                endpoint->invalidateSession();
        }
    }

    // Released after all child sessions, capture sources and the RTP context.
    std::shared_ptr<const void> backendLease_;
    QStringList                  mediaTypes_;
    // Declared before rtp_: its descriptor must outlive worker/source destruction.
    std::shared_ptr<const void>                  captureLease_;
    PsiMedia::RtpSession         rtp_;
    ProtectedPacketWriter        protectedWriter_;
    State                        state_        = State::Unstarted;
    bool                         audioEnabled_ = false;
    bool                         videoEnabled_ = false;
    QList<PsiMedia::PayloadInfo> audioRemote_;
    QList<PsiMedia::PayloadInfo> videoRemote_;
    Await                        await_ = Await::None;
    std::optional<Pending>       running_;
    std::optional<Pending>       deferred_;
    QPointer<BackendSession>                     owner_;
    QSet<Endpoint *>             endpoints_;
    std::vector<std::unique_ptr<BackendSession>> children_;
    QList<RTP::SecureRtpEndpoint>                configuredEndpoints_;
    int                                          maximumBitrate_ = -1;
    QString                                      audioCaptureSource_;
    QString                                      videoCaptureSource_;
    QString                                      fileInput_;
    bool                                         loopFile_ = false;
    PsiMedia::VideoParams                        videoPreference_;
};

Endpoint::Endpoint(BackendSession *session, QString media, QString name) :
    session_(session), media_(std::move(media)), name_(std::move(name))
{
    if (session_)
        session_->registerEndpoint(this);
}

Endpoint::~Endpoint()
{
    stop();
    if (session_)
        session_->unregisterEndpoint(this);
}

void Endpoint::backendUnavailable() { stopped_ = true; }

void Endpoint::invalidateSession()
{
    backendUnavailable();
    session_ = nullptr;
}

void Endpoint::stop()
{
    if (stopped_)
        return;
    stopped_ = true;
    if (session_)
        session_->pause(media_);
}

class LazyProvider final : public RTP::MediaProvider {
public:
    explicit LazyProvider(std::function<std::shared_ptr<const void>()> acquire) : acquire_(std::move(acquire)) { }

    std::unique_ptr<RTP::MediaSession> createSession() override
    {
        auto lease = acquire_();
        if (!lease)
            return {};
        auto backend = std::make_unique<BackendSession>(mediaTypes());
        backend->retainBackend(std::move(lease));
        return backend;
    }

    QStringList mediaTypes() const override { return { QStringLiteral("audio"), QStringLiteral("video") }; }
    QStringList secureRtpProfiles() const override { return PsiMedia::RtpSession::supportedSecureRtpProfiles(); }

private:
    std::function<std::shared_ptr<const void>()> acquire_;
};

class Provider final : public RTP::MediaProvider {
public:
    explicit Provider(PsiMediaJingleCapabilities capabilities) : capabilities_(std::move(capabilities)) { }

    std::unique_ptr<RTP::MediaSession> createSession() override
    {
        const auto types = capabilities_.mediaTypes();
        return types.isEmpty() || secureRtpProfiles().isEmpty() ? nullptr : std::make_unique<BackendSession>(types);
    }
    QStringList mediaTypes() const override { return capabilities_.mediaTypes(); }
    QStringList secureRtpProfiles() const override
    {
        return capabilities_.available() ? PsiMedia::RtpSession::supportedSecureRtpProfiles() : QStringList {};
    }

private:
    const PsiMediaJingleCapabilities capabilities_;
};

BackendSession *backendSession(XMPP::Jingle::Session *session)
{
    if (!session)
        return nullptr;
    auto pad = qobject_cast<RTP::Pad *>(AvCallPolicy::rawPad(session->applicationPad(RTP::Description::ns())));
    return pad ? dynamic_cast<BackendSession *>(pad->mediaSession()) : nullptr;
}
}

std::shared_ptr<XMPP::Jingle::RTP::MediaProvider>
makeLazyPsiMediaJingleProvider(std::function<std::shared_ptr<const void>()> acquire)
{
    return std::make_shared<LazyProvider>(std::move(acquire));
}

std::shared_ptr<XMPP::Jingle::RTP::MediaProvider>
makePsiMediaJingleProvider(const PsiMediaJingleCapabilities &capabilities)
{
    return std::make_shared<Provider>(capabilities);
}

bool configurePsiMediaJingleSession(XMPP::Jingle::Session *session, const QString &audioOutputDevice,
                                    const QString &fileInput, bool loopFile, int maximumSendingBitrate)
{
    auto backend = backendSession(session);
    if (!backend)
        return false;
    backend->configurePolicy(audioOutputDevice, fileInput, loopFile, maximumSendingBitrate);
    return true;
}

bool setPsiMediaJingleVideoOutput(XMPP::Jingle::Session *session, PsiMedia::VideoWidget *widget)
{
    auto backend = backendSession(session);
    if (!backend)
        return false;
    backend->setVideoOutput(widget);
    return true;
}

bool startPsiMediaJingleTransmit(XMPP::Jingle::Session *session, bool liveInput, bool audio,
                                 const QString &audioInputDevice, bool video, const QString &videoInputDevice)
{
    auto backend = backendSession(session);
    return backend && backend->startTransmit(liveInput, audio, audioInputDevice, video, videoInputDevice);
}

void stopPsiMediaJingleTransmit(XMPP::Jingle::Session *session)
{
    if (auto backend = backendSession(session))
        backend->stopTransmit();
}

bool setPsiMediaJingleContentCapture(XMPP::Jingle::Session *session, const QString &name, bool enabled,
                                     const QString &source)
{
    auto backend = backendSession(session);
    return backend && backend->setContentCapture(name, enabled, source);
}

bool setPsiMediaJingleContentVideoOutput(XMPP::Jingle::Session *session, const QString &name,
                                         PsiMedia::VideoWidget *widget)
{
    auto backend = backendSession(session);
    return backend && backend->setContentVideoOutput(name, widget);
}

bool setPsiMediaJingleContentVideoProfile(XMPP::Jingle::Session *session, const QString &name, const QSize &size,
                                          int fps)
{
    auto backend = backendSession(session);
    return backend && backend->setContentVideoProfile(name, size, fps);
}

bool psiMediaJingleSupportsGroupedCapture(XMPP::Jingle::Session *session)
{
    auto backend = backendSession(session);
    return backend && backend->supportsGroupedCapture();
}

bool setPsiMediaJingleContentCaptureLease(XMPP::Jingle::Session *session, const QString &name,
                                          std::shared_ptr<const void> lease)
{
    auto backend = backendSession(session);
    return backend && backend->setContentLease(name, std::move(lease));
}
