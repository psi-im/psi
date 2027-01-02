/*
 * psiencryptioncontroller.cpp - application-level encryption registry for Psi
 * Copyright (C) 2026 Sergey Ilinykh
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

#ifdef PSI_ENABLE_PQOMEMO
#include "psipqomemo.h"
#include "omemodeviceview.h"
#endif
#include "contactsettings.h"
#include "psiencryptioncontroller.h"
#include "encryptionlabel.h"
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
#include "omemopepcleanup.h"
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
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>
#include <optional>
#include <utility>

namespace {
// Reuse the unavailable-method UI and send guards. Never persist this ID.
constexpr auto UnreadablePolicy = "psi:unreadable-contact-settings";
constexpr auto OpenPgpMethodId = "openpgp";
#ifdef IRIS_ENABLE_OMEMO
constexpr auto DisabledAccounts = "plugins.options.omemo.disabled-accounts";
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

XMPP::OmemoProtocol roomProtocol(PsiAccount *account, const XMPP::Jid &room)
{
    return account->contactSettings()->roomProfile(room.bare()) == ContactSettings::RoomProfile::Legacy
        ? XMPP::OmemoProtocol::Legacy : XMPP::OmemoProtocol::Omemo2;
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

#ifdef IRIS_ENABLE_OMEMO
// Classic OMEMO shares one modeless review per account. PQ reviews belong
// to the chat whose pending send they can resume.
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

    explicit TrustReviewDialog(PsiEncryptionController *controller, QWidget *sendParent = nullptr)
        : QDialog(sendParent), controller_(controller), pq_(sendParent != nullptr)
    {
        setWindowTitle(tr("Review OMEMO devices — %1").arg(controller_->client()->jid().bare()));
        setModal(false);
        setAttribute(Qt::WA_ShowWithoutActivating, !pq_);
        auto *layout = new QVBoxLayout(this);
        auto *intro = new QLabel(tr("Review new identity keys and session repair requests. "
                                   "Newly discovered devices are added to this list while it is open."), this);
        if (pq_) {
            setObjectName(QStringLiteral("pqOmemoSendReview"));
            setWindowTitle(tr("Review PQ-OMEMO devices — %1").arg(controller_->client()->jid().bare()));
            intro->setText(tr("Compare each full fingerprint with its owner over a trusted channel. "
                              "Check the devices you recognize to continue sending."));
        }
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
        hint_ = hint;
        hint->setWordWrap(true);
        layout->addWidget(hint);
        auto *buttons = new QDialogButtonBox(this);
        // QDialogButtonBox promotes the first AcceptRole button to default
        // on show, even if its autoDefault property was explicitly disabled.
        approve_ = buttons->addButton(tr("Trust / approve selected"), QDialogButtonBox::ActionRole);
        distrust_ = buttons->addButton(tr("Distrust selected"), QDialogButtonBox::DestructiveRole);
        auto *later = buttons->addButton(tr("Not now"), QDialogButtonBox::RejectRole);
        for (auto *button : { approve_, distrust_, later })
            button->setAutoDefault(false);
        connect(tree_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *, int column) {
            if (column == 0)
                updateActions();
        });
        if (pq_) {
            approve_->setText(tr("Trust and send"));
            buttons->removeButton(distrust_);
            distrust_->hide();
            hint_->setText(tr("Loading PQ-OMEMO devices…"));
            approve_->setEnabled(false);
        } else {
            connect(approve_, &QPushButton::clicked, this, [this] { action_ = Action::Approve; accept(); });
        }
        connect(distrust_, &QPushButton::clicked, this, [this] { action_ = Action::Distrust; accept(); });
        connect(later, &QPushButton::clicked, this, &QDialog::reject);
        layout->addWidget(buttons);
        if (pq_)
            return;
        auto *omemo = controller_->omemoEncryption();
        connect(omemo, &XMPP::OmemoEncryption::deviceChanged, this, [this] { refresh(); });
        connect(omemo, &XMPP::OmemoEncryption::deviceRemoved, this, [this] { refresh(); });
        connect(omemo, &XMPP::OmemoEncryption::trustChanged, this, [this] { refresh(); });
    }

#ifdef PSI_ENABLE_PQOMEMO
    void reviewPq(const QString &peer, QWidget *anchor)
    {
        auto *pq = controller_->pqOmemo();
        const auto self = controller_->client()->jid().bare();
        const auto collect = [pq, self, peer] {
            QList<Device> result;
            QSet<QString> owners { self, peer };
            for (const auto &address : std::as_const(owners)) {
                for (const auto &d : pq->devices(address)) {
                    if (!d.id || d.trust == XMPP::EncryptionTrustLevel::Authenticated)
                        continue;
                    Device row;
                    row.owner = XMPP::Jid(address);
                    row.id = d.id;
                    row.identityKey = d.fingerprint;
                    row.label = d.name;
                    result.append(row);
                }
            }
            return result;
        };
        requests_.append({ collect, Purpose::VerifyIdentity, {} });
        const auto update = [this, pq, peer, self, anchor] {
            if (resolving_)
                return;
            if (!pq->enabled() || controller_->client()->jid().bare() != self) {
                reject();
                return;
            }
            waiting_ = pq->reviewPending(peer);
            if (waiting_) {
                hint_->setText(pq->publishingKeys() ? pq->publicationStatus() : tr("Checking PQ-OMEMO devices…"));
                updateActions();
                return;
            }
            const bool empty = rows_.isEmpty();
            refresh();
            const auto error = pq->sendError(peer);
            if (error.isEmpty()) {
                accept();
                return;
            }
            if (rows_.isEmpty()) {
                controller_->reportError(peer, tr("Message NOT sent: %1").arg(error));
                reject();
                return;
            }
            hint_->setText(tr("All listed devices must be verified. Not now keeps your draft."));
            if (empty)
                fitDialog(anchor);
        };
        connect(pq, &PsiPqOmemo::devicesChanged, this, update, Qt::QueuedConnection);
        connect(pq, &PsiPqOmemo::publicationChanged, this, update, Qt::QueuedConnection);
        connect(approve_, &QPushButton::clicked, this, [this, pq, peer] {
            if (waiting_ || resolving_ || pq->reviewPending(peer))
                return;
            PqOmemoVault::DeviceKeys checked;
            for (const auto &row : std::as_const(rows_)) {
                if (row.item->checkState(0) != Qt::Checked)
                    return;
                checked[row.device.owner.bare()].insert(row.device.id, row.device.identityKey);
            }
            waiting_ = true;
            updateActions();
            if (!pq->approveReviewed(checked)) {
                controller_->reportError(peer, tr("Could not confirm PQ-OMEMO devices. Check the current fingerprints."));
                reject();
            }
        });
        connect(controller_->client(), &XMPP::Client::disconnected, this, &QDialog::reject);
        connect(pq, &QObject::destroyed, this, &QDialog::reject);
        connect(this, &QDialog::finished, this, [this] { resolving_ = true; });
        show();
        QMetaObject::invokeMethod(this, update, Qt::QueuedConnection);
    }
#endif

    void add(Request request)
    {
        requests_.append(std::move(request));
        refresh();
    }

    void fitDialog(QWidget *anchor) { tree_->fitDialog(anchor); }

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

        const QSignalBlocker blocker(tree_);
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
                row.item->setCheckState(0, Qt::Unchecked);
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
        updateActions();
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
    void updateActions()
    {
        const bool selected = std::any_of(rows_.cbegin(), rows_.cend(), [](const Row &row) {
            return row.item->checkState(0) == Qt::Checked;
        });
        if (pq_) {
            approve_->setEnabled(!waiting_ && selected && std::all_of(rows_.cbegin(), rows_.cend(), [](const Row &row) {
                return row.item->checkState(0) == Qt::Checked;
            }));
            return;
        }
        approve_->setEnabled(selected);
        distrust_->setEnabled(selected);
    }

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
        row.item->setText(2, pq_ ? QStringLiteral("PQ-OMEMO") : omemoProtocolText(device.protocols));
        row.item->setText(3, formatFingerprint(device.identityKey));
        if (!pq_)
            row.item->setToolTip(3, PsiOmemo::legacyFingerprintTooltip(controller_->omemoEncryption(), device.identityKey));
        row.item->setText(4, row.repair ? (needsManualTrustDecision(device.trust) ? tr("Trust and repair")
                                                                               : tr("Repair session"))
                                        : tr("Verify identity"));
        row.item->setToolTip(0, device.label.isEmpty() ? tr("This device did not publish a verifiable name.")
            : tr("The device name was verified against this OMEMO identity key."));
    }

    PsiEncryptionController *controller_;
    bool pq_ = false;
    bool waiting_ = false;
    QLabel *hint_ = nullptr;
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
    QPointer<QObject>         providerObject;
    EncryptionExtraActionsProvider *extraActions = nullptr;
    EncryptionDiscoveryProvider *discovery = nullptr;
};

PsiEncryptionController::PsiEncryptionController(PsiAccount *account, XMPP::Client *client,
                                                 const QString &profileDataPath, const QString &accountId,
                                                 QObject *parent) :
    QObject(parent), account_(account), client_(client)
{
    Q_ASSERT(account_);
    Q_ASSERT(client_);

    connect(account_->contactSettings(), &ContactSettings::changed, this,
            [this](const QString &owner, const QString &key, const QString &bare) {
                if (owner.isEmpty() && key == QLatin1String("omemo.room-profile"))
                    emit roomPolicyChanged(bare);
            });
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
#ifdef PSI_ENABLE_PQOMEMO
    pqOmemo_ = std::make_unique<PsiPqOmemo>(this, account_, client_, profileDataPath, accountId);
#endif
    omemoStorage_ = std::make_unique<PsiOmemoStorage>(profileDataPath, accountId);
    if (omemoStorage_->isOpen()) {
        auto *settings = account_->contactSettings();
        if (settings->needsOmemoImport()) {
            QSet<QString> enabled, disabled;
            if (omemoStorage_->readLegacyPreferences(enabled, disabled))
                settings->importOmemo(enabled, disabled);
            else
                qWarning("Could not import legacy OMEMO preferences");
        }
        omemoAccountId_ = accountId;
        omemoEnabled_ = !PsiOptions::instance()->getOption(DisabledAccounts, QStringList()).toStringList().contains(accountId);
        if (omemoEnabled_)
            registerOmemo();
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

#ifdef PSI_ENABLE_PQOMEMO
    pqOmemo_.reset();
#endif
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

#ifdef PSI_ENABLE_PQOMEMO
        if (id == XMPP::PqOmemoEncryption::namespaceUri())
            info.icon = IconsetFactory::icon("psi/omemo").icon();
#endif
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
    if (methodId == QLatin1String(UnreadablePolicy))
        return false;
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

QString PsiEncryptionController::methodDisplayName(const QString &methodId) const
{
    if (const auto *method = client_->encryptionManager()->method(methodId)) {
        const auto name = method->name();
        if (!name.isEmpty() && name != methodId)
            return name;
    }
    return encryptionLabel(methodId);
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

bool PsiEncryptionController::roomBodyOnly(const XMPP::Jid &room, const QString &methodId) const
{
#ifdef IRIS_ENABLE_OMEMO
    if (methodId == XMPP::OmemoEncryption::methodId())
        return roomProtocol(account_, room) == XMPP::OmemoProtocol::Legacy;
#endif
    return fileExtensionFallbackNeeded(room, methodId);
}

void PsiEncryptionController::configureGroupchat(const XMPP::Jid &room, const QString &methodId,
                                                 XMPP::EncryptionContext &context) const
{
#ifdef IRIS_ENABLE_OMEMO
    if (methodId == XMPP::OmemoEncryption::methodId()) {
        context.options.insert(QStringLiteral("omemoProtocol"),
                               roomBodyOnly(room, methodId) ? QStringLiteral("legacy") : QStringLiteral("omemo2"));
    }
#else
    Q_UNUSED(room)
    Q_UNUSED(methodId)
    Q_UNUSED(context)
#endif
}

QString PsiEncryptionController::groupchatAvailabilityError(const XMPP::Jid &room, const QString &methodId, bool roomInfoKnown,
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
        const auto protocol = roomProtocol(account_, room);
        if (protocol == XMPP::OmemoProtocol::Legacy && !omemo_->property("legacyGroupchatSupported").toBool())
            return tr("The installed Iris library does not support Legacy OMEMO in rooms");
        const auto state = omemo_->profileState(protocol);
        const auto name = omemoProtocolText(protocol);
        if (state == XMPP::OmemoEncryption::ProfileState::ServerUnsupported)
            return tr("This account's server cannot publish %1 keys for groupchat").arg(name);
        if (state != XMPP::OmemoEncryption::ProfileState::Ready)
            return tr("The %1 profile is not ready for groupchat").arg(name);
    }
#else
    Q_UNUSED(room)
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

    const auto availableMethods = methods(capabilities);
    bool found = current.isEmpty();
    for (const auto &info : availableMethods) {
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
        auto *action = menu->addAction(current == QLatin1String(UnreadablePolicy)
                                           ? tr("Could not read encryption preferences")
                                           : tr("%1 (unavailable)").arg(info.name.isEmpty() ? current : info.name));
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
    // A legacy-only server needs a way to choose Legacy before enabling OMEMO.
    bool preselect = false;
#ifdef IRIS_ENABLE_OMEMO
    if (groupchat && current.isEmpty() && omemo_) {
        const auto ready = omemo_->readyProtocols();
        const auto profile = roomProtocol(account_, jid);
        const bool legacy = omemo_->property("legacyGroupchatSupported").toBool()
            && ready.testFlag(XMPP::OmemoProtocol::Legacy);
        const bool modern = ready.testFlag(XMPP::OmemoProtocol::Omemo2);
        preselect = profile == XMPP::OmemoProtocol::Legacy ? (!legacy && modern) : (!modern && legacy);
    }
#endif
#ifdef PSI_ENABLE_PQOMEMO
    if (pqOmemo_ && !groupchat && !account_->isRoomPrivatePeer(jid) && current != XMPP::OmemoEncryption::methodId()) {
        auto *devices = menu->addAction(tr("Devices and fingerprints…"));
        connect(devices, &QAction::triggered, pqOmemo_.get(),
                [this, jid, parent = menu->parentWidget()] { OmemoDeviceView::showDialog(account_, jid, parent); });
    }
#endif
    if (current.isEmpty() && !preselect)
        return nullptr;
    menu->addSeparator();
    auto *extra = menu->addMenu(tr("Extra"));
    extra->setObjectName(QStringLiteral("encryptionExtraMenu"));
    connect(this, &PsiEncryptionController::selectedMethodChanged, extra,
            [extra, bare = jid.bare(), current](const XMPP::Jid &changed, const QString &id) {
                if (changed.bare() == bare && id != current)
                    extra->menuAction()->setVisible(false);
            });
    const auto peer = groupchat ? jid : capabilityJid(jid);
    const auto selected = [this, jid, groupchat](const QString &id) {
        return (groupchat ? explicitlySelectedMethod(jid) : selectedMethod(jid)) == id;
    };
    for (const auto &info : availableMethods) {
        if (info.id != current)
            continue;
        auto *provider = pluginProvider(info.id);
        auto *registration = pluginMethods_.value(provider);
        if (!registration || !registration->providerObject || !registration->extraActions)
            continue;

        const int accountId = registration->accountId;
        const auto methodId = info.id;
        const auto guard = registration->providerObject;
        const auto descriptors = [this, guard, accountId, jid, peer, groupchat, selected, methodId] {
            const auto *current = pluginMethods_.value(pluginProvider(methodId));
            if (guard && current && current->providerObject == guard && current->extraActions && selected(methodId)
                && (groupchat || capabilityJid(jid) == peer))
                return current->extraActions->encryptionExtraActions(accountId, peer.full(), true);
            return QVariantList {};
        };
        const auto entries = descriptors();
        if (entries.isEmpty())
            continue;
        // Extra only contains actions for the currently selected method.
        const auto enabled = [](const QVariantMap &value) {
            return value.value(QStringLiteral("enabled"), true).toBool();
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
            auto *action = extra->addAction(text);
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
                auto *current = pluginMethods_.value(pluginProvider(methodId));
                if (value.isEmpty() || !enabled(value) || !guard || !current
                    || current->providerObject != guard || !current->extraActions)
                    return;
                QObject *scope = nullptr;
                if (value.value(QStringLiteral("requiresSelected")).toBool()) {
                    scope = new QObject(menu->parentWidget());
                    auto &scopes = current->extraScopes;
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
                current->extraActions->triggerEncryptionExtraAction(accountId, peer.full(), actionId, scope);
            });
        }
    }
#ifdef IRIS_ENABLE_OMEMO
    if (groupchat && omemo_ && (preselect || current == XMPP::OmemoEncryption::methodId())) {
        using Profile = ContactSettings::RoomProfile;
        auto *versions = extra->addMenu(tr("OMEMO version"));
        versions->setObjectName(QStringLiteral("omemoRoomVersionMenu"));
        auto *profiles = new QActionGroup(versions);
        auto *settings = account_->contactSettings();
        const auto add = [&](Profile profile, const QString &label, const QString &id) {
            auto *action = versions->addAction(label);
            profiles->addAction(action);
            action->setData(id);
            action->setCheckable(true);
            action->setChecked(settings->roomProfile(jid.bare()) == profile);
            connect(action, &QAction::triggered, settings, [settings, bare = jid.bare(), profile] {
                settings->setRoomProfile(bare, profile);
            });
        };
        add(Profile::Default, tr("Default (OMEMO 2)"), QStringLiteral("default"));
        add(Profile::Modern, QStringLiteral("OMEMO 2"), QStringLiteral("omemo2"));
        if (omemo_->property("legacyGroupchatSupported").toBool())
            add(Profile::Legacy, tr("Legacy OMEMO"), QStringLiteral("legacy"));
    }
    if (current == XMPP::OmemoEncryption::methodId() && omemo_) {
        auto *diagnostics = extra->addAction(tr("Diagnostics…"));
        diagnostics->setObjectName(QStringLiteral("omemoDiagnosticsAction"));
        connect(diagnostics, &QAction::triggered, this,
                [this, menu] { showOmemoDiagnostics(menu->parentWidget()); });
    }
#endif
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

void PsiEncryptionController::requestGroupchatTrustDecision(const XMPP::Jid &room, const QString &methodId, const QList<XMPP::Jid> &members,
                                                            QWidget *parent, QObject *scope,
                                                            std::function<void(bool)> completion)
{
#ifdef IRIS_ENABLE_OMEMO
    if (omemo_ && methodId == XMPP::OmemoEncryption::methodId() && scope) {
        const QPointer<QObject> guard(scope);
        const auto collect = [this, members, guard, protocol = roomProtocol(account_, room)]() {
            QList<XMPP::OmemoDeviceInfo> candidates;
            if (!guard)
                return candidates;
            for (const auto &member : members)
                candidates.append(omemo_->devices(member));
            return PsiOmemo::devicesForDecision(candidates, 0, protocol,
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
    Q_UNUSED(room)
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
        dialog->add({ std::move(collect), purpose, std::move(completion) });
        dialog->fitDialog(parent);
        dialog->show();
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
    const auto *settings = account_->contactSettings();
    if (const auto method = settings->encryptionMethod(jid.bare()))
        return *method;
    return settings->readFailed() ? QString::fromLatin1(UnreadablePolicy) : QString();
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
    // OTR supports full content for live text but sends file links as body text.
    // Preserve the extension when SFS metadata cannot travel with the link.
    if (method->capabilities().testFlag(XMPP::EncryptionMethod::TextBodyOnly)
        || !method->capabilities().testFlag(XMPP::EncryptionMethod::FullContent))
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

    const auto *settings = account_->contactSettings();
    if (const auto explicitMethod = settings->encryptionMethod(bare))
        return *explicitMethod;
    if (settings->readFailed())
        return QString::fromLatin1(UnreadablePolicy);

    // Migration policy: retain the old OpenPGP/OMEMO per-contact defaults
    // until the user explicitly chooses a method in the unified selector.
    if (account_->hasPgp() && PsiOptions::instance()->getOption("plugins.auto-load.openpgp", false).toBool()) {
        const bool alwaysPgp = PsiOptions::instance()->getOption("options.pgp.always-enabled", false).toBool();
        const bool defaultOn = PsiOptions::instance()->getOption("options.pgp.enabled-by-default", false).toBool();
        if (alwaysPgp || settings->pgpEnabled(bare, defaultOn))
            return QString::fromLatin1(OpenPgpMethodId);
    }

#ifdef IRIS_ENABLE_OMEMO
    if (!account_->isServerless() && omemo_ && omemoStorage_) {
        const bool alwaysEnabled
            = PsiOptions::instance()->getOption("plugins.options.omemo.always-enabled", false).toBool();
        const bool enabledByDefault
            = PsiOptions::instance()->getOption("plugins.options.omemo.enabled-by-default", false).toBool();
        if (alwaysEnabled || settings->omemoEnabled(bare, enabledByDefault)) {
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
    if (!account_->contactSettings()->setEncryptionMethod(bare, methodId))
        return true;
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
    if (required.testFlag(Method::Groupchat) ? account_->contactSettings()->encryptionMethod(peer.bare()).has_value()
                                            : !selectedMethod(peer).isEmpty())
        return;
    auto *method = client_->encryptionManager()->method(methodId);
    if (method && (method->capabilities() & required) == required)
        setSelectedMethod(peer, methodId);
}

void PsiEncryptionController::observeDecryption(const QString &methodId, XMPP::EncryptionJob *job)
{
#ifdef PSI_ENABLE_PQOMEMO
    if (pqOmemo_ && methodId == XMPP::PqOmemoEncryption::namespaceUri())
        pqOmemo_->decrypted(job);
#else
    Q_UNUSED(methodId)
    Q_UNUSED(job)
#endif
}

QString PsiEncryptionController::sendPolicyError(const QString &methodId, const XMPP::Jid &peer) const
{
#ifdef PSI_ENABLE_PQOMEMO
    if (pqOmemo_ && methodId == XMPP::PqOmemoEncryption::namespaceUri())
        return pqOmemo_->sendError(peer);
#else
    Q_UNUSED(methodId)
    Q_UNUSED(peer)
#endif
    return {};
}

void PsiEncryptionController::accountDiscovered()
{
#ifdef PSI_ENABLE_PQOMEMO
    if (pqOmemo_)
        pqOmemo_->online();
#endif
#ifdef IRIS_ENABLE_OMEMO
    setUpOmemo();
#endif
}

XMPP::Jid PsiEncryptionController::prepareMessageRoute(const QString &methodId, const XMPP::Jid &address,
                                                       XMPP::EncryptionContext &operation) const
{
    if (!account_->isRoomPrivatePeer(address))
        return address;
    const auto *method = client_->encryptionManager()->method(methodId);
    if (!method)
        return {};
    const auto identity = operation.isArchiveReplay() ? XMPP::Jid() : account_->occupantIdentity(address);
    return method->prepareRoutedMessage(address, identity, operation);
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
    // Plaintext goes directly to the occupant JID without an encryption route.
    if (methodId.isEmpty())
        return {};
    if (methodId == QLatin1String(UnreadablePolicy))
        return tr("Could not read encryption preferences. Choose a method for this session or reopen the profile.");
    if (!hasMethod(methodId))
        return tr("The selected encryption method is unavailable.");
    // Compatibility for the previous plugin; registered OpenPGP goes through
    // the same availability checks as every other native method.
    if (methodId == QLatin1String(OpenPgpMethodId) && !client_->encryptionManager()->method(methodId))
        return {};
    XMPP::EncryptionContext operation;
    const auto peer = prepareMessageRoute(methodId, jid, operation);
    if (!peer.isValid())
        return tr("Cannot encrypt a private message without a verified real JID for this room participant.");
    const auto error = sendPolicyError(methodId, peer);
    if (!error.isEmpty())
        return error;
    return client_->encryptionManager()->checkMessageSend(methodId, capabilityJid(peer));
}

bool PsiEncryptionController::reviewBeforeSend(const QString &methodId, const XMPP::Jid &jid, QWidget *parent,
                                                std::function<void()> resume)
{
#ifdef PSI_ENABLE_PQOMEMO
    if (!pqOmemo_ || methodId != XMPP::PqOmemoEncryption::namespaceUri() || !parent || account_->isRoomPrivatePeer(jid))
        return false;
    if (auto *existing = parent->findChild<QDialog *>("pqOmemoSendReview", Qt::FindDirectChildrenOnly)) {
        existing->raise();
        existing->activateWindow();
        return true;
    }
    if (pqOmemo_->sendError(jid).isEmpty() || !pqOmemo_->prepareReview(jid.bare()))
        return false;
    auto *dialog = new TrustReviewDialog(this, parent);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    connect(dialog, &QDialog::accepted, parent, std::move(resume), Qt::QueuedConnection);
    dialog->reviewPq(jid.bare(), parent);
    return true;
#else
    Q_UNUSED(methodId)
    Q_UNUSED(jid)
    Q_UNUSED(parent)
    Q_UNUSED(resume)
    return false;
#endif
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
        const bool requested = requestDeviceDecision(
            methodId, prepared.sender, false, nullptr,
            [this, methodId, displayPeer, prepared, recoveryKey](bool approved) {
                decryptionRecoveriesActive_.remove(recoveryKey);
                if (approved)
                    performDecryptionRecovery(methodId, displayPeer, prepared);
            },
            prepared,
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
        registration->providerObject = object;
        registration->extraActions = qobject_cast<EncryptionExtraActionsProvider *>(object);
        registration->discovery = qobject_cast<EncryptionDiscoveryProvider *>(object);
        if (registration->discovery) {
            registration->discovery->setEncryptionDiscoveryManaged(accountId, true);
            qInfo().noquote() << "Encryption discovery managed:" << provider->id();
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
    if (registration->providerObject && registration->discovery)
        registration->discovery->setEncryptionDiscoveryManaged(registration->accountId, false);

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
        if (!registration || !registration->providerObject || !registration->discovery)
            continue;
        const auto tag = registration->discovery->encryptionDiscoveryTag(registration->accountId, peer.full(), body.text());
        if (!tag.isEmpty())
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
        if (!registration || !registration->providerObject || !registration->discovery)
            continue;
        registration->discovery->observeEncryptionDiscovery(registration->accountId, peer.full(), body);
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
        if (!registration || !registration->providerObject || !registration->discovery)
            continue;
        registration->discovery->encryptionPeerUnavailable(registration->accountId, peer.full());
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
                                                   std::function<void(bool)> completion,
                                                   const XMPP::EncryptionMetadata &metadata)
{
    return requestDeviceDecision(methodId, peer, includeOwnDevices, parent, std::move(completion), metadata,
                                 PsiOmemo::DeviceDecision::VerifyIdentity);
}

bool PsiEncryptionController::requestDeviceDecision(const QString &methodId, const XMPP::Jid &peer,
                                                    bool includeOwnDevices, QWidget *parent,
                                                    std::function<void(bool)> completion,
                                                    const XMPP::EncryptionMetadata &metadata,
                                                    PsiOmemo::DeviceDecision purpose)
{
#ifdef IRIS_ENABLE_OMEMO
    if (!omemo_ || methodId != XMPP::OmemoEncryption::methodId())
        return false;

    const QString peerBare = peer.bare();
    if (peerBare.isEmpty())
        return false;
    const auto deviceId = includeOwnDevices ? 0u : metadata.senderDeviceId;
    const auto profile = metadata.details.value(QStringLiteral("omemoProtocol")).toString();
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
    Q_UNUSED(metadata);
    Q_UNUSED(purpose);
    return false;
#endif
}

#ifdef IRIS_ENABLE_OMEMO
void PsiEncryptionController::showOmemoDiagnostics(QWidget *parent) const
{
    const auto name = QStringLiteral("omemoDiagnostics");
    if (auto *existing = parent->findChild<QDialog *>(name, Qt::FindDirectChildrenOnly)) {
        existing->raise();
        existing->activateWindow();
        return;
    }
    auto *dialog = new QDialog(parent);
    dialog->setObjectName(name);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("OMEMO diagnostics — %1").arg(client_->jid().bare()));
    auto *layout = new QVBoxLayout(dialog);
    layout->addWidget(new QLabel(tr("Last %1 warnings for this account across all chats.")
                                      .arg(PsiOmemo::Diagnostics::MaxEntries), dialog));
    auto *log = new QPlainTextEdit(dialog);
    log->setReadOnly(true);
    log->setMaximumBlockCount(PsiOmemo::Diagnostics::MaxEntries);
    log->setPlaceholderText(tr("No warnings recorded."));
    for (const auto &line : omemoDiagnostics_.entries())
        log->appendPlainText(line);
    connect(this, &PsiEncryptionController::omemoDiagnosticAdded, log, &QPlainTextEdit::appendPlainText);
    layout->addWidget(log);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog->resize(680, 360);
    dialog->show();
}

void PsiEncryptionController::registerOmemo()
{
    omemo_ = new XMPP::OmemoEncryption(client_, omemoStorage_.get(), omemoStorage_.get(), this);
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
            [this](const QString &message) {
                emit omemoDiagnosticAdded(omemoDiagnostics_.append(message));
                emit encryptionError({}, message);
            });
}

bool PsiEncryptionController::setOmemoEnabled(bool enabled)
{
    if (cleanupRunning_ || omemoAccountId_.isEmpty() || !omemoStorage_ || !omemoStorage_->isOpen())
        return false;
    if (enabled == omemoEnabled_)
        return true;
    auto *options = PsiOptions::instance();
    const auto previous = options->getOption(DisabledAccounts, QStringList()).toStringList();
    auto disabled = previous;
    disabled.removeAll(omemoAccountId_);
    if (!enabled)
        disabled.append(omemoAccountId_);
    options->setOption(DisabledAccounts, disabled);
    // Never start a destructive PEP operation until the opt-out is durable.
    if (!options->saveNow()) {
        options->setOption(DisabledAccounts, previous);
        return false;
    }

    omemoEnabled_ = enabled;
    if (enabled) {
        registerOmemo();
        if (account_->isAvailable())
            setUpOmemo();
    } else {
        if (trustReview_)
            trustReview_->reject();
        // Stop bundle maintenance and device-list event handlers before deletion.
        // Keep storage and explicit chat selections. A previously encrypted
        // chat must not silently fall back to plaintext.
        auto *old = std::exchange(omemo_, nullptr);
        client_->encryptionManager()->unregisterMethod(old);
        delete old;
    }
    emit methodsChanged();
    return true;
}

void PsiEncryptionController::deleteOmemoPep()
{
    if (cleanupRunning_)
        return;
    if (!account_->isAvailable() || !client_->hasStream() || !client_->jid().compare(account_->jid(), false)
        || !setOmemoEnabled(false)) {
        emit omemoCleanupFinished(false, tr("Connect the account and make sure its settings can be saved."));
        return;
    }
    cleanupRunning_ = true;
    auto *task = new PsiOmemo::PepCleanup(client_);
    connect(task, &XMPP::Task::finished, this, [this, task] {
        cleanupRunning_ = false;
        emit omemoCleanupFinished(task->success(), task->statusString());
    });
    emit methodsChanged();
    task->go(true);
}

XMPP::OmemoEncryption *PsiEncryptionController::omemoEncryption() const { return omemo_; }

void PsiEncryptionController::setUpOmemo(const QString &deviceLabel, bool forcePublication)
{
    if (!omemo_)
        return;
    // A null label on reconnect preserves the existing device name. Only a
    // new identity needs a default; a non-null label is an explicit UI edit.
    const auto label = deviceLabel.isNull() && !omemo_->ownDeviceId() ? ApplicationInfo::name() : deviceLabel;
    auto      *job   = omemo_->setUp(label, forcePublication);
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
