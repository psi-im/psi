/*
 * psiencryptioncontroller.h - application-level encryption registry for Psi
 * Copyright (C) 2026 Sergey Ilinykh
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

#ifndef PSIENCRYPTIONCONTROLLER_H
#define PSIENCRYPTIONCONTROLLER_H

#include "encryptionmethodprovider.h"
#include "omemodevicedecision.h"
#include "iris/xmpp_encryption.h"

#include <QHash>
#include <QIcon>
#include <QList>
#include <QMap>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>

#include <functional>
#include <memory>

class PsiPqOmemo;
class PsiAccount;
class QWidget;
class QMenu;

namespace XMPP {
class Client;
namespace Jingle {
    class Session;
}
}

#ifdef IRIS_ENABLE_OMEMO
#include "omemodiagnostics.h"
class PsiOmemoStorage;
namespace XMPP {
class OmemoEncryption;
}
#endif

class PsiEncryptionController final : public QObject {
    Q_OBJECT
public:
    enum class Availability { Unknown, Available, Unavailable };

    struct MethodInfo {
        QString                                  id;
        QString                                  name;
        QIcon                                    icon;
        XMPP::EncryptionMethod::Capabilities     capabilities;
        EncryptionMethodProvider::UiCapabilities uiCapabilities;
        bool                                     pluginProvided = false;
    };

    PsiEncryptionController(PsiAccount *account, XMPP::Client *client, const QString &profileDataPath,
                            const QString &accountId, QObject *parent = nullptr);
    ~PsiEncryptionController() override;

    XMPP::Client *client() const;

    QList<MethodInfo> methods(XMPP::EncryptionMethod::Capabilities capabilities
                              = XMPP::EncryptionMethod::XmppStanza) const;
    bool              hasMethod(const QString &methodId) const;
    QString           methodDisplayName(const QString &methodId) const;
    MethodInfo        methodInfo(const QString &methodId) const;
    XMPP::EncryptionMethod::GroupchatRequirements groupchatRequirements(const QString &methodId) const;
    void configureGroupchat(const XMPP::Jid &room, const QString &methodId, XMPP::EncryptionContext &context) const;
    bool roomBodyOnly(const XMPP::Jid &room, const QString &methodId) const;
    QString groupchatAvailabilityError(const XMPP::Jid &room, const QString &methodId, bool roomInfoKnown, bool membersOnly,
                                       bool nonAnonymous) const;
    // Returns the selected method's Extra submenu, or nullptr for plaintext.
    QMenu *populateMethodMenu(QMenu *menu, const XMPP::Jid &jid, XMPP::EncryptionMethod::Capabilities capabilities,
                            const std::function<QString(const QString &)> &unavailableReason,
                            const std::function<void(const QString &)> &select) const;
    void invalidateExtraActions(QMenu *menu) const;
    // Retry only after at least one trust decision was requested and approved.
    void requestGroupchatTrustDecision(const XMPP::Jid &room, const QString &methodId, const QList<XMPP::Jid> &members,
                                       QWidget *parent, QObject *scope, std::function<void(bool)> completion);

    // Persistent per-contact preference. An open chat copies this value when
    // it is created and then owns an independent active method/session.
    QString selectedMethod(const XMPP::Jid &jid) const;
    bool fullContentAvailable(const XMPP::Jid &peer, const QString &methodId) const;
    // True only when there is positive evidence that a body-only fallback is needed.
    bool fileExtensionFallbackNeeded(const XMPP::Jid &peer, const QString &methodId) const;
    // Explicit room selection only; never apply private-chat legacy defaults
    // or global always-enabled options to a MUC.
    QString explicitlySelectedMethod(const XMPP::Jid &jid) const;
    // Apply the selected UI method and end-to-end preference to an Iris Jingle session.
    // Iris validates supported capabilities and performs all encryption operations.
    void configureJingleSession(XMPP::Jingle::Session *session) const;
    bool jingleEndToEndRequired(const XMPP::Jid &jid) const;
    bool jingleEndToEndPreferred(const XMPP::Jid &jid) const;
    // Before an encrypted call or whiteboard with @a jid (jingleEndToEndPreferred()), asks about the contact's
    // undecided OMEMO devices like an encrypted chat message does. Returns false when nothing needs a decision;
    // otherwise @a completion runs after the answer.
    bool    requestJingleTrustDecision(const XMPP::Jid &jid, QWidget *parent, std::function<void()> completion);
    static constexpr auto FollowPeerOption = "options.encryption.follow-peer";
    bool    setSelectedMethod(const XMPP::Jid &jid, const QString &methodId);
    void    adoptIncomingMethod(const XMPP::Jid &peer, const QString &methodId,
                                XMPP::EncryptionMethod::Capabilities required);

    void accountDiscovered();
    void observeDecryption(const QString &methodId, XMPP::EncryptionJob *job);
    QString sendPolicyError(const QString &methodId, const XMPP::Jid &peer) const;
#ifdef PSI_ENABLE_PQOMEMO
    PsiPqOmemo *pqOmemo() const { return pqOmemo_.get(); }
#endif
    XMPP::Jid prepareMessageRoute(const QString &methodId, const XMPP::Jid &address,
                                  XMPP::EncryptionContext &operation) const;
    XMPP::Jid    capabilityJid(const XMPP::Jid &jid) const;
    Availability availability(const QString &methodId, const XMPP::Jid &jid) const;
    QString      checkMessageSend(const QString &methodId, const XMPP::Jid &jid) const;
    bool reviewBeforeSend(const QString &methodId, const XMPP::Jid &jid, QWidget *parent,
                          std::function<void()> resume);
    void         reportError(const XMPP::Jid &jid, const QString &message);

    bool registerPluginMethod(int accountId, EncryptionMethodProvider *provider, QObject *pluginLifetime = nullptr);
    void unregisterPluginMethod(EncryptionMethodProvider *provider);
    void pluginMethodStateChanged(EncryptionMethodProvider *provider);
    void appendPlaintextDiscovery(QDomElement &stanza) const;
    void observePlaintextDiscovery(const XMPP::Jid &peer, const QString &body);

    QWidget *createSettingsWidget(const QString &methodId, QWidget *parent = nullptr) const;
    bool rebindSettingsWidget(const QString &methodId, QWidget *widget, PsiEncryptionController *previous);
    QWidget *createKeyManagementWidget(const QString &methodId, const XMPP::Jid &jid, QWidget *parent = nullptr) const;
    QWidget *createDeviceManagementWidget(const QString &methodId, const XMPP::Jid &jid,
                                          QWidget *parent = nullptr) const;
    QWidget *createTrustManagementWidget(const QString &methodId, const XMPP::Jid &jid,
                                         QWidget *parent = nullptr) const;

    /**
     * Ask the user to resolve identities that currently block an encrypted
     * operation.  The callback receives true only when the operation can be
     * retried without another pending trust decision. Incoming metadata
     * identifies the sender device and its wire profile, when applicable.
     */
    bool requestTrustDecision(const QString &methodId, const XMPP::Jid &peer, bool includeOwnDevices,
                              QWidget *parent = nullptr, std::function<void(bool)> completion = {},
                              const XMPP::EncryptionMetadata &metadata = {});

