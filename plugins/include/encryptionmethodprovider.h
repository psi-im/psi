/*
 * encryptionmethodprovider.h - plugin-side end-to-end encryption method API
 * Copyright (C) 2026 Sergey Ilinykh
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

#ifndef ENCRYPTIONMETHODPROVIDER_H
#define ENCRYPTIONMETHODPROVIDER_H

#include <QByteArray>
#include <QDomElement>
#include <QFlags>
#include <QIcon>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QVariantList>
#include <QtPlugin>

#include <functional>
#include <utility>

class QObject;
class QWidget;

/**
 * Psi plugin-side abstraction of an encryption method.
 *
 * This interface deliberately contains no Iris/XMPP implementation types.
 * Psi adapts it internally to the encryption backend used by the application.
 * A provider is owned by the plugin and must remain alive while registered.
 */
class EncryptionMethodProvider {
public:
    enum Capability {
        XmppStanza  = 0x01,
        DataMessage = 0x02,
        DataStream  = 0x04,
        Groupchat   = 0x08, // Protect the entire groupchat message, including references.
        TextBodyOnly = 0x10, // Cannot protect standalone non-text message notifications.
        PlaintextDeliveryReceipts = 0x20, // Protocol explicitly permits unencrypted live delivery receipts.
        FullContent = 0x40, // Honors requireFullContent without exposing unprotected extensions.
    };
    Q_DECLARE_FLAGS(Capabilities, Capability)

    enum GroupchatRequirement {
        MembersOnly = 0x01,
        NonAnonymous = 0x02,
        MemberJids = 0x04,
    };
    Q_DECLARE_FLAGS(GroupchatRequirements, GroupchatRequirement)

    enum UiCapability {
        Settings         = 0x01,
        KeyManagement    = 0x02,
        DeviceManagement = 0x04,
        TrustManagement  = 0x08,
    };
    Q_DECLARE_FLAGS(UiCapabilities, UiCapability)

    enum class Availability {
        Unknown,
        Available,
        Unavailable,
    };

    enum class Error {
        None,
        Unsupported,
        InvalidInput,
        NoRecipients,
        NoSession,
        UntrustedIdentity,
        CryptoError,
        AuthenticationFailed,
        ProtocolError,
        StorageError,
        NetworkError,
        Cancelled,
    };

    struct Metadata {
        QString     sender;
        quint32     senderDeviceId = 0;
        QByteArray  senderKey;
        bool        protocolOnly = false;
        QVariantMap details;
        bool        fullContentAuthenticated = false;
        QString     ciphertextFingerprint; // Authenticated ciphertext identity, scoped to this method.
    };

    struct Context {
        QStringList recipients;
        bool        hasReplyTo = false;
        Metadata    replyTo;
        QVariantMap options;
        bool        requireFullContent = false; // No body-only fallback.
    };

    struct Result {
        bool        success = false;
        Error       error   = Error::None;
        QString     errorString;
        QDomElement stanza;
        QByteArray  data;
        Metadata    metadata;
    };

    using Completion = std::function<void(Result)>;

    class Session {
    public:
        virtual ~Session() = default;

        /** Complete on the calling thread, once, while context is alive.
         * For asynchronous work, copy the stanza or data before returning and
         * use context as the receiver for callbacks.
         */
        // Per-stanza context is independent of the long-lived peer session.
        // Do not cache it in the Session: multiple operations may overlap.
        virtual void encryptStanza(const QDomElement &stanza, const Context &operation, QObject *context,
                                   Completion completion)
            = 0;
        virtual void decryptStanza(const QDomElement &stanza, const Context &operation, QObject *context,
                                   Completion completion)
            = 0;

        virtual void encryptData(const QByteArray &data, QObject *context, Completion completion)
        {
            Q_UNUSED(data);
            Q_UNUSED(context);
            Result result;
            result.error       = Error::Unsupported;
            result.errorString = QStringLiteral("Data encryption is not supported by this session");
            completion(std::move(result));
        }

