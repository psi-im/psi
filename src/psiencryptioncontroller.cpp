/*
 * psiencryptioncontroller.cpp - application-level encryption registry for Psi
 * Copyright (C) 2026 Sergey Ilinykh
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

#include "psiencryptioncontroller.h"

#include "applicationinfo.h"

#include "iconset.h"
#include "iris/jingle-session.h"
#include "iris/xmpp_caps.h"
#include "iris/xmpp_client.h"
#include "psiaccount.h"
#include "psioptions.h"
#include "userlist.h"

#ifdef IRIS_ENABLE_OMEMO
#include "iris/xmpp_omemo.h"
#include "psiomemostorage.h"
#endif

#include <QAbstractItemView>
#include <QApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QLoggingCategory>
#include <QMenu>
#include <QPointer>
#include <QPushButton>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>
#include <optional>
#include <utility>

namespace {
constexpr auto OpenPgpMethodId = "openpgp";
#ifdef IRIS_ENABLE_OMEMO
Q_LOGGING_CATEGORY(omemoTrustLog, "psi.omemo.trust", QtWarningMsg)
#endif

XMPP::EncryptionJob::Error toIrisError(EncryptionMethodProvider::Error error)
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

EncryptionMethodProvider::Metadata toPluginMetadata(const XMPP::EncryptionMetadata &metadata)
{
    EncryptionMethodProvider::Metadata result;
    result.sender         = metadata.sender.full();
    result.senderDeviceId = metadata.senderDeviceId;
    result.senderKey      = metadata.senderKey;
    result.protocolOnly   = metadata.protocolOnly;
    result.details        = metadata.details;
    return result;
}

XMPP::EncryptionMetadata toIrisMetadata(const QString &methodId, const EncryptionMethodProvider::Metadata &metadata)
{
    XMPP::EncryptionMetadata result;
    result.methodId       = methodId;
    result.sender         = XMPP::Jid(metadata.sender);
    result.senderDeviceId = metadata.senderDeviceId;
    result.senderKey      = metadata.senderKey;
    result.protocolOnly   = metadata.protocolOnly;
    result.details        = metadata.details;
    return result;
}

QString decryptionRecoveryKey(const QString &methodId, const XMPP::EncryptionMetadata &metadata)
{
    return methodId + QLatin1Char('\n') + metadata.sender.bare() + QLatin1Char('\n')
        + QString::number(metadata.senderDeviceId) + QLatin1Char('\n')
        + metadata.details.value(QStringLiteral("omemoProtocol")).toString();
}

EncryptionMethodProvider::Context toPluginContext(const XMPP::EncryptionContext &context)
{
    EncryptionMethodProvider::Context result;
    result.options = context.options;
    result.recipients.reserve(context.recipients.size());
    for (const auto &recipient : context.recipients)
        result.recipients.append(recipient.full());
    if (context.replyTo) {
        result.hasReplyTo = true;
        result.replyTo    = toPluginMetadata(*context.replyTo);
    }
    return result;
}

XMPP::EncryptionMethod::Capabilities toIrisCapabilities(EncryptionMethodProvider::Capabilities capabilities)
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
    return result;
}

#ifdef IRIS_ENABLE_OMEMO
using PsiOmemo::needsManualTrustDecision;

QString formatFingerprint(const QByteArray &fingerprint)
{
    const auto hex = fingerprint.toHex();
    QString    out;
    out.reserve(hex.size() + hex.size() / 8);
    for (qsizetype i = 0; i < hex.size(); i += 8) {
        if (!out.isEmpty())
            out += QLatin1Char(' ');
        out += QString::fromLatin1(hex.mid(i, 8));
    }
    return out;
}

QString omemoProtocolText(XMPP::OmemoProtocols protocols)
{
    QStringList profiles;
    if (protocols.testFlag(XMPP::OmemoProtocol::Omemo2))
        profiles.append(QStringLiteral("OMEMO 2"));
    if (protocols.testFlag(XMPP::OmemoProtocol::Legacy))
        profiles.append(QObject::tr("Legacy OMEMO"));
    return profiles.isEmpty() ? QObject::tr("Unknown") : profiles.join(QStringLiteral(", "));
}
#endif
} // namespace

class PsiEncryptionController::PluginMethodAdapter final : public XMPP::EncryptionMethod {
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
            const auto operations = activeOperations_;
            activeOperations_.clear();
            for (auto it = operations.cbegin(); it != operations.cend(); ++it) {
                delete it.value(); // asks the plugin to cancel queued/asynchronous work
                if (it.key() && !it.key()->isFinished())
                    it.key()->fail(XMPP::EncryptionJob::Error::Cancelled,
                                   QStringLiteral("Encryption plugin was unloaded"));
            }
            pluginSession_.reset();
        }

        XMPP::EncryptionJob *runStanza(bool encrypting, const QDomElement &xml, const XMPP::EncryptionContext &context)
        {
            auto *job = new XMPP::EncryptionJob(this);
            if (!method_ || !pluginSession_) {
                job->fail(XMPP::EncryptionJob::Error::Cancelled,
                          QStringLiteral("Encryption plugin is no longer available"));
                return job;
            }

            auto                         *guard = new QObject(job);
            QPointer<XMPP::EncryptionJob> weakJob(job);
            activeOperations_.insert(job, guard);
            connect(job, &XMPP::EncryptionJob::finished, this, [this, job]() { activeOperations_.remove(job); });
            connect(job, &QObject::destroyed, this, [this, job]() { activeOperations_.remove(job); });
            auto completion = [weakJob, methodId = methodId()](EncryptionMethodProvider::Result result) {
                if (!weakJob || weakJob->isFinished())
                    return;
                if (!result.success) {
                    weakJob->fail(toIrisError(result.error), result.errorString);
                    return;
                }
                weakJob->complete(result.stanza, toIrisMetadata(methodId, result.metadata));
            };

            if (encrypting)
                pluginSession_->encryptStanza(xml, toPluginContext(context), guard, std::move(completion));
            else
                pluginSession_->decryptStanza(xml, toPluginContext(context), guard, std::move(completion));
            return job;
        }

        XMPP::EncryptionJob *runData(bool encrypting, const QByteArray &data, bool streaming = false,
                                     bool final = false)
        {
            auto *job = new XMPP::EncryptionJob(this);
            if (!method_ || !pluginSession_) {
                job->fail(XMPP::EncryptionJob::Error::Cancelled,
                          QStringLiteral("Encryption plugin is no longer available"));
                return job;
            }

            auto                         *guard = new QObject(job);
            QPointer<XMPP::EncryptionJob> weakJob(job);
            activeOperations_.insert(job, guard);
            connect(job, &XMPP::EncryptionJob::finished, this, [this, job]() { activeOperations_.remove(job); });
            connect(job, &QObject::destroyed, this, [this, job]() { activeOperations_.remove(job); });
            auto completion = [weakJob, methodId = methodId()](EncryptionMethodProvider::Result result) {
                if (!weakJob || weakJob->isFinished())
                    return;
                if (!result.success) {
                    weakJob->fail(toIrisError(result.error), result.errorString);
                    return;
                }
                weakJob->complete(result.data, toIrisMetadata(methodId, result.metadata));
            };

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
            return job;
        }

        QPointer<PluginMethodAdapter>                      method_;
        std::unique_ptr<EncryptionMethodProvider::Session> pluginSession_;
        QHash<XMPP::EncryptionJob *, QObject *>            activeOperations_;

        friend class PluginMethodAdapter;
    };

    PluginMethodAdapter(int accountId, EncryptionMethodProvider *provider, QObject *parent = nullptr) :
        XMPP::EncryptionMethod(parent), accountId_(accountId), provider_(provider),
        id_(provider ? provider->id() : QString())
    {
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

    void detachProvider()
    {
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
    QString                   id_;
    QSet<Session *>           sessions_;
};

struct PsiEncryptionController::PluginRegistration {
    int                       accountId = -1;
    EncryptionMethodProvider *provider  = nullptr;
    PluginMethodAdapter      *adapter   = nullptr;
    QMetaObject::Connection   lifetimeConnection;
};

PsiEncryptionController::PsiEncryptionController(PsiAccount *account, XMPP::Client *client,
                                                 const QMap<QString, QString> &selectedMethods,
                                                 const QString &profileDataPath, const QString &accountId,
                                                 QObject *parent) :
    QObject(parent), account_(account), client_(client), selectedMethods_(selectedMethods)
{
    Q_ASSERT(account_);
    Q_ASSERT(client_);

    connect(client_->encryptionManager(), &XMPP::EncryptionManager::methodRegistered, this,
            [this](const QString &) { emit methodsChanged(); });
    connect(client_->encryptionManager(), &XMPP::EncryptionManager::methodUnregistered, this,
            [this](const QString &) { emit methodsChanged(); });
    connect(client_->capsManager(), &XMPP::CapsManager::capsChanged, this,
            [this](const XMPP::Jid &jid) { emit peerAvailabilityChanged(jid); });
    connect(client_, &XMPP::Client::resourceAvailable, this,
            [this](const XMPP::Jid &jid, const XMPP::Resource &) { emit peerAvailabilityChanged(jid); });
    connect(client_, &XMPP::Client::resourceUnavailable, this,
            [this](const XMPP::Jid &jid, const XMPP::Resource &) { emit peerAvailabilityChanged(jid); });
    connect(client_, &XMPP::Client::stanzaDecryptionFailed, this,
            [this](const QString &methodId, const XMPP::Jid &peer, XMPP::EncryptionJob::Error errorCode,
                   const QString &error, const XMPP::EncryptionMetadata &metadata) {
                qWarning().noquote() << QStringLiteral("%1 stanza decryption failed: %2").arg(methodId, error);
                // libomemo-c codes: a message received twice is ignored silently (XEP-0384 section 6); a message
                // no ratchet state accepts comes from a broken session, which the user may repair.
                constexpr int InvalidMac = -1004, InvalidMessage = -1005;
                const int signalError = metadata.details.value(QStringLiteral("signalError")).toInt();
                if (isDuplicateDecryptionFailure(methodId, metadata))
                    return;
                const bool broken = methodId == QLatin1String("omemo")
                    && (signalError == InvalidMac || signalError == InvalidMessage);
                // One notice per sending device and kind of failure, not one per message.
                const QString key = QStringLiteral("%1|%2|%3|%4")
                                        .arg(methodId, metadata.sender.bare())
                                        .arg(metadata.senderDeviceId)
                                        .arg(int(errorCode));
                const qint64     now              = QDateTime::currentMSecsSinceEpoch();
                constexpr qint64 NoticeIntervalMs = 10 * 60 * 1000;
                if (now - decryptionFailureNotices_.value(key, -NoticeIntervalMs) >= NoticeIntervalMs) {
                    decryptionFailureNotices_.insert(key, now);
                    emit encryptionError(peer,
                                         broken ? tr("Could not decrypt a message: the encryption session with this "
                                                     "device is broken (%1)")
                                                      .arg(error)
                                                : tr("Decryption failed: %1").arg(error));
                }
                // The MUC stanza's 'from' is room/nick, not an OMEMO
                // account. Never fetch a bundle or request trust for the
                // conference JID. Once MUC sender resolution supplies a real
                // bare JID in the metadata, the normal repair flow applies.
                const bool isMuc = account_->groupchats().contains(peer.bare());
                const bool unresolvedMucSender = isMuc
                    && (metadata.sender.bare().isEmpty() || metadata.sender.bare() == peer.bare());
                // In a MUC a rejected/changed identity must also lead to an
                // explicit trust or repair decision, never silent dismissal.
                // This is only safe once Iris resolved the actual sender.
                const bool mucUntrusted = isMuc && !unresolvedMucSender
                    && errorCode == XMPP::EncryptionJob::Error::UntrustedIdentity;
                // Historical ciphertext can be undecryptable even with a
                // healthy current ratchet. Never repair a live session or
                // prompt for trust in response to replay failures.
                if (metadata.details.value(QStringLiteral("archiveReplay")).toBool()) {
                    qCDebug(omemoTrustLog) << "Skip session recovery for archived message" << peer.full();
                    return;
                }
                if ((errorCode == XMPP::EncryptionJob::Error::NoSession || broken || mucUntrusted)
                    && !unresolvedMucSender)
                    recoverDecryption(methodId, peer, metadata);
            });
    connect(account_, &PsiAccount::pgpKeyChanged, this, [this]() {
        emit methodStateChanged(QString::fromLatin1(OpenPgpMethodId));
        emit methodsChanged();
    });

    // A local-network identity has no server PEP service for OMEMO bundles.
    // Leave the normal plugin method registration available to direct transports.
    if (account_->isServerless())
        return;
#ifdef IRIS_ENABLE_OMEMO
    omemoStorage_ = std::make_unique<PsiOmemoStorage>(profileDataPath, accountId);
    if (omemoStorage_->isOpen()) {
        legacyOmemoEnabled_  = omemoStorage_->legacyEnabledJids();
        legacyOmemoDisabled_ = omemoStorage_->legacyDisabledJids();
        omemo_               = new XMPP::OmemoEncryption(client_, omemoStorage_.get(), omemoStorage_.get(), this);
        // Psi uses explicit device verification. Unknown identities are learned
        // so their fingerprints can be shown, but they cannot be used for a
        // newly built outgoing session until the user makes a decision.
        omemo_->setNewIdentityTrustLevel(XMPP::EncryptionTrustLevel::Undecided);
        omemo_->setAcceptedSessionBuildingTrustLevels(XMPP::EncryptionTrustLevel::ManuallyTrusted
                                                      | XMPP::EncryptionTrustLevel::Authenticated);

        // Preserve historical trust decisions from the old OMEMO plugin.
        for (const auto &device : omemo_->devices()) {
            if (device.identityKey.isEmpty() || !device.protocols.testFlag(XMPP::OmemoProtocol::Legacy))
                continue;
            const auto legacyTrust = omemoStorage_->legacyTrust(device.owner.bare(), device.id);
            if (!legacyTrust || device.trust != XMPP::EncryptionTrustLevel::Undecided)
                continue;
            switch (*legacyTrust) {
            case PsiOmemoStorage::LegacyTrust::Trusted:
                omemo_->setTrustLevel(device.owner, device.identityKey, XMPP::EncryptionTrustLevel::ManuallyTrusted);
                break;
            case PsiOmemoStorage::LegacyTrust::Untrusted:
                omemo_->setTrustLevel(device.owner, device.identityKey, XMPP::EncryptionTrustLevel::Distrusted);
                break;
            case PsiOmemoStorage::LegacyTrust::Undecided:
                break;
            }
        }

        connect(omemo_, &XMPP::OmemoEncryption::trustChanged, this,
                [this](const XMPP::Jid &owner, const QByteArray &identityKey, XMPP::EncryptionTrustLevel level) {
                    qCDebug(omemoTrustLog)
                        << "trust-saved owner=" << owner.bare() << "level=" << int(level) << "key-tag="
                        << QCryptographicHash::hash(identityKey, QCryptographicHash::Sha256).toHex().left(12);
                    if (!omemoStorage_ || !omemo_)
                        return;
                    for (const auto &device : omemo_->devices(owner)) {
                        if (device.identityKey != identityKey
                            || !device.protocols.testFlag(XMPP::OmemoProtocol::Legacy))
                            continue;
                        const auto legacy = level == XMPP::EncryptionTrustLevel::Distrusted
                            ? PsiOmemoStorage::LegacyTrust::Untrusted
                            : (level == XMPP::EncryptionTrustLevel::Undecided ? PsiOmemoStorage::LegacyTrust::Undecided
                                                                              : PsiOmemoStorage::LegacyTrust::Trusted);
                        omemoStorage_->setLegacyTrust(owner.bare(), device.id, legacy);
                    }
                    emit methodStateChanged(XMPP::OmemoEncryption::methodId());
                });
        connect(omemo_, &XMPP::OmemoEncryption::deviceChanged, this,
                [this](const XMPP::Jid &, uint32_t) { emit methodStateChanged(XMPP::OmemoEncryption::methodId()); });
        connect(omemo_, &XMPP::OmemoEncryption::deviceRemoved, this,
                [this](const XMPP::Jid &, uint32_t) { emit methodStateChanged(XMPP::OmemoEncryption::methodId()); });
        connect(omemo_, &XMPP::OmemoEncryption::readyChanged, this,
                [this](bool) { emit methodStateChanged(XMPP::OmemoEncryption::methodId()); });
        connect(omemo_, &XMPP::OmemoEncryption::warning, this,
                [this](const QString &message) { emit encryptionError({}, message); });
    } else {
        qWarning() << "Could not open OMEMO storage:" << omemoStorage_->errorString();
    }
#else
    Q_UNUSED(profileDataPath);
    Q_UNUSED(accountId);
#endif
}

PsiEncryptionController::~PsiEncryptionController()
{
    // OmemoEncryption unregisters itself from EncryptionManager in its
    // destructor. Do not turn that teardown notification into methodsChanged():
    // observers may already be going away during account/application shutdown.
    disconnect(client_->encryptionManager(), nullptr, this, nullptr);

    const auto providers = pluginMethods_.keys();
    for (auto *provider : providers)
        unregisterPluginMethod(provider);

#ifdef IRIS_ENABLE_OMEMO
    // OmemoEncryption is a QObject child while its storage is a C++ member.
    // Destroy it explicitly before member destruction so it cannot observe an
    // already-destroyed storage backend from QObject's base destructor.
    delete omemo_;
    omemo_ = nullptr;
#endif
}

XMPP::Client *PsiEncryptionController::client() const { return client_; }

QList<PsiEncryptionController::MethodInfo>
PsiEncryptionController::methods(XMPP::EncryptionMethod::Capabilities capabilities) const
{
    QList<MethodInfo> result;

    if ((capabilities == XMPP::EncryptionMethod::Capabilities {}
         || capabilities == XMPP::EncryptionMethod::Capabilities(XMPP::EncryptionMethod::XmppStanza))
        && account_->hasPgp() && PsiOptions::instance()->getOption("plugins.auto-load.openpgp", false).toBool()) {
        MethodInfo pgp;
        pgp.id             = QString::fromLatin1(OpenPgpMethodId);
        pgp.name           = QStringLiteral("OpenPGP");
        pgp.icon           = IconsetFactory::icon("psi/cryptoYes").icon();
        pgp.capabilities   = XMPP::EncryptionMethod::XmppStanza;
        pgp.uiCapabilities = EncryptionMethodProvider::KeyManagement;
        result.append(pgp);
    }

    const auto nativeMethods = client_->encryptionManager()->methods(capabilities);
    for (const auto &[id, name] : nativeMethods) {
        if (account_->isServerless() && id == QLatin1String("omemo"))
            continue;
        MethodInfo info;
        info.id           = id;
        info.name         = name;
        info.capabilities = client_->encryptionManager()->method(id)->capabilities();

        if (auto *provider = pluginProvider(id)) {
            info.pluginProvided = true;
            info.icon           = provider->icon();
            info.uiCapabilities = provider->uiCapabilities();
        }
#ifdef IRIS_ENABLE_OMEMO
        else if (id == XMPP::OmemoEncryption::methodId()) {
            info.icon           = IconsetFactory::icon("psi/omemo").icon();
            info.uiCapabilities = EncryptionMethodProvider::KeyManagement | EncryptionMethodProvider::DeviceManagement
                | EncryptionMethodProvider::TrustManagement;
        }
#endif
        result.append(info);
    }

    return result;
}

bool PsiEncryptionController::hasMethod(const QString &methodId) const
{
    if (methodId.isEmpty())
        return true;
    // OMEMO device/bundle discovery requires server PEP. Direct transports
    // still support separately registered encryption methods such as OTR.
    if (account_->isServerless() && methodId == QLatin1String("omemo"))
        return false;
    if (methodId == QLatin1String(OpenPgpMethodId))
        return account_->hasPgp() && PsiOptions::instance()->getOption("plugins.auto-load.openpgp", false).toBool();
    return client_->encryptionManager()->method(methodId) != nullptr;
}

PsiEncryptionController::MethodInfo PsiEncryptionController::methodInfo(const QString &methodId) const
{
    for (const auto &info : methods(XMPP::EncryptionMethod::Capabilities {})) {
        if (info.id == methodId)
            return info;
    }
    return {};
}

XMPP::EncryptionMethod::GroupchatRequirements
PsiEncryptionController::groupchatRequirements(const QString &methodId) const
{
    auto *method = client_->encryptionManager()->method(methodId);
    return method && method->capabilities().testFlag(XMPP::EncryptionMethod::Groupchat)
        ? method->groupchatRequirements() : XMPP::EncryptionMethod::GroupchatRequirements {};
}

QString PsiEncryptionController::groupchatAvailabilityError(const QString &methodId, bool roomInfoKnown,
                                                             bool membersOnly, bool nonAnonymous) const
{
    using Method = XMPP::EncryptionMethod;
    auto *method = client_->encryptionManager()->method(methodId);
    const auto caps = Method::XmppStanza | Method::Groupchat;
    if (!method || (method->capabilities() & caps) != caps)
        return tr("The selected encryption method does not support groupchat");
    const auto requirements = method->groupchatRequirements();
    if (!roomInfoKnown && requirements != Method::GroupchatRequirements {})
        return tr("Checking room encryption requirements");
    if (requirements.testFlag(Method::MembersOnly) && !membersOnly)
        return tr("This encryption method requires a members-only room");
    if (requirements.testFlag(Method::NonAnonymous) && !nonAnonymous)
        return tr("This encryption method requires a non-anonymous room");
    return {};
}

void PsiEncryptionController::populateMethodMenu(
    QMenu *menu, XMPP::EncryptionMethod::Capabilities capabilities, const QString &current,
    const std::function<QString(const QString &)> &unavailableReason,
    const std::function<void(const QString &)> &select) const
{
    auto *plain = menu->addAction(tr("No encryption"));
    plain->setCheckable(true);
    plain->setChecked(current.isEmpty());
    connect(plain, &QAction::triggered, menu, [select]() { select({}); });

    bool found = current.isEmpty();
    for (const auto &info : methods(capabilities)) {
        auto *action = menu->addAction(info.icon, info.name);
        action->setCheckable(true);
        action->setData(info.id);
        action->setChecked(current == info.id);
        found = found || current == info.id;
        const auto reason = unavailableReason(info.id);
        action->setEnabled(reason.isEmpty());
        action->setToolTip(reason);
        connect(action, &QAction::triggered, menu, [select, id = info.id]() { select(id); });
    }
    if (!found) {
        const auto info = methodInfo(current);
        auto *action = menu->addAction(tr("%1 (unavailable)").arg(info.name.isEmpty() ? current : info.name));
        action->setCheckable(true);
        action->setChecked(true);
        action->setEnabled(false);
    }
}

bool PsiEncryptionController::isDuplicateDecryptionFailure(const QString &methodId,
                                                          const XMPP::EncryptionMetadata &metadata) const
{
    return methodId == QLatin1String("omemo")
        && metadata.details.value(QStringLiteral("signalError")).toInt() == -1001;
}

void PsiEncryptionController::requestGroupchatTrustDecision(const QString &methodId, const QList<XMPP::Jid> &members,
                                                            QWidget *parent, QObject *scope,
                                                            std::function<void(bool)> completion)
{
    reviewGroupchatTrust(methodId, members, 0, false, QPointer<QWidget>(parent), QPointer<QObject>(scope), completion);
}

void PsiEncryptionController::reviewGroupchatTrust(const QString &methodId, const QList<XMPP::Jid> &members, int next,
                                                   bool reviewed, const QPointer<QWidget> &parent,
                                                   const QPointer<QObject> &scope,
                                                   const std::function<void(bool)> &completion)
{
    if (!scope)
        return;
#ifdef IRIS_ENABLE_OMEMO
    if (methodId == XMPP::OmemoEncryption::methodId()) {
        for (int i = next; i < members.size(); ++i) {
            const bool requested = requestTrustDecision(
                methodId, members.at(i), false, parent.data(),
                [this, methodId, members, i, parent, scope, completion](bool approved) {
                    if (!scope)
                        return;
                    if (approved)
                        reviewGroupchatTrust(methodId, members, i + 1, true, parent, scope, completion);
                    else if (completion)
                        completion(false);
                }, 0, QStringLiteral("omemo2"));
            if (requested)
                return;
        }
    }
#else
    Q_UNUSED(methodId)
    Q_UNUSED(members)
    Q_UNUSED(next)
    Q_UNUSED(parent)
#endif
    if (completion)
        completion(reviewed);
}

QString PsiEncryptionController::explicitlySelectedMethod(const XMPP::Jid &jid) const
{
    // Empty means either no explicit preference or explicitly unencrypted.
    // Both must keep a MUC on the original plaintext path.
    return selectedMethods_.value(jid.bare());
}

QString PsiEncryptionController::selectedMethod(const XMPP::Jid &jid) const
{
    const QString bare = jid.bare();
    if (bare.isEmpty())
        return {};

    const auto explicitMethod = selectedMethods_.constFind(bare);
    if (explicitMethod != selectedMethods_.cend())
        return *explicitMethod;

    // Migration policy: retain the old OpenPGP/OMEMO per-contact defaults
    // until the user explicitly chooses a method in the unified selector.
    if (account_->hasPgp() && PsiOptions::instance()->getOption("plugins.auto-load.openpgp", false).toBool()) {
        const bool alwaysPgp = PsiOptions::instance()->getOption("options.pgp.always-enabled", false).toBool();
        if (alwaysPgp || account_->isPgpEnabled(jid))
            return QString::fromLatin1(OpenPgpMethodId);
    }

#ifdef IRIS_ENABLE_OMEMO
    if (!account_->isServerless() && omemo_ && omemoStorage_) {
        const bool alwaysEnabled
            = PsiOptions::instance()->getOption("plugins.options.omemo.always-enabled", false).toBool();
        const bool enabledByDefault
            = PsiOptions::instance()->getOption("plugins.options.omemo.enabled-by-default", false).toBool();
        if (alwaysEnabled || (enabledByDefault && !legacyOmemoDisabled_.contains(bare))
            || legacyOmemoEnabled_.contains(bare)) {
            return XMPP::OmemoEncryption::methodId();
        }
    }
#endif
    return {};
}

void PsiEncryptionController::configureJingleSession(XMPP::Jingle::Session *session) const
{
    if (!session)
        return;
    const auto methodId = selectedMethod(session->peer());
    // The choice and local preference originate in Psi's UI. Iris binds the
    // method to an encryption session and validates every Jingle transport.
    session->setEncryptionMethod(methodId);
    using Policy = XMPP::Jingle::EncryptionPolicy;
    session->setEncryptionPolicy(jingleEndToEndRequired(session->peer()) ? Policy::Required
                                : methodId.isEmpty() ? Policy::Disabled : Policy::Preferred);
}

bool PsiEncryptionController::jingleEndToEndRequired(const XMPP::Jid &jid) const
{
    return !selectedMethod(jid).isEmpty()
        && PsiOptions::instance()->getOption(QStringLiteral("options.media.require-end-to-end"), false).toBool();
}

bool PsiEncryptionController::jingleEndToEndPreferred(const XMPP::Jid &jid) const
{
    return !selectedMethod(jid).isEmpty();
}

bool PsiEncryptionController::requestJingleTrustDecision(const XMPP::Jid &jid, QWidget *parent,
                                                         std::function<void()> completion)
{
#ifdef IRIS_ENABLE_OMEMO
    if (selectedMethod(jid) != XMPP::OmemoEncryption::methodId())
        return false;
    // The call goes on whatever the answer is; the end-to-end policy decides what it may use.
    return requestTrustDecision(XMPP::OmemoEncryption::methodId(), jid.withResource(QString()), false, parent,
                                [completion = std::move(completion)](bool) {
                                    if (completion)
                                        completion();
                                });
#else
    Q_UNUSED(jid)
    Q_UNUSED(parent)
    Q_UNUSED(completion)
    return false;
#endif
}

bool PsiEncryptionController::setSelectedMethod(const XMPP::Jid &jid, const QString &methodId)
{
    const QString bare = jid.bare();
    if (bare.isEmpty())
        return false;
    if (!methodId.isEmpty() && !hasMethod(methodId))
        return false;
    if (selectedMethods_.contains(bare) && selectedMethods_.value(bare) == methodId)
        return true;

    selectedMethods_.insert(bare, methodId); // empty means explicit plaintext
    syncLegacySelection(bare, methodId);
    emit selectedMethodChanged(XMPP::Jid(bare), methodId);
    return true;
}

void PsiEncryptionController::adoptIncomingGroupchatMethod(const XMPP::Jid &room, const QString &methodId)
{
    // Only authenticated live messages may establish an initial preference.
    // An explicit plaintext choice or another selected method is not replaced.
    if (selectedMethods_.contains(room.bare()))
        return;
    using Method = XMPP::EncryptionMethod;
    auto *method = client_->encryptionManager()->method(methodId);
    const auto required = Method::XmppStanza | Method::Groupchat;
    if (method && (method->capabilities() & required) == required)
        setSelectedMethod(room, methodId);
}

QMap<QString, QString> PsiEncryptionController::selectedMethods() const { return selectedMethods_; }

void PsiEncryptionController::setSelectedMethods(const QMap<QString, QString> &methods)
{
    if (selectedMethods_ == methods)
        return;
    selectedMethods_ = methods;
    emit methodsChanged();
}

XMPP::Jid PsiEncryptionController::capabilityJid(const XMPP::Jid &jid) const
{
    if (!jid.resource().isEmpty())
        return jid;

    auto *item = account_->findFirstRelevant(jid);
    if (!item || !item->isAvailable() || item->userResourceList().isEmpty())
        return jid;

    const auto priority = item->userResourceList().priority();
    if (priority == item->userResourceList().end())
        return jid;
    return jid.withResource(priority->name());
}

PsiEncryptionController::Availability PsiEncryptionController::availability(const QString   &methodId,
                                                                            const XMPP::Jid &jid) const
{
    if (methodId.isEmpty())
        return Availability::Available;
    if (!hasMethod(methodId))
        return Availability::Unavailable;

    // OpenPGP is a legacy Psi-only method; native and plugin methods are
    // registered with Iris and report their own availability.
    if (methodId == QLatin1String(OpenPgpMethodId))
        return Availability::Available;

    switch (client_->encryptionManager()->availability(methodId, capabilityJid(jid))) {
    case XMPP::EncryptionMethod::Availability::Available:
        return Availability::Available;
    case XMPP::EncryptionMethod::Availability::Unavailable:
        return Availability::Unavailable;
    case XMPP::EncryptionMethod::Availability::Unknown:
        return Availability::Unknown;
    }
    return Availability::Unknown;
}

void PsiEncryptionController::reportError(const XMPP::Jid &jid, const QString &message)
{
    emit encryptionError(jid, message);
}

void PsiEncryptionController::recoverDecryption(const QString &methodId, const XMPP::Jid &displayPeer,
                                                const XMPP::EncryptionMetadata &metadata)
{
    if (!client_ || metadata.methodId != methodId || !metadata.sender.isValid() || metadata.senderDeviceId == 0)
        return;

    const QString recoveryKey = decryptionRecoveryKey(methodId, metadata);
    if (decryptionRecoveriesActive_.contains(recoveryKey))
        return;

    constexpr qint64 RecoveryCooldownMs = 60 * 1000;
    const qint64     now                = QDateTime::currentMSecsSinceEpoch();
    for (auto it = decryptionRecoveryAttempts_.begin(); it != decryptionRecoveryAttempts_.end();) {
        if (now < it.value() || now - it.value() >= RecoveryCooldownMs)
            it = decryptionRecoveryAttempts_.erase(it);
        else
            ++it;
    }
    if (now - decryptionRecoveryAttempts_.value(recoveryKey, 0) < RecoveryCooldownMs)
        return;
    decryptionRecoveryAttempts_.insert(recoveryKey, now);
    decryptionRecoveriesActive_.insert(recoveryKey);

    // Resolving the public bundle is deliberately separate from creating the
    // session. XEP-0384 requires explicit user interaction before a client
    // replaces a session in response to a decryption error.
    auto *method = client_->encryptionManager()->method(methodId);
    auto *job    = method ? method->prepareDecryptionRecovery(metadata) : nullptr;
    if (!job) {
        decryptionRecoveriesActive_.remove(recoveryKey);
        return;
    }

    const auto finish = [this, job, methodId, displayPeer, recoveryKey]() {
        decryptionRecoveriesActive_.remove(recoveryKey);
        if (!job->success()) {
            emit encryptionError(displayPeer, tr("Could not prepare session recovery: %1").arg(job->errorString()));
            job->deleteLater();
            return;
        }

        const auto prepared = job->metadata();
        job->deleteLater();
        const bool requested = requestTrustDecision(
            methodId, prepared.sender, false, nullptr,
            [this, methodId, displayPeer, prepared](bool approved) {
                if (approved)
                    performDecryptionRecovery(methodId, displayPeer, prepared);
            },
            prepared.senderDeviceId, prepared.details.value(QStringLiteral("omemoProtocol")).toString(),
            PsiOmemo::DeviceDecision::RepairSession);
        if (!requested) {
            emit encryptionError(displayPeer,
                                 tr("Session recovery was not offered because the sending device is unavailable or "
                                    "explicitly distrusted."));
        }
    };
    if (job->isFinished())
        finish();
    else
        connect(job, &XMPP::EncryptionJob::finished, this, finish);
}

void PsiEncryptionController::performDecryptionRecovery(const QString &methodId, const XMPP::Jid &displayPeer,
                                                        const XMPP::EncryptionMetadata &metadata)
{
    const QString recoveryKey = decryptionRecoveryKey(methodId, metadata);
    if (!client_ || decryptionRecoveriesActive_.contains(recoveryKey))
        return;
    decryptionRecoveriesActive_.insert(recoveryKey);

    auto *method = client_->encryptionManager()->method(methodId);
    auto *job    = method ? method->recoverDecryption(metadata) : nullptr;
    if (!job) {
        decryptionRecoveriesActive_.remove(recoveryKey);
        return;
    }

    const auto finish = [this, job, displayPeer, metadata, recoveryKey]() {
        decryptionRecoveriesActive_.remove(recoveryKey);
        if (job->success()) {
            emit encryptionError(
                displayPeer,
                tr("Sent a new key exchange to %1 device %2. Future messages from it can be decrypted, but the "
                   "failed message must be sent again.")
                    .arg(metadata.sender.bare())
                    .arg(metadata.senderDeviceId));
            job->deleteLater();
            return;
        }
        emit encryptionError(displayPeer, tr("Session recovery failed: %1").arg(job->errorString()));
        job->deleteLater();
    };
    if (job->isFinished())
        finish();
    else
        connect(job, &XMPP::EncryptionJob::finished, this, finish);
}

bool PsiEncryptionController::registerPluginMethod(int accountId, EncryptionMethodProvider *provider,
                                                   QObject *pluginLifetime)
{
    if (!provider || provider->id().isEmpty() || pluginMethods_.contains(provider))
        return false;
    if (provider->id() == QLatin1String(OpenPgpMethodId) || client_->encryptionManager()->method(provider->id()))
        return false;

    auto *registration      = new PluginRegistration;
    registration->accountId = accountId;
    registration->provider  = provider;
    registration->adapter   = new PluginMethodAdapter(accountId, provider, this);

    pluginMethodsById_.insert(provider->id(), provider);
    pluginMethods_.insert(provider, registration);

    auto *adapter = registration->adapter;
    if (!client_->encryptionManager()->registerMethod(adapter)) {
        pluginMethodsById_.remove(provider->id());
        pluginMethods_.remove(provider);
        delete adapter;
        delete registration;
        return false;
    }

    if (pluginLifetime) {
        pluginMethods_.value(provider)->lifetimeConnection = connect(
            pluginLifetime, &QObject::destroyed, this, [this, provider]() { unregisterPluginMethod(provider); });
    }
    return true;
}

void PsiEncryptionController::unregisterPluginMethod(EncryptionMethodProvider *provider)
{
    auto it = pluginMethods_.find(provider);
    if (it == pluginMethods_.end())
        return;

    auto *registration = it.value();
    pluginMethods_.erase(it);
    pluginMethodsById_.remove(registration->adapter->id());
    disconnect(registration->lifetimeConnection);

    registration->adapter->detachProvider();
    client_->encryptionManager()->unregisterMethod(registration->adapter);
    delete registration->adapter;
    delete registration;
}

void PsiEncryptionController::pluginMethodStateChanged(EncryptionMethodProvider *provider)
{
    const auto it = pluginMethods_.constFind(provider);
    if (it == pluginMethods_.cend())
        return;
    emit methodStateChanged(it.value()->adapter->id());
}

QWidget *PsiEncryptionController::createSettingsWidget(const QString &methodId, QWidget *parent) const
{
    auto *provider = pluginProvider(methodId);
    if (!provider)
        return nullptr;
    const auto &registration = pluginMethods_.value(provider);
    return provider->createSettingsWidget(registration->accountId, parent);
}

QWidget *PsiEncryptionController::createKeyManagementWidget(const QString &methodId, const XMPP::Jid &jid,
                                                            QWidget *parent) const
{
    auto *provider = pluginProvider(methodId);
    if (!provider)
        return nullptr;
    const auto &registration = pluginMethods_.value(provider);
    return provider->createKeyManagementWidget(registration->accountId, jid.full(), parent);
}

QWidget *PsiEncryptionController::createDeviceManagementWidget(const QString &methodId, const XMPP::Jid &jid,
                                                               QWidget *parent) const
{
    auto *provider = pluginProvider(methodId);
    if (!provider)
        return nullptr;
    const auto &registration = pluginMethods_.value(provider);
    return provider->createDeviceManagementWidget(registration->accountId, jid.full(), parent);
}

QWidget *PsiEncryptionController::createTrustManagementWidget(const QString &methodId, const XMPP::Jid &jid,
                                                              QWidget *parent) const
{
    auto *provider = pluginProvider(methodId);
    if (!provider)
        return nullptr;
    const auto &registration = pluginMethods_.value(provider);
    return provider->createTrustManagementWidget(registration->accountId, jid.full(), parent);
}

bool PsiEncryptionController::requestTrustDecision(const QString &methodId, const XMPP::Jid &peer,
                                                   bool includeOwnDevices, QWidget *parent,
                                                   std::function<void(bool)> completion, quint32 deviceId,
                                                   const QString &profile, PsiOmemo::DeviceDecision purpose)
{
#ifdef IRIS_ENABLE_OMEMO
    if (!omemo_ || methodId != XMPP::OmemoEncryption::methodId())
        return false;

    const QString peerBare = peer.bare();
    if (peerBare.isEmpty())
        return false;
    const QString peerAddress = deviceId != 0 && !peer.resource().isEmpty() ? peer.full() : peerBare;
    const bool    isRecovery  = purpose == PsiOmemo::DeviceDecision::RepairSession;

    const QString                      ownBare = client_->jid().bare();
    std::optional<XMPP::OmemoProtocol> profileFilter;
    if (profile == QLatin1String("legacy"))
        profileFilter = XMPP::OmemoProtocol::Legacy;
    else if (profile == QLatin1String("omemo2"))
        profileFilter = XMPP::OmemoProtocol::Omemo2;

    const auto collectDevices = [this, peerBare, ownBare, includeOwnDevices, deviceId, profileFilter, purpose]() {
        auto candidates = omemo_->devices(XMPP::Jid(peerBare));
        if (includeOwnDevices && !ownBare.isEmpty() && ownBare != peerBare)
            candidates.append(omemo_->devices(XMPP::Jid(ownBare)));
        return PsiOmemo::devicesForDecision(candidates, deviceId, profileFilter, purpose,
                                            client_->jid(), omemo_->ownDeviceId());
    };

    const auto initialPending = collectDevices();
    qCDebug(omemoTrustLog) << "decision account=" << ownBare << "peer=" << peerBare
                           << "reason=" << (isRecovery ? "session-repair" : "identity-verification")
                           << "device=" << deviceId << "local-device=" << omemo_->ownDeviceId()
                           << "profile=" << profile << "own-devices=" << includeOwnDevices
                           << "pending=" << initialPending.size();
    for (const auto &device : initialPending) {
        qCDebug(omemoTrustLog)
            << "pending owner=" << device.owner.bare() << "device=" << device.id << "profile=" << int(device.protocol)
            << "trust=" << int(device.trust) << "has-session=" << device.hasSession
            << "key-tag=" << QCryptographicHash::hash(device.identityKey, QCryptographicHash::Sha256).toHex().left(12);
    }
    if (initialPending.isEmpty())
        return false;

    // Coalesce simultaneous failed sends for the same trust scope into one
    // prompt. All callers are resumed after the single user decision.
    const QString promptKey = peerBare + QLatin1Char('|') + (includeOwnDevices ? QLatin1Char('1') : QLatin1Char('0'))
        + QLatin1Char('|') + QString::number(deviceId) + QLatin1Char('|') + profile + QLatin1Char('|')
        + QString::number(int(purpose));
    if (completion)
        trustPromptWaiters_[promptKey].append(std::move(completion));
    if (trustPromptsActive_.contains(promptKey))
        return true;
    trustPromptsActive_.insert(promptKey);

    QPointer<QWidget> parentGuard(parent);
    QTimer::singleShot(
        0, this,
        [this, promptKey, peerBare, peerAddress, includeOwnDevices, deviceId, isRecovery, parentGuard,
         collectDevices]() mutable {
            auto pending      = collectDevices();
            bool retryAllowed = false;

            if (!pending.isEmpty()) {
                auto   *dialogParent = parentGuard ? parentGuard.data() : QApplication::activeWindow();
                QDialog dialog(dialogParent);
                dialog.setWindowTitle(isRecovery ? tr("Repair OMEMO session") : tr("Review OMEMO devices"));
                dialog.setModal(true);

                auto *layout             = new QVBoxLayout(&dialog);
                bool  recoveryNeedsTrust = false;
                for (const auto &device : std::as_const(pending))
                    recoveryNeedsTrust = recoveryNeedsTrust || needsManualTrustDecision(device.trust);

                QString introText = !isRecovery
                    ? tr("New OMEMO device keys need a trust decision before they can be used for outgoing encrypted "
                         "messages. Device names are provided by the device owner and, for OMEMO 2, verified against "
                         "its "
                         "identity key.")
                    : tr("Psi could not decrypt a message from this device because the local session is missing. "
                         "Review "
                         "the device and explicitly approve creating a new session. Device names are provided by the "
                         "device owner and, for OMEMO 2, verified against its identity key.");
                if (isRecovery && !recoveryNeedsTrust)
                    introText += tr("\n\nThis device's identity key is already trusted. Only its encryption session "
                                    "needs to be repaired.");
                auto *intro = new QLabel(introText, &dialog);
                intro->setWordWrap(true);
                layout->addWidget(intro);

                auto *tree = new QTreeWidget(&dialog);
                tree->setColumnCount(4);
                tree->setHeaderLabels({ tr("Device"), tr("Address"), tr("Profile"), tr("Fingerprint") });
                tree->setRootIsDecorated(false);
                tree->setSelectionMode(QAbstractItemView::NoSelection);
                tree->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
                tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
                tree->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
                tree->header()->setSectionResizeMode(3, QHeaderView::Stretch);

                for (qsizetype i = 0; i < pending.size(); ++i) {
                    const auto   &device     = pending.at(i);
                    auto         *item       = new QTreeWidgetItem(tree);
                    const QString deviceName = device.label.isEmpty() ? tr("Unnamed device (%1)").arg(device.id)
                                                                      : tr("%1 (%2)").arg(device.label).arg(device.id);
                    const bool    ownDevice  = device.owner.bare() == client_->jid().bare();
                    const QString address
                        = deviceId != 0 && device.owner.bare() == peerBare ? peerAddress : device.owner.bare();
                    item->setText(0, deviceName);
                    item->setText(1, ownDevice ? tr("Your account (%1)").arg(address) : address);
                    item->setText(2, omemoProtocolText(device.protocols));
                    item->setText(3, formatFingerprint(device.identityKey));
                    item->setToolTip(0,
                                     device.label.isEmpty()
                                         ? tr("This device did not publish a verifiable name.")
                                         : tr("The device name was verified against this OMEMO identity key."));
                    if (!isRecovery) {
                        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
                        item->setCheckState(0, Qt::Checked);
                    }
                    item->setData(0, Qt::UserRole, static_cast<int>(i));
                }
                layout->addWidget(tree);

                QString hintText;
                if (isRecovery) {
                    hintText
                        = tr("Repair creates a fresh Double Ratchet session and sends an empty OMEMO key exchange. "
                             "It cannot recover the missed message; the sender must send it again. Distrust prevents "
                             "session recovery.");
                } else if (includeOwnDevices) {
                    hintText
                        = tr("Trust allows selected contact devices to receive encrypted messages and selected "
                             "devices of your own account to decrypt message copies. Distrust excludes those devices. "
                             "Not now leaves them undecided and cancels this encrypted send.");
                } else {
                    hintText
                        = tr("Trust marks the selected sender devices as trusted. Distrust marks them as explicitly "
                             "untrusted. Not now keeps the message visible but leaves the devices undecided.");
                }
                auto *hint = new QLabel(hintText, &dialog);
                hint->setWordWrap(true);
                layout->addWidget(hint);

                auto         *buttons        = new QDialogButtonBox(&dialog);
                const QString trustText      = !isRecovery
                         ? tr("Trust selected")
                         : (recoveryNeedsTrust ? tr("Trust and repair") : tr("Repair session"));
                auto         *trustButton    = buttons->addButton(trustText, QDialogButtonBox::AcceptRole);
                auto         *distrustButton = buttons->addButton(
                    deviceId == 0 ? tr("Distrust selected") : tr("Distrust device"), QDialogButtonBox::DestructiveRole);
                auto *notNowButton = buttons->addButton(tr("Not now"), QDialogButtonBox::RejectRole);
                layout->addWidget(buttons);

                enum class Action { None, Trust, Distrust };
                Action action = Action::None;
                connect(trustButton, &QPushButton::clicked, &dialog, [&dialog, &action]() {
                    action = Action::Trust;
                    dialog.accept();
                });
                connect(distrustButton, &QPushButton::clicked, &dialog, [&dialog, &action]() {
                    action = Action::Distrust;
                    dialog.accept();
                });
                connect(notNowButton, &QPushButton::clicked, &dialog, &QDialog::reject);

                dialog.resize(760, 340);
                dialog.exec();

                if (action != Action::None) {
                    for (int row = 0; row < tree->topLevelItemCount(); ++row) {
                        auto *item = tree->topLevelItem(row);
                        if (!isRecovery && item->checkState(0) != Qt::Checked)
                            continue;
                        const int index = item->data(0, Qt::UserRole).toInt();
                        if (index < 0 || index >= static_cast<int>(pending.size()))
                            continue;
                        const auto &device = pending.at(index);
                        if (action == Action::Trust && !needsManualTrustDecision(device.trust))
                            continue;
                        const auto level = action == Action::Trust ? XMPP::EncryptionTrustLevel::ManuallyTrusted
                                                                   : XMPP::EncryptionTrustLevel::Distrusted;
                        if (!omemo_->setTrustLevel(device.owner, device.identityKey, level))
                            emit encryptionError(device.owner, tr("Could not save the OMEMO trust decision."));
                    }
                    if (!isRecovery) {
                        retryAllowed = collectDevices().isEmpty();
                    } else if (action == Action::Trust) {
                        retryAllowed        = true;
                        const auto accepted = omemo_->acceptedSessionBuildingTrustLevels();
                        for (const auto &device : std::as_const(pending)) {
                            if (!accepted.testFlag(omemo_->trustLevel(device.owner, device.identityKey))) {
                                retryAllowed = false;
                                break;
                            }
                        }
                    }
                }
            }

            trustPromptsActive_.remove(promptKey);
            const auto waiters = trustPromptWaiters_.take(promptKey);
            for (const auto &waiter : waiters) {
                if (waiter)
                    waiter(retryAllowed);
            }
        });
    return true;
#else
    Q_UNUSED(methodId);
    Q_UNUSED(peer);
    Q_UNUSED(includeOwnDevices);
    Q_UNUSED(parent);
    Q_UNUSED(completion);
    Q_UNUSED(deviceId);
    Q_UNUSED(profile);
    Q_UNUSED(purpose);
    return false;
#endif
}

#ifdef IRIS_ENABLE_OMEMO
XMPP::OmemoEncryption *PsiEncryptionController::omemoEncryption() const { return omemo_; }

void PsiEncryptionController::setUpOmemo(const QString &deviceLabel)
{
    if (!omemo_)
        return;
    // A null label on reconnect preserves the existing device name. Only a
    // new identity needs a default; a non-null label is an explicit UI edit.
    const auto label = deviceLabel.isNull() && !omemo_->ownDeviceId() ? ApplicationInfo::name() : deviceLabel;
    auto      *job   = omemo_->setUp(label);
    const auto report = [this, job]() {
        if (!job->success()) {
            emit encryptionError({}, tr("OMEMO setup failed: %1").arg(job->errorString()));
            return;
        }
        // Own devices that publish no bundle at all cannot receive anything; they are retired from the device
        // lists so contacts stop seeing them. A device that is alive announces itself again.
        auto      *sanitize = omemo_->sanitizeOwnPep();
        const auto done     = [sanitize]() {
            if (!sanitize->success())
                qWarning("OMEMO own device check failed: %s", qUtf8Printable(sanitize->errorString()));
            sanitize->deleteLater();
        };
        if (sanitize->isFinished())
            done();
        else
            connect(sanitize, &XMPP::EncryptionJob::finished, this, done);
    };
    if (job->isFinished()) {
        report();
        job->deleteLater();
    } else {
        connect(job, &XMPP::EncryptionJob::finished, this, report);
        connect(job, &XMPP::EncryptionJob::finished, job, &QObject::deleteLater);
    }
}
#endif

EncryptionMethodProvider *PsiEncryptionController::pluginProvider(const QString &methodId) const
{
    return pluginMethodsById_.value(methodId, nullptr);
}

void PsiEncryptionController::syncLegacySelection(const QString &bareJid, const QString &methodId)
{
    account_->setPgpEnabled(XMPP::Jid(bareJid), methodId == QLatin1String(OpenPgpMethodId));

#ifdef IRIS_ENABLE_OMEMO
    if (omemoStorage_ && omemoStorage_->isOpen()) {
        const bool omemoSelected = methodId == XMPP::OmemoEncryption::methodId();
        const bool enabledByDefault
            = PsiOptions::instance()->getOption("plugins.options.omemo.enabled-by-default", false).toBool();
        if (enabledByDefault) {
            omemoStorage_->setLegacyDisabled(bareJid, !omemoSelected);
            if (omemoSelected)
                legacyOmemoDisabled_.remove(bareJid);
            else
                legacyOmemoDisabled_.insert(bareJid);
        } else {
            omemoStorage_->setLegacyEnabled(bareJid, omemoSelected);
            if (omemoSelected)
                legacyOmemoEnabled_.insert(bareJid);
            else
                legacyOmemoEnabled_.remove(bareJid);
        }
    }
#else
    Q_UNUSED(bareJid);
#endif
}
