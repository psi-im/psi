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
#include "pluginmethodadapter.h"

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
#include "widgets/KeyTreeWidget.h"
#endif

#include <QAbstractItemView>
#include <QActionGroup>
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

QString decryptionRecoveryKey(const QString &methodId, const XMPP::EncryptionMetadata &metadata)
{
    return methodId + QLatin1Char('\n') + metadata.sender.bare() + QLatin1Char('\n')
        + QString::number(metadata.senderDeviceId) + QLatin1Char('\n')
        + metadata.details.value(QStringLiteral("omemoProtocol")).toString();
}

#ifdef IRIS_ENABLE_OMEMO
using PsiOmemo::needsManualTrustDecision;

using PsiOmemo::formatFingerprint;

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

#ifdef IRIS_ENABLE_OMEMO
// One modeless review per account, shared by incoming and outgoing operations.
// A row represents the exact identity, not merely a numeric device id.
class PsiEncryptionController::TrustReviewDialog final : public QDialog {
public:
    using Device = XMPP::OmemoDeviceInfo;
    using Purpose = PsiOmemo::DeviceDecision;
    using Collector = std::function<QList<Device>()>;
    struct Request {
        Collector collect;
        Purpose purpose;
        std::function<void(bool)> completion;
    };
    struct Row {
        Device device;
        bool repair = false;
        QTreeWidgetItem *item = nullptr;
    };
    enum class Action { None, Approve, Distrust };

    explicit TrustReviewDialog(PsiEncryptionController *controller)
        : controller_(controller)
    {
        setWindowTitle(tr("Review OMEMO devices — %1").arg(controller_->client()->jid().bare()));
        setModal(false);
        auto *layout = new QVBoxLayout(this);
        auto *intro = new QLabel(tr("Review new identity keys and session repair requests. "
                                   "Newly discovered devices are added to this list while it is open."), this);
        intro->setWordWrap(true);
        layout->addWidget(intro);
        tree_ = new KeyTreeWidget(this);
        tree_->setColumnCount(5);
        tree_->setHeaderLabels({ tr("Device"), tr("Address"), tr("Profile"), tr("Fingerprint"), tr("Action") });
        tree_->setRootIsDecorated(false);
        tree_->setSelectionMode(QAbstractItemView::NoSelection);
        layout->addWidget(tree_);
        auto *hint = new QLabel(tr("Trust / approve selected verifies the checked identities and authorizes "
                                  "session repair only for rows marked for repair. Repair cannot recover "
                                  "the missed message. Not now leaves unresolved identities unchanged."), this);
        hint->setWordWrap(true);
        layout->addWidget(hint);
        auto *buttons = new QDialogButtonBox(this);
        approve_ = buttons->addButton(tr("Trust / approve selected"), QDialogButtonBox::AcceptRole);
        distrust_ = buttons->addButton(tr("Distrust selected"), QDialogButtonBox::DestructiveRole);
        auto *later = buttons->addButton(tr("Not now"), QDialogButtonBox::RejectRole);
        connect(approve_, &QPushButton::clicked, this, [this] { action_ = Action::Approve; accept(); });
        connect(distrust_, &QPushButton::clicked, this, [this] { action_ = Action::Distrust; accept(); });
        connect(later, &QPushButton::clicked, this, &QDialog::reject);
        layout->addWidget(buttons);
        resize(900, 360);
        auto *omemo = controller_->omemoEncryption();
        connect(omemo, &XMPP::OmemoEncryption::deviceChanged, this, [this] { refresh(); });
        connect(omemo, &XMPP::OmemoEncryption::deviceRemoved, this, [this] { refresh(); });
        connect(omemo, &XMPP::OmemoEncryption::trustChanged, this, [this] { refresh(); });
    }

    void add(Request request)
    {
        requests_.append(std::move(request));
        refresh();
    }

    void refresh()
    {
        if (resolving_)
            return;
        QList<Row> desired;
        for (const auto &request : std::as_const(requests_)) {
            for (const auto &device : request.collect()) {
                auto found = std::find_if(desired.begin(), desired.end(), [&device](const Row &row) {
                    return sameIdentity(row.device, device);
                });
                const bool repair = request.purpose == Purpose::RepairSession;
                if (found == desired.end())
                    desired.append(Row { device, repair, nullptr });
                else {
                    found->repair |= repair;
                    found->device.protocols |= device.protocols;
                    if (found->device.label.isEmpty())
                        found->device.label = device.label;
                }
            }
        }

        // Never rebuild the tree: keep existing row objects, their check
        // states, and the scroll position while more bundles arrive.
        for (int i = rows_.size() - 1; i >= 0; --i) {
            if (std::none_of(desired.cbegin(), desired.cend(), [this, i](const Row &row) {
                    return sameIdentity(rows_.at(i).device, row.device);
                })) {
                delete rows_.at(i).item;
                rows_.removeAt(i);
            }
        }
        for (auto &row : desired) {
            auto existing = std::find_if(rows_.begin(), rows_.end(), [&row](const Row &old) {
                return sameIdentity(old.device, row.device);
            });
            if (existing == rows_.end()) {
                row.item = new QTreeWidgetItem(tree_);
                row.item->setFlags(row.item->flags() | Qt::ItemIsUserCheckable);
                row.item->setCheckState(0, Qt::Checked);
                rows_.append(row);
                updateRow(rows_.last());
            } else {
                row.item = existing->item;
                // A newly requested repair is a distinct operation; do not
                // inherit a checked box from a prior verification-only row.
                if (row.repair && !existing->repair)
                    row.item->setCheckState(0, Qt::Unchecked);
                *existing = row;
                updateRow(*existing);
            }
        }
        tree_->fitInitialColumns();
        approve_->setEnabled(!rows_.isEmpty());
        distrust_->setEnabled(!rows_.isEmpty());
    }

