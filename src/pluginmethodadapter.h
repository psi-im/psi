// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "encryptionmethodprovider.h"
#include <iris/xmpp_encryption.h>
#include <QHash>
#include <QPointer>
#include <QSet>
#include <memory>

namespace PsiPluginEncryption {
inline XMPP::EncryptionJob::Error toIrisError(EncryptionMethodProvider::Error error)
{
    using PluginError = EncryptionMethodProvider::Error;
    using IrisError   = XMPP::EncryptionJob::Error;
    switch (error) {
    case PluginError::None:
        return IrisError::None;
    case PluginError::Unsupported:
        return IrisError::Unsupported;
    case PluginError::InvalidInput:
        return IrisError::InvalidInput;
    case PluginError::NoRecipients:
        return IrisError::NoRecipients;
    case PluginError::NoSession:
        return IrisError::NoSession;
    case PluginError::UntrustedIdentity:
        return IrisError::UntrustedIdentity;
    case PluginError::CryptoError:
        return IrisError::CryptoError;
    case PluginError::AuthenticationFailed:
        return IrisError::AuthenticationFailed;
    case PluginError::ProtocolError:
        return IrisError::ProtocolError;
    case PluginError::StorageError:
        return IrisError::StorageError;
    case PluginError::NetworkError:
        return IrisError::NetworkError;
    case PluginError::Cancelled:
        return IrisError::Cancelled;
    }
    return IrisError::ProtocolError;
}

inline EncryptionMethodProvider::Metadata toPluginMetadata(const XMPP::EncryptionMetadata &metadata)
{
    EncryptionMethodProvider::Metadata result;
    result.sender         = metadata.sender.full();
    result.senderDeviceId = metadata.senderDeviceId;
    result.senderKey      = metadata.senderKey;
    result.protocolOnly   = metadata.protocolOnly;
    result.details        = metadata.details;
    result.fullContentAuthenticated = metadata.fullContentAuthenticated;
    result.ciphertextFingerprint = metadata.ciphertextFingerprint;
    return result;
}

inline XMPP::EncryptionMetadata toIrisMetadata(const QString &methodId, const EncryptionMethodProvider::Metadata &metadata)
{
    XMPP::EncryptionMetadata result;
    result.methodId       = methodId;
    result.sender         = XMPP::Jid(metadata.sender);
    result.senderDeviceId = metadata.senderDeviceId;
    result.senderKey      = metadata.senderKey;
    result.protocolOnly   = metadata.protocolOnly;
    result.details        = metadata.details;
    result.fullContentAuthenticated = metadata.fullContentAuthenticated;
    result.ciphertextFingerprint = metadata.ciphertextFingerprint;
    return result;
}

inline EncryptionMethodProvider::Context toPluginContext(const XMPP::EncryptionContext &context)
{
    EncryptionMethodProvider::Context result;
    result.options = context.options;
    result.requireFullContent = context.requireFullContent;
    result.recipients.reserve(context.recipients.size());
    for (const auto &recipient : context.recipients)
        result.recipients.append(recipient.full());
    if (context.replyTo) {
        result.hasReplyTo = true;
        result.replyTo    = toPluginMetadata(*context.replyTo);
    }
    return result;
}

inline XMPP::EncryptionMethod::Capabilities toIrisCapabilities(EncryptionMethodProvider::Capabilities capabilities)
{
    XMPP::EncryptionMethod::Capabilities result;
    if (capabilities.testFlag(EncryptionMethodProvider::XmppStanza))
        result |= XMPP::EncryptionMethod::XmppStanza;
    if (capabilities.testFlag(EncryptionMethodProvider::DataMessage))
        result |= XMPP::EncryptionMethod::DataMessage;
    if (capabilities.testFlag(EncryptionMethodProvider::DataStream))
        result |= XMPP::EncryptionMethod::DataStream;
    if (capabilities.testFlag(EncryptionMethodProvider::Groupchat))
        result |= XMPP::EncryptionMethod::Groupchat;
    if (capabilities.testFlag(EncryptionMethodProvider::TextBodyOnly))
        result |= XMPP::EncryptionMethod::TextBodyOnly;
    if (capabilities.testFlag(EncryptionMethodProvider::PlaintextDeliveryReceipts))
        result |= XMPP::EncryptionMethod::PlaintextDeliveryReceipts;
    if (capabilities.testFlag(EncryptionMethodProvider::FullContent))
        result |= XMPP::EncryptionMethod::FullContent;
    return result;
}


class PluginMethodAdapter final : public XMPP::EncryptionMethod {
public:
    class Session final : public XMPP::EncryptedSession {
    public:
        Session(PluginMethodAdapter *method, const XMPP::EncryptionContext &context,
                EncryptionMethodProvider::Session *pluginSession, QObject *parent = nullptr) :
            XMPP::EncryptedSession(method ? method->id() : QString(), context, parent), method_(method),
            pluginSession_(pluginSession)
        {
            if (method)
                method->sessions_.insert(this);
        }