        virtual void decryptData(const QByteArray &data, QObject *context, Completion completion)
        {
            Q_UNUSED(data);
            Q_UNUSED(context);
            Result result;
            result.error       = Error::Unsupported;
            result.errorString = QStringLiteral("Data decryption is not supported by this session");
            completion(std::move(result));
        }

        /**
         * Streaming operations are sequential and bound to a DataStream session.
         * Submit the next chunk only after the previous completion succeeds; final=true
         * terminates the stream and must validate authentication during decryption.
         * Until that final success, decrypted data is unauthenticated and MUST NOT be exposed.
         */
        virtual void encryptChunk(const QByteArray &chunk, bool final, QObject *context, Completion completion)
        {
            Q_UNUSED(chunk);
            Q_UNUSED(final);
            Q_UNUSED(context);
            Result result;
            result.error       = Error::Unsupported;
            result.errorString = QStringLiteral("Stream encryption is not supported by this session");
            completion(std::move(result));
        }

        virtual void decryptChunk(const QByteArray &chunk, bool final, QObject *context, Completion completion)
        {
            Q_UNUSED(chunk);
            Q_UNUSED(final);
            Q_UNUSED(context);
            Result result;
            result.error       = Error::Unsupported;
            result.errorString = QStringLiteral("Stream decryption is not supported by this session");
            completion(std::move(result));
        }
    };

    virtual ~EncryptionMethodProvider() = default;

    virtual QString      id() const   = 0;
    virtual QString      name() const = 0;
    virtual QIcon        icon() const { return {}; }
    virtual Capabilities capabilities() const = 0;
    virtual QStringList  features() const     = 0;

    virtual UiCapabilities uiCapabilities() const { return {}; }

    /** Return whether the method can decrypt this incoming stanza. */
    virtual bool canDecrypt(int account, const QDomElement &stanza) const = 0;

    /**
     * Application-level availability for a concrete peer/resource.
     * The JID is passed as a string so the plugin API does not expose Iris.
     */
    virtual Availability availability(int account, const QString &fullJid) const
    {
        Q_UNUSED(account);
        Q_UNUSED(fullJid);
        return Availability::Available;
    }

    virtual bool fullContentAvailable(int account, const QString &fullJid) const
    {
        return capabilities().testFlag(FullContent) && availability(account, fullJid) == Availability::Available;
    }

    // Read-only identity of the complete encrypted payload; not authentication.
    // Ignore mutable outer routing attributes; return empty if unsupported or malformed.
    virtual QString stanzaFingerprint(int account, const QDomElement &stanza) const
    {
        Q_UNUSED(account);
        Q_UNUSED(stanza);
        return {};
    }

    /**
     * Create a manager-facing conversation/transfer session bound to the account
     * and sessionContext. Psi owns the returned object; destroying it cancels
     * its outstanding operations, not necessarily the protocol's private state.
     * A method may share or reuse private sessions using its own identity and
     * lifetime rules. Those sessions need not implement this interface.
     */
    virtual Session *startSession(int account, const Context &sessionContext) = 0;

    // Optional UI factories. Psi owns the returned widgets.
    // Providers sharing a key store/settings page should advertise Settings on only
    // one provider. A settings widget may expose the following optional Qt contract
    // (no change to the provider vtable):
    //   encryptionSettingsId property: stable page identity, defaults to method id.
    //   encryptionSettingsName property: optional translated page title.
    //   settingsChanged() signal: enable the host Apply action.
    //   applySettings(), restoreSettings() slots: commit/reload pending options.
    //   setSettingsAccount(int) slot: rebind account-specific data without losing
    //   pending global settings. Only called for the same registered provider.
    // Widgets without this contract retain their existing immediate-action behavior.
    virtual QWidget *createSettingsWidget(int account, QWidget *parent)
    {
        Q_UNUSED(account);
        Q_UNUSED(parent);
        return nullptr;
    }
    virtual QWidget *createKeyManagementWidget(int account, const QString &jid, QWidget *parent)
    {
        Q_UNUSED(account);
        Q_UNUSED(jid);
        Q_UNUSED(parent);
        return nullptr;
    }
    virtual QWidget *createDeviceManagementWidget(int account, const QString &jid, QWidget *parent)
    {
        Q_UNUSED(account);
        Q_UNUSED(jid);
        Q_UNUSED(parent);
        return nullptr;
    }
    virtual QWidget *createTrustManagementWidget(int account, const QString &jid, QWidget *parent)
    {
        Q_UNUSED(account);
        Q_UNUSED(jid);
        Q_UNUSED(parent);
        return nullptr;
    }