    void resolve()
    {
        resolving_ = true;
        auto *omemo = controller_->omemoEncryption();
        const auto requests = std::exchange(requests_, {});
        QList<Row> selected;
        for (const auto &row : std::as_const(rows_)) {
            if (row.item->checkState(0) == Qt::Checked)
                selected.append(row);
        }
        // Capture the repair targets before trust changes alter the candidate
        // sets. Every completion is evaluated against its own request.
        QList<QList<Device>> repairTargets;
        for (const auto &request : requests)
            repairTargets.append(request.purpose == Purpose::RepairSession ? request.collect() : QList<Device>());
        if (action_ != Action::None) {
            for (const auto &row : selected) {
                const auto &device = row.device;
                const auto current = omemo->devices(device.owner);
                const bool stillActive = std::any_of(current.cbegin(), current.cend(), [&device](const Device &candidate) {
                    return candidate.active && sameIdentity(candidate, device);
                });
                if (!stillActive)
                    continue;
                if (action_ == Action::Approve && !needsManualTrustDecision(omemo->trustLevel(device.owner, device.identityKey)))
                    continue;
                const auto level = action_ == Action::Approve ? XMPP::EncryptionTrustLevel::ManuallyTrusted
                                                              : XMPP::EncryptionTrustLevel::Distrusted;
                if (!omemo->setTrustLevel(device.owner, device.identityKey, level))
                    controller_->reportError(device.owner, tr("Could not save the OMEMO trust decision."));
            }
        }

        // Compute the outcomes before invoking callbacks: those can start new
        // encryption operations and open a subsequent review.
        QList<bool> outcomes;
        for (int i = 0; i < requests.size(); ++i) {
            const auto &request = requests.at(i);
            bool retry = action_ != Action::None && request.collect().isEmpty();
            if (request.purpose == Purpose::RepairSession) {
                const auto accepted = omemo->acceptedSessionBuildingTrustLevels();
                const auto &targets = repairTargets.at(i);
                retry = action_ == Action::Approve && !targets.isEmpty()
                    && std::all_of(targets.cbegin(), targets.cend(), [&](const Device &device) {
                        return accepted.testFlag(omemo->trustLevel(device.owner, device.identityKey))
                            && std::any_of(selected.cbegin(), selected.cend(), [&device](const Row &row) {
                                return row.repair && sameIdentity(row.device, device);
                            });
                    });
            }
            outcomes.append(retry);
        }
        const QPointer<PsiEncryptionController> guard(controller_);
        for (int i = 0; i < requests.size() && guard; ++i)
            if (requests.at(i).completion)
                requests.at(i).completion(outcomes.at(i));
    }

private:
    static bool sameIdentity(const Device &a, const Device &b)
    {
        return a.owner.bare() == b.owner.bare() && a.id == b.id && a.identityKey == b.identityKey;
    }

    void updateRow(const Row &row)
    {
        const auto &device = row.device;
        row.item->setText(0, device.label.isEmpty() ? tr("Unnamed device (%1)").arg(device.id)
                                                    : tr("%1 (%2)").arg(device.label).arg(device.id));
        const auto address = device.owner.bare();
        row.item->setText(1, address == controller_->client()->jid().bare()
                               ? tr("Your account (%1)").arg(address) : address);
        row.item->setText(2, omemoProtocolText(device.protocols));
        row.item->setText(3, formatFingerprint(device.identityKey));
        row.item->setToolTip(3, PsiOmemo::legacyFingerprintTooltip(controller_->omemoEncryption(), device.identityKey));
        row.item->setText(4, row.repair ? (needsManualTrustDecision(device.trust) ? tr("Trust and repair")
                                                                               : tr("Repair session"))
                                        : tr("Verify identity"));
        row.item->setToolTip(0, device.label.isEmpty() ? tr("This device did not publish a verifiable name.")
            : tr("The device name was verified against this OMEMO identity key."));
    }