        ~Session() override
        {
            detachProvider();
            if (method_)
                method_->sessions_.remove(this);
        }

        XMPP::EncryptionJob *doEncrypt(const QDomElement &xml, const XMPP::EncryptionContext &context) override
        {
            // Only a body-only provider may use the explicit body fallback.
            if (context.bodyOnlyFallback() && !context.requireFullContent
                && (!method_ || !method_->capabilities().testFlag(FullContent))) {
                const auto fallback = bodyOnlyMessage(xml);
                if (fallback.isNull()) {
                    auto *job = new XMPP::EncryptionJob(this);
                    job->fail(XMPP::EncryptionJob::Error::InvalidInput, QStringLiteral("Missing encrypted body fallback"));
                    return job;
                }
                return runStanza(true, fallback.documentElement(), context);
            }
            return runStanza(true, xml, context);
        }

        XMPP::EncryptionJob *doDecrypt(const QDomElement &xml, const XMPP::EncryptionContext &context) override
        {
            return runStanza(false, xml, context);
        }

        XMPP::EncryptionJob *doEncrypt(const QByteArray &data) override { return runData(true, data); }

        XMPP::EncryptionJob *doDecrypt(const QByteArray &data) override { return runData(false, data); }

        XMPP::EncryptionJob *doEncryptChunk(const QByteArray &chunk, bool final) override
        {
            return runData(true, chunk, true, final);
        }

        XMPP::EncryptionJob *doDecryptChunk(const QByteArray &chunk, bool final) override
        {
            return runData(false, chunk, true, final);
        }

    private:
        void detachProvider()
        {
            while (!activeOperations_.isEmpty()) {
                const auto it = activeOperations_.begin();
                const QPointer<XMPP::EncryptionJob> job(it.key());
                auto *guard = it.value();
                activeOperations_.erase(it);
                delete guard; // Cancels the plugin's queued/asynchronous work.
                if (job && !job->isFinished())
                    job->fail(XMPP::EncryptionJob::Error::Cancelled,
                              QStringLiteral("Encryption plugin was unloaded"));
            }
            pluginSession_.reset();
        }

        template <typename Start>
        XMPP::EncryptionJob *runOperation(Start start, bool stanza, const QDomDocument &document = {})
        {
            auto *job = new XMPP::EncryptionJob(this);
            if (!method_ || !pluginSession_) {
                job->fail(XMPP::EncryptionJob::Error::Cancelled,
                          QStringLiteral("Encryption plugin is no longer available"));
                return job;
            }

            auto *guard = new QObject(job);
            activeOperations_.insert(job, guard);
            connect(job, &XMPP::EncryptionJob::finished, this, [this, job]() { activeOperations_.remove(job); });
            connect(job, &QObject::destroyed, this, [this, job]() { activeOperations_.remove(job); });
            auto completion = [weakJob = QPointer<XMPP::EncryptionJob>(job), lifetime = QPointer<QObject>(guard),
                               methodId = methodId(), stanza, document,
                               fullContent = method_->capabilities().testFlag(FullContent)](EncryptionMethodProvider::Result result) {
                Q_UNUSED(document); // Qt 5 element handles may outlive their caller's document.
                if (!lifetime || !weakJob || weakJob->isFinished())
                    return;
                auto metadata = toIrisMetadata(methodId, result.metadata);
                metadata.fullContentAuthenticated &= fullContent && !metadata.protocolOnly;
                if (!result.success) {
                    weakJob->fail(toIrisError(result.error), result.errorString, metadata);
                } else if (!stanza) {
                    weakJob->complete(result.data, metadata);
                } else if (result.stanza.isNull() && !metadata.protocolOnly) {
                    weakJob->fail(XMPP::EncryptionJob::Error::ProtocolError,
                                  QStringLiteral("Encryption plugin returned an empty stanza"), metadata);
                } else {
                    weakJob->complete(result.stanza, metadata);
                }
            };
            start(guard, std::move(completion));
            return job;
        }

        XMPP::EncryptionJob *runStanza(bool encrypting, const QDomElement &xml, const XMPP::EncryptionContext &context)
        {
            return runOperation([&](QObject *guard, EncryptionMethodProvider::Completion completion) {
                if (encrypting)
                    pluginSession_->encryptStanza(xml, toPluginContext(context), guard, std::move(completion));
                else
                    pluginSession_->decryptStanza(xml, toPluginContext(context), guard, std::move(completion));
            }, true, xml.ownerDocument());
        }

        XMPP::EncryptionJob *runData(bool encrypting, const QByteArray &data, bool streaming = false,
                                     bool final = false)
        {
            return runOperation([&](QObject *guard, EncryptionMethodProvider::Completion completion) {
                if (streaming) {
                    if (encrypting)
                        pluginSession_->encryptChunk(data, final, guard, std::move(completion));
                    else
                        pluginSession_->decryptChunk(data, final, guard, std::move(completion));
                } else if (encrypting) {
                    pluginSession_->encryptData(data, guard, std::move(completion));
                } else {
                    pluginSession_->decryptData(data, guard, std::move(completion));
                }
            }, false);
        }

