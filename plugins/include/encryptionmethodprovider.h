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
     * Create a conversation/transfer session bound to sessionContext. Psi owns
     * the returned object. Destroying it must cancel its outstanding work.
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

    // Optional QObject extension (no change to this interface's ABI):
    //   Q_INVOKABLE QVariantList encryptionExtraActions(int account, const QString &jid,
    //                                                  bool selected) const;
    //   Q_INVOKABLE void triggerEncryptionExtraAction(int account, const QString &jid,
    //                                               const QString &id, QObject *scope);
    // Each QVariantMap in the list contains "id", "text", "enabled" (default true)
    // and "requiresSelected" (default false). Psi owns the menu, revalidates the
    // descriptor and current selection on activation, and never delegates method
    // selection to the provider. For selected-only actions, scope is a host-owned
    // lifetime token destroyed when selection, peer or registration changes.
    // The provider must stop interactive work when scope is destroyed and call
    // scope->deleteLater() when the operation finishes; otherwise scope is null.
    // Older providers need not implement either method.

    // Optional QObject discovery/lifecycle contract, without changing the vtable:
    //   Q_INVOKABLE void setEncryptionDiscoveryManaged(bool managed);
    //   Q_INVOKABLE QString encryptionDiscoveryTag(int account, const QString &jid, const QString &body) const;
    //   Q_INVOKABLE void observeEncryptionDiscovery(int account, const QString &jid, const QString &body);
    //   Q_INVOKABLE void encryptionPeerUnavailable(int account, const QString &jid);
    // All four methods must be present. The host enables managed mode on registration.
    // The tag is appended only to an outgoing plaintext wire body, never to history.
    // Incoming discovery observes live, direct plaintext only, not replayed or decrypted content.
    // The host routes discovery according to the selected method; providers must not change
    // that preference. Unavailable presence is independent of method selection.
    // Legacy providers/hosts may retain their own discovery path until both sides support this contract.

    // Optional QObject account identity services (no provider vtable change):
    //   Q_INVOKABLE bool setEncryptionIdentityServicesManaged(bool managed);
    //   Q_INVOKABLE bool importEncryptionPublicKey(int account, const QString &jid, const QString &body);
    //   Q_INVOKABLE QDomElement signEncryptionPresence(int account, const QString &status);
    // The registration handshake returns true only for the single provider
    // owning shared account identity services (not every wire method). In
    // managed mode the host, rather than a stanza filter, calls these hooks.
    // The import hook receives only live direct plaintext after host message
    // suppression checks. True means the key was successfully imported and
    // the user opted to consume the key message, so the host does not display it.
    // The signing hook receives the outgoing presence status text, including
    // empty text, and returns only a detached protocol signature extension
    // (or a null element). The host owns the presence and imports the extension.
    // Neither service depends on the selected per-contact encryption method.

    // Only queried for providers advertising Groupchat.
    virtual GroupchatRequirements groupchatRequirements() const { return {}; }
};

Q_DECLARE_OPERATORS_FOR_FLAGS(EncryptionMethodProvider::Capabilities)
Q_DECLARE_OPERATORS_FOR_FLAGS(EncryptionMethodProvider::GroupchatRequirements)
Q_DECLARE_OPERATORS_FOR_FLAGS(EncryptionMethodProvider::UiCapabilities)

#endif // ENCRYPTIONMETHODPROVIDER_H