    // Only queried for providers advertising Groupchat.
    virtual GroupchatRequirements groupchatRequirements() const { return {}; }
};

Q_DECLARE_OPERATORS_FOR_FLAGS(EncryptionMethodProvider::Capabilities)
Q_DECLARE_OPERATORS_FOR_FLAGS(EncryptionMethodProvider::GroupchatRequirements)
Q_DECLARE_OPERATORS_FOR_FLAGS(EncryptionMethodProvider::UiCapabilities)

/**
 * Optional provider extensions. Separate versioned Qt interfaces preserve the
 * EncryptionMethodProvider ABI and let the host negotiate capabilities once.
 */
#define PSI_ENCRYPTION_PROVIDER_EXTENSIONS_V1 1

class EncryptionExtraActionsProvider {
public:
    virtual ~EncryptionExtraActionsProvider() = default;
    // Each entry contains id, text, enabled (default true), requiresSelected
    // (default false). The host owns the menu and validates the selection.
    virtual QVariantList encryptionExtraActions(int account, const QString &jid, bool selected) const = 0;
    // scope is a host-owned lifetime token for selected-only actions. Stop
    // interactive work when it is destroyed; deleteLater() it when finished.
    virtual void triggerEncryptionExtraAction(int account, const QString &jid, const QString &id, QObject *scope) = 0;
};

Q_DECLARE_INTERFACE(EncryptionExtraActionsProvider, "org.psi-im.EncryptionExtraActionsProvider/1.0")

class EncryptionDiscoveryProvider {
public:
    virtual ~EncryptionDiscoveryProvider() = default;
    // Managed discovery is scoped to one account registration. A private
    // protocol session may outlive the manager-facing session.
    virtual void setEncryptionDiscoveryManaged(int account, bool managed) = 0;
    // The host appends the tag to outgoing live plaintext, never to history.
    virtual QString encryptionDiscoveryTag(int account, const QString &jid, const QString &body) const = 0;
    virtual void observeEncryptionDiscovery(int account, const QString &jid, const QString &body) = 0;
    virtual void encryptionPeerUnavailable(int account, const QString &jid) = 0;
};

Q_DECLARE_INTERFACE(EncryptionDiscoveryProvider, "org.psi-im.EncryptionDiscoveryProvider/1.0")

// Optional on the provider QObject. Both decisions are synchronous and
// read-only. Psi owns the session, delivery bookkeeping and pending jobs.
#define PSI_ENCRYPTION_ROUTING_PROVIDER_V1 1

class EncryptionRoutingProvider {
public:
    virtual ~EncryptionRoutingProvider() = default;

    // A service delivers private messages via address (e.g. room/nick).
    // Identity selects the verified underlying peer for this operation's
    // recipients and trust lookup. Missing identity then fails closed.
    // The session and XML keep the original address in either case.
    enum class Peer { Address, Identity, Reject };
    virtual Peer routedMessagePeer(int /*account*/, const QString & /*address*/, const QString & /*identity*/) const
    {
        return Peer::Address;
    }

    // Opt in only when processing one live copy is sufficient for all
    // equivalent deliveries. The host uses stanzaFingerprint() and checks
    // the successful result's ciphertextFingerprint. History fingerprint
    // support by itself never opts a provider in.
    virtual bool canCoalesceLiveMessage(int /*account*/, const QDomElement & /*stanza*/) const { return false; }
};

Q_DECLARE_INTERFACE(EncryptionRoutingProvider, "org.psi-im.EncryptionRoutingProvider/1.0")

#endif // ENCRYPTIONMETHODPROVIDER_H