        QPointer<PluginMethodAdapter>                      method_;
        std::unique_ptr<EncryptionMethodProvider::Session> pluginSession_;
        QHash<XMPP::EncryptionJob *, QObject *>            activeOperations_;

        friend class PluginMethodAdapter;
    };

    PluginMethodAdapter(int accountId, EncryptionMethodProvider *provider, QObject *parent = nullptr) :
        XMPP::EncryptionMethod(parent), accountId_(accountId), provider_(provider),
        id_(provider ? provider->id() : QString()), announcedFeatures_(features())
    {
        if (auto *object = dynamic_cast<QObject *>(provider))
            routing_ = qobject_cast<EncryptionRoutingProvider *>(object);
    }

    QString      id() const override { return id_; }
    QString      name() const override { return provider_ ? provider_->name() : id_; }
    Capabilities capabilities() const override
    {
        return provider_ ? toIrisCapabilities(provider_->capabilities()) : Capabilities {};
    }
    GroupchatRequirements groupchatRequirements() const override
    {
        GroupchatRequirements result;
        if (!provider_ || !capabilities().testFlag(Groupchat))
            return result;
        const auto requirements = provider_->groupchatRequirements();
        if (requirements.testFlag(EncryptionMethodProvider::MembersOnly))
            result |= MembersOnly;
        if (requirements.testFlag(EncryptionMethodProvider::NonAnonymous))
            result |= NonAnonymous;
        if (requirements.testFlag(EncryptionMethodProvider::MemberJids))
            result |= MemberJids;
        return result;
    }
    XMPP::EncryptedSession *startSession(Capabilities capabilities, const XMPP::EncryptionContext &context) override
    {
        if (!provider_ || (capabilities & this->capabilities()) != capabilities)
            return nullptr;
        auto *pluginSession = provider_->startSession(accountId_, toPluginContext(context));
        if (!pluginSession)
            return nullptr;
        return new Session(this, context, pluginSession);
    }
    XMPP::Features features() const override
    {
        return provider_ ? XMPP::Features(provider_->features()) : XMPP::Features();
    }
    void updateFeatures()
    {
        const auto current = features();
        if (!(announcedFeatures_ == current)) {
            announcedFeatures_ = current;
            emit featuresChanged();
        }
    }
    bool canDecrypt(const QDomElement &stanza) const override
    {
        return provider_ && provider_->canDecrypt(accountId_, stanza);
    }
    Availability availability(const XMPP::Jid &peer) const override
    {
        if (!provider_)
            return Availability::Unavailable;
        switch (provider_->availability(accountId_, peer.full())) {
        case EncryptionMethodProvider::Availability::Available:
            return Availability::Available;
        case EncryptionMethodProvider::Availability::Unavailable:
            return Availability::Unavailable;
        case EncryptionMethodProvider::Availability::Unknown:
            return Availability::Unknown;
        }
        return Availability::Unknown;
    }

    bool fullContentAvailable(const XMPP::Jid &peer) const override
    {
        return provider_ && capabilities().testFlag(FullContent)
            && provider_->fullContentAvailable(accountId_, peer.full());
    }
    QString stanzaFingerprint(const QDomElement &stanza) const override
    {
        return provider_ ? provider_->stanzaFingerprint(accountId_, stanza) : QString();
    }

    XMPP::Jid prepareRoutedMessage(const XMPP::Jid &address, const XMPP::Jid &identity,
                                   XMPP::EncryptionContext &operation) const override
    {
        if (!provider_)
            return {};
        if (!routing_)
            return EncryptionMethod::prepareRoutedMessage(address, identity, operation);
        using Peer = EncryptionRoutingProvider::Peer;
        switch (routing_->routedMessagePeer(accountId_, address.full(), identity.full())) {
        case Peer::Address:
            return address;
        case Peer::Identity:
            if (!identity.isValid() || identity.node().isEmpty() || identity.compare(address, false))
                return {};
            operation.recipients = { identity };
            return identity;
        case Peer::Reject:
            return {};
        }
        return {};
    }

    QString liveMessageKey(const QDomElement &stanza) const override
    {
        return routing_ && routing_->canCoalesceLiveMessage(accountId_, stanza) ? stanzaFingerprint(stanza) : QString();
    }

    void detachProvider()
    {
        routing_ = nullptr;
        const auto sessions = sessions_;
        sessions_.clear();
        for (auto *session : sessions) {
            if (session) {
                session->detachProvider();
                session->method_ = nullptr;
            }
        }
        provider_ = nullptr;
    }

    int                       accountId_ = -1;
    EncryptionMethodProvider *provider_  = nullptr;
    EncryptionRoutingProvider *routing_ = nullptr;
    QString                   id_;
    XMPP::Features            announcedFeatures_;
    QSet<Session *>           sessions_;
};

} // namespace PsiPluginEncryption