#ifdef IRIS_ENABLE_OMEMO
    bool omemoEnabled() const { return omemoEnabled_; }
    bool omemoCleanupRunning() const { return cleanupRunning_; }
    bool setOmemoEnabled(bool enabled);
    void deleteOmemoPep();
    XMPP::OmemoEncryption *omemoEncryption() const;
    void                   setUpOmemo(const QString &deviceLabel = {}, bool forcePublication = false);
#endif

signals:
    void roomPolicyChanged(const QString &bare);
    void methodsChanged();
    void omemoCleanupFinished(bool success, const QString &details);
    void methodStateChanged(const QString &methodId);
    void peerAvailabilityChanged(const XMPP::Jid &jid);
    void selectedMethodChanged(const XMPP::Jid &jid, const QString &methodId);
#ifdef IRIS_ENABLE_OMEMO
    void omemoDiagnosticAdded(const QString &line);
#endif
    void encryptionError(const XMPP::Jid &jid, const QString &message);

private:
    bool requestDeviceDecision(const QString &methodId, const XMPP::Jid &peer, bool includeOwnDevices,
                               QWidget *parent, std::function<void(bool)> completion,
                               const XMPP::EncryptionMetadata &metadata, PsiOmemo::DeviceDecision purpose);
#ifdef IRIS_ENABLE_OMEMO
    void registerOmemo();
    void showOmemoDiagnostics(QWidget *parent) const;
    PsiOmemo::Diagnostics omemoDiagnostics_;
    QString omemoAccountId_;
    bool omemoEnabled_ = false;
    bool cleanupRunning_ = false;
    class TrustReviewDialog;
    bool enqueueTrustReview(std::function<QList<XMPP::OmemoDeviceInfo>()> collect,
                            PsiOmemo::DeviceDecision purpose, QWidget *parent,
                            std::function<void(bool)> completion);
#endif
    struct PluginRegistration;
    void peerUnavailable(const XMPP::Jid &peer);

    EncryptionMethodProvider *pluginProvider(const QString &methodId) const;
    void                      recoverDecryption(const QString &methodId, const XMPP::Jid &displayPeer,
                                                const XMPP::EncryptionMetadata &metadata);
    void                      performDecryptionRecovery(const QString &methodId, const XMPP::Jid &displayPeer,
                                                        const XMPP::EncryptionMetadata &metadata);

    PsiAccount                                             *account_ = nullptr;
    XMPP::Client                                           *client_  = nullptr;
    QHash<EncryptionMethodProvider *, PluginRegistration *> pluginMethods_;
    QHash<QString, EncryptionMethodProvider *>              pluginMethodsById_;
    QHash<QString, qint64>                                  decryptionRecoveryAttempts_;
    QSet<QString>                                           decryptionRecoveriesActive_;
    QHash<QString, qint64>                                  decryptionFailureNotices_;

#ifdef IRIS_ENABLE_OMEMO
    QPointer<TrustReviewDialog> trustReview_;
#ifdef PSI_ENABLE_PQOMEMO
    std::unique_ptr<PsiPqOmemo> pqOmemo_;
#endif
    std::unique_ptr<PsiOmemoStorage> omemoStorage_;
    XMPP::OmemoEncryption           *omemo_ = nullptr;
#endif
};

#endif // PSIENCRYPTIONCONTROLLER_H