    PsiEncryptionController *controller_;
    KeyTreeWidget *tree_ = nullptr;
    QPushButton *approve_ = nullptr;
    QPushButton *distrust_ = nullptr;
    QList<Request> requests_;
    QList<Row> rows_;
    Action action_ = Action::None;
    bool resolving_ = false;
};
#endif


using PsiPluginEncryption::PluginMethodAdapter;

struct PsiEncryptionController::PluginRegistration {
    int                       accountId = -1;
    EncryptionMethodProvider *provider  = nullptr;
    PluginMethodAdapter      *adapter   = nullptr;
    QMetaObject::Connection   lifetimeConnection;
    QList<QPointer<QWidget>>  settingsWidgets;
    QList<QPointer<QObject>>  extraScopes;
    bool                     managedDiscovery = false;
    bool                     managedIdentityServices = false;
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
    // Unlike roster resource signals, this also covers non-roster endpoints
    // and MUC occupants, before the contact's sessions are closed.
    connect(client_, &XMPP::Client::presenceReceived, this,
            [this](const XMPP::Jid &jid, const XMPP::Status &status) {
                if (!status.hasError() && !status.isAvailable())
                    peerUnavailable(jid);
            });
    connect(client_, &XMPP::Client::resourceAvailable, this,
            [this](const XMPP::Jid &jid, const XMPP::Resource &) { emit peerAvailabilityChanged(jid); });
    connect(client_, &XMPP::Client::resourceUnavailable, this,
            [this](const XMPP::Jid &jid, const XMPP::Resource &) { emit peerAvailabilityChanged(jid); });
    connect(client_, &XMPP::Client::stanzaDecryptionFailed, this,
            [this](const QString &methodId, const XMPP::Jid &peer, XMPP::EncryptionJob::Error errorCode,
                   const QString &error, const XMPP::EncryptionMetadata &metadata) {
                using Error = XMPP::EncryptionJob::Error;
                if (errorCode == Error::DuplicateMessage || errorCode == Error::Cancelled)
                    return;
                qWarning().noquote() << QStringLiteral("%1 stanza decryption failed: %2").arg(methodId, error);
                if (metadata.details.value(QStringLiteral("archiveReplay")).toBool())
                    return; // Archived failures have their own timeline entry.
                const bool repairSuggested = errorCode == Error::SessionRecoverySuggested;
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
                                         repairSuggested ? tr("Could not decrypt a message: the encryption session with this "
                                                     "device may need repair (%1)")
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
                if ((errorCode == Error::NoSession || repairSuggested || mucUntrusted)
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
        connect(omemo_, &XMPP::OmemoEncryption::profileStateChanged, this,
                [this](XMPP::OmemoProtocol) { emit methodStateChanged(XMPP::OmemoEncryption::methodId()); });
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
    if (trustReview_) {
        disconnect(trustReview_, nullptr, this, nullptr);
        delete trustReview_.data();
    }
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
        && !client_->encryptionManager()->method(QString::fromLatin1(OpenPgpMethodId))
        && account_->hasPgp() && PsiOptions::instance()->getOption("plugins.auto-load.openpgp", false).toBool()) {
        // Compatibility with the previously released OpenPGP plugin only.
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
    if (client_->encryptionManager()->method(methodId))
        return true;
    if (methodId == QLatin1String(OpenPgpMethodId))
        return account_->hasPgp() && PsiOptions::instance()->getOption("plugins.auto-load.openpgp", false).toBool();
    return false;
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
#ifdef IRIS_ENABLE_OMEMO
    if (method == omemo_) {
        const auto state = omemo_->profileState(XMPP::OmemoProtocol::Omemo2);
        if (state == XMPP::OmemoEncryption::ProfileState::ServerUnsupported)
            return tr("This account's server cannot publish OMEMO 2 keys for groupchat");
        if (state != XMPP::OmemoEncryption::ProfileState::Ready)
            return tr("The OMEMO 2 profile is not ready for groupchat");
    }
#endif
    return {};
}

QMenu *PsiEncryptionController::populateMethodMenu(
    QMenu *menu, const XMPP::Jid &jid, XMPP::EncryptionMethod::Capabilities capabilities,
    const std::function<QString(const QString &)> &unavailableReason,
    const std::function<void(const QString &)> &select) const
{
    const bool groupchat = capabilities.testFlag(XMPP::EncryptionMethod::Groupchat);
    const auto current   = groupchat ? explicitlySelectedMethod(jid) : selectedMethod(jid);

    auto *plain = menu->addAction(tr("No encryption"));
    // Rebuilding the menu deletes the action and its group together.
    auto *choices = new QActionGroup(plain);
    choices->addAction(plain);
    plain->setCheckable(true);
    plain->setChecked(current.isEmpty());

    bool found = current.isEmpty();
    for (const auto &info : methods(capabilities)) {
        auto *action = menu->addAction(info.icon, info.name);
        choices->addAction(action);
        action->setCheckable(true);
        action->setData(info.id);
        action->setChecked(current == info.id);
        found = found || current == info.id;
        const auto reason = unavailableReason(info.id);
        action->setEnabled(reason.isEmpty());
        action->setToolTip(reason);
    }
    if (!found) {
        const auto info = methodInfo(current);
        auto *action = menu->addAction(tr("%1 (unavailable)").arg(info.name.isEmpty() ? current : info.name));
        choices->addAction(action);
        action->setData(current);
        action->setCheckable(true);
        action->setChecked(true);
        action->setEnabled(false);
    }
    connect(choices, &QActionGroup::triggered, menu, [select](QAction *action) { select(action->data().toString()); });
    connect(this, &PsiEncryptionController::selectedMethodChanged, choices,
            [choices, bare = jid.bare()](const XMPP::Jid &changed, const QString &methodId) {
                if (changed.bare() != bare)
                    return;
                for (auto *action : choices->actions()) {
                    if (action->data().toString() == methodId) {
                        action->setChecked(true);
                        return;
                    }
                }
            });
    menu->addSeparator();
    auto *extra = menu->addMenu(tr("Extra"));
    extra->setObjectName(QStringLiteral("encryptionExtraMenu"));
    const auto peer = groupchat ? jid : capabilityJid(jid);
    const auto selected = [this, jid, groupchat](const QString &id) {
        return (groupchat ? explicitlySelectedMethod(jid) : selectedMethod(jid)) == id;
    };
    for (const auto &info : methods(capabilities)) {
        auto *provider = pluginProvider(info.id);
        auto *object = dynamic_cast<QObject *>(provider);
        if (!object || object->metaObject()->indexOfMethod("encryptionExtraActions(int,QString,bool)") < 0
            || object->metaObject()->indexOfMethod("triggerEncryptionExtraAction(int,QString,QString,QObject*)") < 0)
            continue;

        const int accountId = pluginMethods_.value(provider)->accountId;
        const auto methodId = info.id;
        const QPointer<QObject> guard(object);
        const auto descriptors = [this, guard, accountId, jid, peer, groupchat, selected, methodId] {
            QVariantList result;
            if (guard && dynamic_cast<QObject *>(pluginProvider(methodId)) == guard.data()
                && (groupchat || capabilityJid(jid) == peer)) {
                QMetaObject::invokeMethod(guard.data(), "encryptionExtraActions", Qt::DirectConnection,
                                          Q_RETURN_ARG(QVariantList, result), Q_ARG(int, accountId),
                                          Q_ARG(QString, peer.full()), Q_ARG(bool, selected(methodId)));
            }
            return result;
        };
        const auto entries = descriptors();
        if (entries.isEmpty())
            continue;
        auto *methodMenu = extra->addMenu(info.name);
        methodMenu->setObjectName(QStringLiteral("encryptionExtra-") + methodId);
        const auto enabled = [selected, methodId](const QVariantMap &value) {
            return value.value(QStringLiteral("enabled"), true).toBool()
                && (!value.value(QStringLiteral("requiresSelected")).toBool() || selected(methodId));
        };
        const auto currentEntry = [descriptors](const QString &id) {
            for (const auto &entry : descriptors()) {
                const auto value = entry.toMap();
                if (value.value(QStringLiteral("id")).toString() == id)
                    return value;
            }
            return QVariantMap {};
        };
        for (const auto &entry : entries) {
            const auto item = entry.toMap();
            const auto actionId = item.value(QStringLiteral("id")).toString();
            const auto text = item.value(QStringLiteral("text")).toString();
            if (actionId.isEmpty() || text.isEmpty())
                continue;
            auto *action = methodMenu->addAction(text);
            action->setData(actionId);
            action->setEnabled(enabled(item));
            const auto refresh = [action, currentEntry, enabled, actionId] {
                const auto value = currentEntry(actionId);
                action->setEnabled(!value.isEmpty() && enabled(value));
            };
            connect(this, &PsiEncryptionController::selectedMethodChanged, action, refresh);
            connect(this, &PsiEncryptionController::methodStateChanged, action, refresh);
            connect(this, &PsiEncryptionController::peerAvailabilityChanged, action, refresh);
            connect(this, &PsiEncryptionController::methodsChanged, action, refresh);
            connect(action, &QAction::triggered, this,
                    [this, guard, currentEntry, enabled, jid, peer, groupchat, accountId, actionId,
                     methodId, menu] {
                const auto value = currentEntry(actionId);
                if (value.isEmpty() || !enabled(value) || !guard)
                    return;
                QObject *scope = nullptr;
                if (value.value(QStringLiteral("requiresSelected")).toBool()) {
                    scope = new QObject(menu->parentWidget());
                    auto &scopes = pluginMethods_.value(pluginProvider(methodId))->extraScopes;
                    scopes.erase(std::remove_if(scopes.begin(), scopes.end(),
                                                [](const auto &p) { return p.isNull(); }), scopes.end());
                    scopes.append(scope);
                    connect(this, &PsiEncryptionController::selectedMethodChanged, scope,
                            [scope, jid, methodId](const XMPP::Jid &changed, const QString &id) {
                                if (changed.bare() == jid.bare() && id != methodId)
                                    delete scope;
                            });
                    connect(this, &PsiEncryptionController::peerAvailabilityChanged, scope,
                            [this, scope, jid, peer, groupchat](const XMPP::Jid &) {
                                if (!groupchat && capabilityJid(jid) != peer)
                                    delete scope;
                            });
                }
                if (!QMetaObject::invokeMethod(guard.data(), "triggerEncryptionExtraAction", Qt::DirectConnection,
                                               Q_ARG(int, accountId), Q_ARG(QString, peer.full()),
                                               Q_ARG(QString, actionId), Q_ARG(QObject *, scope)))
                    delete scope;
            });
        }
    }
    return extra;
}

void PsiEncryptionController::invalidateExtraActions(QMenu *menu) const
{
    // A chat's resource can change explicitly, independently of the roster.
    menu->close();
    delete menu->findChild<QMenu *>(QStringLiteral("encryptionExtraMenu"), Qt::FindDirectChildrenOnly);
    for (auto *registration : pluginMethods_) {
        const auto scopes = registration->extraScopes;
        for (const auto &scope : scopes)
            if (scope && scope->parent() == menu->parentWidget())
                delete scope.data();
    }
}

void PsiEncryptionController::requestGroupchatTrustDecision(const QString &methodId, const QList<XMPP::Jid> &members,
                                                            QWidget *parent, QObject *scope,
                                                            std::function<void(bool)> completion)
{
#ifdef IRIS_ENABLE_OMEMO
    if (omemo_ && methodId == XMPP::OmemoEncryption::methodId() && scope) {
        const QPointer<QObject> guard(scope);
        const auto collect = [this, members, guard]() {
            QList<XMPP::OmemoDeviceInfo> candidates;
            if (!guard)
                return candidates;
            for (const auto &member : members)
                candidates.append(omemo_->devices(member));
            return PsiOmemo::devicesForDecision(candidates, 0, XMPP::OmemoProtocol::Omemo2,
                                                PsiOmemo::DeviceDecision::VerifyIdentity,
                                                client_->jid(), omemo_->ownDeviceId());
        };
        if (enqueueTrustReview(collect, PsiOmemo::DeviceDecision::VerifyIdentity, parent,
                               [guard, completion](bool approved) {
                                   if (guard && completion)
                                       completion(approved);
                               }))
            return;
    }
#else
    Q_UNUSED(methodId)
    Q_UNUSED(members)
    Q_UNUSED(parent)
    Q_UNUSED(scope)
#endif
    if (completion)
        completion(false);
}

#ifdef IRIS_ENABLE_OMEMO
bool PsiEncryptionController::enqueueTrustReview(std::function<QList<XMPP::OmemoDeviceInfo>()> collect,
                                                 PsiOmemo::DeviceDecision purpose, QWidget *parent,
                                                 std::function<void(bool)> completion)
{
    if (collect().isEmpty())
        return false;
    if (!trustReview_) {
        auto *dialog = new TrustReviewDialog(this);
        trustReview_ = dialog;
        connect(dialog, &QDialog::finished, this, [this, dialog] {
            trustReview_.clear();
            dialog->resolve();
            dialog->deleteLater();
        });
        if (parent)
            dialog->move(parent->window()->geometry().center() - dialog->rect().center());
        dialog->add({ std::move(collect), purpose, std::move(completion) });
        dialog->show();
        dialog->raise();
        dialog->activateWindow();
    } else {
        trustReview_->add({ std::move(collect), purpose, std::move(completion) });
    }
    return true;
}
#endif

QString PsiEncryptionController::explicitlySelectedMethod(const XMPP::Jid &jid) const
{
    // Empty means either no explicit preference or explicitly unencrypted.
    // Both must keep a MUC on the original plaintext path.
    return selectedMethods_.value(jid.bare());
}

bool PsiEncryptionController::fullContentAvailable(const XMPP::Jid &peer, const QString &methodId) const
{
    const auto *method = client_->encryptionManager()->method(methodId);
    return method && method->fullContentAvailable(peer);
}

bool PsiEncryptionController::fileExtensionFallbackNeeded(const XMPP::Jid &peer, const QString &methodId) const
{
    const auto *method = client_->encryptionManager()->method(methodId);
    if (!method)
        return false;
    if (!method->capabilities().testFlag(XMPP::EncryptionMethod::FullContent))
        return true;
#ifdef IRIS_ENABLE_OMEMO
    if (method == omemoEncryption()) {
        const auto *omemo = omemoEncryption();
        const auto preferred = omemo->preferredProtocolFor(capabilityJid(peer));
        if (preferred)
            return *preferred == XMPP::OmemoProtocol::Legacy;
        // An offline contact can still have a known active device profile.
        bool legacy = false;
        for (const auto &device : omemo->devices(peer)) {
            if (!device.active)
                continue;
            if (device.protocol == XMPP::OmemoProtocol::Omemo2)
                return false;
            legacy |= device.protocol == XMPP::OmemoProtocol::Legacy;
        }
        return legacy;
    }
#endif
    return false;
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

void PsiEncryptionController::adoptIncomingMethod(const XMPP::Jid &peer, const QString &methodId,
                                                  XMPP::EncryptionMethod::Capabilities required)
{
    // Only authenticated live messages can reach this path. A plaintext
    // direct chat may resume encryption even if plaintext was selected before.
    // Preserve explicit room preferences and an already selected direct method.
    using Method = XMPP::EncryptionMethod;
    if (required.testFlag(Method::Groupchat) ? selectedMethods_.contains(peer.bare())
                                            : !selectedMethod(peer).isEmpty())
        return;
    auto *method = client_->encryptionManager()->method(methodId);
    if (method && (method->capabilities() & required) == required)
        setSelectedMethod(peer, methodId);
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

    // The previous OpenPGP plugin is supported until the dependency pin
    // moves to a provider-enabled release. Registered methods use Iris.
    if (methodId == QLatin1String(OpenPgpMethodId) && !client_->encryptionManager()->method(methodId))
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

QString PsiEncryptionController::checkMessageSend(const QString &methodId, const XMPP::Jid &jid) const
{
    if (!hasMethod(methodId))
        return tr("The selected encryption method is unavailable.");
    // Compatibility for the previous plugin; registered OpenPGP goes through
    // the same availability checks as every other native method.
    if (methodId == QLatin1String(OpenPgpMethodId) && !client_->encryptionManager()->method(methodId))
        return {};
    return client_->encryptionManager()->checkMessageSend(methodId, capabilityJid(jid));
}

void PsiEncryptionController::reportError(const XMPP::Jid &jid, const QString &message)
{
    qWarning().noquote() << "Encryption error: account=" << client_->jid().bare() << "peer=" << jid.full()
                         << message;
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
        if (!job->success()) {
            decryptionRecoveriesActive_.remove(recoveryKey);
            emit encryptionError(displayPeer, tr("Could not prepare session recovery: %1").arg(job->errorString()));
            job->deleteLater();
            return;
        }

        const auto prepared = job->metadata();
        job->deleteLater();
        const bool requested = requestTrustDecision(
            methodId, prepared.sender, false, nullptr,
            [this, methodId, displayPeer, prepared, recoveryKey](bool approved) {
                decryptionRecoveriesActive_.remove(recoveryKey);
                if (approved)
                    performDecryptionRecovery(methodId, displayPeer, prepared);
            },
            prepared.senderDeviceId, prepared.details.value(QStringLiteral("omemoProtocol")).toString(),
            PsiOmemo::DeviceDecision::RepairSession);
        if (!requested) {
            decryptionRecoveriesActive_.remove(recoveryKey);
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
    if (client_->encryptionManager()->method(provider->id()))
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

    if (auto *object = dynamic_cast<QObject *>(provider)) {
        const auto *meta = object->metaObject();
        if (meta->indexOfMethod("setEncryptionDiscoveryManaged(bool)") >= 0
            && meta->indexOfMethod("encryptionDiscoveryTag(int,QString,QString)") >= 0
            && meta->indexOfMethod("observeEncryptionDiscovery(int,QString,QString)") >= 0
            && meta->indexOfMethod("encryptionPeerUnavailable(int,QString)") >= 0) {
            registration->managedDiscovery = QMetaObject::invokeMethod(
                object, "setEncryptionDiscoveryManaged", Qt::DirectConnection, Q_ARG(bool, true));
            if (registration->managedDiscovery)
                qInfo().noquote() << "Encryption discovery managed:" << provider->id();
        }

        if (meta->indexOfMethod("setEncryptionIdentityServicesManaged(bool)") >= 0
            && meta->indexOfMethod("importEncryptionPublicKey(int,QString,QString)") >= 0
            && meta->indexOfMethod("signEncryptionPresence(int,QString)") >= 0) {
            bool managed = false;
            registration->managedIdentityServices = QMetaObject::invokeMethod(
                object, "setEncryptionIdentityServicesManaged", Qt::DirectConnection,
                Q_RETURN_ARG(bool, managed), Q_ARG(bool, true)) && managed;
            if (registration->managedIdentityServices)
                qInfo().noquote() << "Encryption identity services managed:" << provider->id();
        }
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

    for (const auto &scope : std::as_const(registration->extraScopes))
        delete scope.data();
    for (const auto &widget : std::as_const(registration->settingsWidgets))
        delete widget.data();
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
    auto *adapter = it.value()->adapter;
    const auto id = adapter->id();
    adapter->updateFeatures();
    emit methodStateChanged(id);
}

void PsiEncryptionController::appendPlaintextDiscovery(QDomElement &stanza) const
{
    if (pluginMethods_.isEmpty() || stanza.tagName() != QLatin1String("message"))
        return;
    const auto type = stanza.attribute(QStringLiteral("type"), QStringLiteral("normal"));
    if (type != QLatin1String("chat") && type != QLatin1String("normal"))
        return;
    const XMPP::Jid peer(stanza.attribute(QStringLiteral("to")));
    if (!peer.isValid() || !selectedMethod(peer).isEmpty())
        return;

    // This is the wire DOM, not a Message copy (Iris Message is explicitly
    // shared). Never append discovery to another method's encrypted envelope.
    if (!stanza.elementsByTagNameNS(QStringLiteral("urn:xmpp:eme:0"), QStringLiteral("encryption")).isEmpty()
        || client_->encryptionManager()->methodForStanza(stanza))
        return;
    QDomElement body;
    for (auto child = stanza.firstChildElement(); !child.isNull(); child = child.nextSiblingElement()) {
        const auto ns = child.namespaceURI();
        if (child.tagName() == QLatin1String("encrypted")
            || (child.tagName() == QLatin1String("x") && ns == QLatin1String("jabber:x:encrypted")))
            return;
        if (body.isNull() && child.tagName() == QLatin1String("body")
            && (ns.isEmpty() || ns == QLatin1String("jabber:client")))
            body = child;
    }
    if (body.isNull() || !body.firstChildElement().isNull() || body.text().isEmpty())
        return;

    const auto ids = pluginMethodsById_.keys();
    for (const auto &id : ids) {
        auto *provider = pluginProvider(id);
        auto *registration = pluginMethods_.value(provider);
        if (!registration || !registration->managedDiscovery)
            continue;
        auto *object = dynamic_cast<QObject *>(provider);
        QString tag;
        if (object && QMetaObject::invokeMethod(object, "encryptionDiscoveryTag", Qt::DirectConnection,
                                                Q_RETURN_ARG(QString, tag), Q_ARG(int, registration->accountId),
                                                Q_ARG(QString, peer.full()), Q_ARG(QString, body.text()))
            && !tag.isEmpty())
            body.appendChild(stanza.ownerDocument().createTextNode(tag));
    }
}

void PsiEncryptionController::observePlaintextDiscovery(const XMPP::Jid &peer, const QString &body)
{
    if (!peer.isValid() || body.isEmpty())
        return;

    const auto ids = pluginMethodsById_.keys();
    for (const auto &id : ids) {
        // A different selected method must not be disturbed by discovery.
        const auto selected = selectedMethod(peer);
        if (!selected.isEmpty() && selected != id)
            continue;
        auto *provider = pluginProvider(id);
        auto *registration = pluginMethods_.value(provider);
        if (!registration || !registration->managedDiscovery)
            continue;
        if (auto *object = dynamic_cast<QObject *>(provider))
            QMetaObject::invokeMethod(object, "observeEncryptionDiscovery", Qt::DirectConnection,
                                      Q_ARG(int, registration->accountId), Q_ARG(QString, peer.full()),
                                      Q_ARG(QString, body));
    }
}

bool PsiEncryptionController::consumePublicKeyMessage(const XMPP::Jid &peer, const QString &body)
{
    if (!peer.isValid() || body.isEmpty())
        return false;

    const QPointer<PsiEncryptionController> guard(this);
    const auto ids = pluginMethodsById_.keys();
    for (const auto &id : ids) {
        auto *provider = pluginProvider(id);
        auto *registration = pluginMethods_.value(provider);
        if (!registration || !registration->managedIdentityServices)
            continue;
        auto *object = dynamic_cast<QObject *>(provider);
        bool consumed = false;
        if (object)
            QMetaObject::invokeMethod(object, "importEncryptionPublicKey", Qt::DirectConnection,
                                      Q_RETURN_ARG(bool, consumed), Q_ARG(int, registration->accountId),
                                      Q_ARG(QString, peer.full()), Q_ARG(QString, body));
        if (!guard)
            return true;
        if (consumed) {
            qInfo().noquote() << "Encryption public key message consumed:" << id;
            return true;
        }
    }
    return false;
}

void PsiEncryptionController::appendPresenceSignatures(QDomElement &presence)
{
    if (pluginMethods_.isEmpty() || presence.tagName() != QLatin1String("presence"))
        return;
    const auto type = presence.attribute(QStringLiteral("type"), QStringLiteral("available"));
    // A status signature describes available/unavailable presence, not a
    // subscription transaction or a presence error.
    if (type != QLatin1String("available") && type != QLatin1String("unavailable"))
        return;
    QString status;
    for (auto child = presence.firstChildElement(); !child.isNull(); child = child.nextSiblingElement()) {
        if (child.tagName() == QLatin1String("status")
            && (child.namespaceURI().isEmpty() || child.namespaceURI() == QLatin1String("jabber:client"))) {
            status = child.text();
            break;
        }
    }

    const QPointer<PsiEncryptionController> guard(this);
    const auto ids = pluginMethodsById_.keys();
    for (const auto &id : ids) {
        auto *provider = pluginProvider(id);
        auto *registration = pluginMethods_.value(provider);
        if (!registration || !registration->managedIdentityServices)
            continue;
        auto *object = dynamic_cast<QObject *>(provider);
        QDomElement signature;
        if (object)
            QMetaObject::invokeMethod(object, "signEncryptionPresence", Qt::DirectConnection,
                                      Q_RETURN_ARG(QDomElement, signature), Q_ARG(int, registration->accountId),
                                      Q_ARG(QString, status));
        if (!guard)
            return;
        if (signature.isNull() || signature.namespaceURI().isEmpty())
            continue;
        // Never produce two instances of a signature extension. Keep any
        // existing signature (e.g. supplied by the account or an older plugin).
        bool present = false;
        for (auto child = presence.firstChildElement(); !child.isNull(); child = child.nextSiblingElement()) {
            if (child.namespaceURI() == signature.namespaceURI() && child.localName() == signature.localName()) {
                present = true;
                break;
            }
        }
        if (!present)
            presence.appendChild(presence.ownerDocument().importNode(signature, true));
    }
}

void PsiEncryptionController::peerUnavailable(const XMPP::Jid &peer)
{
    if (!peer.isValid())
        return;

    const auto ids = pluginMethodsById_.keys();
    for (const auto &id : ids) {
        auto *provider = pluginProvider(id);
        auto *registration = pluginMethods_.value(provider);
        if (!registration || !registration->managedDiscovery)
            continue;
        if (auto *object = dynamic_cast<QObject *>(provider))
            QMetaObject::invokeMethod(object, "encryptionPeerUnavailable", Qt::DirectConnection,
                                      Q_ARG(int, registration->accountId), Q_ARG(QString, peer.full()));
    }
}

QWidget *PsiEncryptionController::createSettingsWidget(const QString &methodId, QWidget *parent) const
{
    auto *provider = pluginProvider(methodId);
    if (!provider)
        return nullptr;
    auto *registration = pluginMethods_.value(provider);
    auto *widget = provider->createSettingsWidget(registration->accountId, parent);
    auto &widgets = registration->settingsWidgets;
    widgets.erase(std::remove_if(widgets.begin(), widgets.end(),
                                 [](const auto &item) { return item.isNull(); }), widgets.end());
    if (widget)
        widgets.append(widget);
    return widget;
}

bool PsiEncryptionController::rebindSettingsWidget(const QString &methodId, QWidget *widget,
                                                    PsiEncryptionController *previous)
{
    if (!widget || !previous)
        return false;
    auto *provider = pluginProvider(methodId);
    if (!provider || previous->pluginProvider(methodId) != provider)
        return false;
    auto *oldRegistration = previous->pluginMethods_.value(provider);
    auto *registration = pluginMethods_.value(provider);
    if (!oldRegistration || !registration
        || !oldRegistration->settingsWidgets.contains(QPointer<QWidget>(widget))
        || widget->metaObject()->indexOfSlot("setSettingsAccount(int)") < 0)
        return false;
    if (previous == this)
        return true;

    // Transfer the lifetime registration before rebinding. The old account
    // may be removed while the page belongs to the newly selected account.
    oldRegistration->settingsWidgets.removeAll(QPointer<QWidget>(widget));
    registration->settingsWidgets.append(QPointer<QWidget>(widget));
    return QMetaObject::invokeMethod(widget, "setSettingsAccount", Qt::DirectConnection,
                                     Q_ARG(int, registration->accountId));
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
    const bool isRecovery = purpose == PsiOmemo::DeviceDecision::RepairSession;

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

    return enqueueTrustReview(collectDevices, purpose, parent, std::move(completion));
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
        if (job->success() || job->error() == XMPP::EncryptionJob::Error::Cancelled)
            return;
        const auto successful = job->metadata().details.value(QStringLiteral("successfulProfiles")).toStringList();
        qWarning().noquote() << "OMEMO publication for" << client_->jid().bare() << job->errorString();
        if (successful.isEmpty())
            emit encryptionError({}, tr("OMEMO setup failed: %1").arg(job->errorString()));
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
