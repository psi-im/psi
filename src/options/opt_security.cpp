/*
 * opt_security.cpp - encryption and key-management options page
 * Copyright (C) 2026 Sergey Ilinykh
 * Copyright (C) 2018 Vyacheslav Karpukhin
 * Copyright (C) 2020 Boris Pek
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 */

#include "opt_security.h"
#include "omemodevicedecision.h"
#include "omemoverificationuri.h"
#include "qrcode/qrcodedialog.h"

#include "iris/xmpp_omemo.h"
#include "psiaccount.h"
#include "psicon.h"
#include "psicontactlist.h"
#include "psiencryptioncontroller.h"
#include "omemodeviceview.h"
#include "psioptions.h"
#include "widgets/KeyTreeWidget.h"

#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QScopedValueRollback>
#include <QSet>
#include <QTabBar>
#include <QTabWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace {
constexpr auto OmemoAlwaysEnabledOption    = "plugins.options.omemo.always-enabled";
constexpr auto OmemoEnabledByDefaultOption = "plugins.options.omemo.enabled-by-default";
constexpr auto RequireEndToEndCallsOption  = "options.media.require-end-to-end";
constexpr auto DeviceOwnerRole             = Qt::UserRole;
constexpr auto DeviceIdentityKeyRole       = Qt::UserRole + 1;
constexpr auto OwnDeviceIdRole             = Qt::UserRole;
constexpr auto OwnDeviceProtocolRole       = Qt::UserRole + 1;

#ifdef IRIS_ENABLE_OMEMO
using PsiOmemo::formatFingerprint;
using PsiOmemo::trustText;
#endif


#ifdef IRIS_ENABLE_OMEMO
QString omemoProtocolText(XMPP::OmemoProtocol protocol)
{
    return protocol == XMPP::OmemoProtocol::Legacy ? QObject::tr("Legacy") : QObject::tr("OMEMO 2");
}

QString omemoProfileStateText(XMPP::OmemoEncryption::ProfileState state)
{
    using State = XMPP::OmemoEncryption::ProfileState;
    switch (state) {
    case State::ServerUnknown:
        return QObject::tr("Server capabilities unknown");
    case State::LocalUnavailable:
        return QObject::tr("Unavailable locally");
    case State::ServerUnsupported:
        return QObject::tr("Unavailable on this server");
    case State::NeedsSetup:
        return QObject::tr("Awaiting publication");
    case State::Initializing:
        return QObject::tr("Publishing keys…");
    case State::Ready:
        return QObject::tr("Ready");
    case State::PublicationError:
        return QObject::tr("Publication failed");
    }
    return {};
}
#endif
} // namespace

OptionsTabSecurity::OptionsTabSecurity(QObject *parent) :
    OptionsTab(parent, "security", "", tr("Security"), tr("Encryption methods and key management"), "psi/cryptoYes")
{
}

QWidget *OptionsTabSecurity::widget()
{
    if (w_)
        return nullptr;

    w_           = new QWidget;
    auto *layout = new QVBoxLayout(w_);

    followPeer_ = new QCheckBox(tr("Follow the contact's encryption settings in direct chats"), w_);
    followPeer_->setToolTip(tr("Allow incoming messages to turn encryption on or off for your replies. "
                               "Uncheck to keep your own choice for each contact, including no encryption. "
                               "This applies to all accounts."));
    layout->addWidget(followPeer_);

    auto *accountLayout = new QHBoxLayout;
    accountLayout->addWidget(new QLabel(tr("Account:"), w_));
    accounts_ = new QComboBox(w_);
    accounts_->setObjectName("securityAccount");
    accountLayout->addWidget(accounts_, 1);
    layout->addLayout(accountLayout);

    accountStatus_ = new QLabel(w_);
    accountStatus_->setWordWrap(true);
    layout->addWidget(accountStatus_);

#ifdef IRIS_ENABLE_OMEMO
    // Keep these controls reachable even when the OMEMO provider is absent.
    auto *actions = new QHBoxLayout;
    toggleOmemo_ = new QPushButton(w_);
    deletePep_ = new QPushButton(tr("Delete OMEMO data from server…"), w_);
    toggleOmemo_->setObjectName("toggleAccountOmemo");
    deletePep_->setObjectName("deleteAccountOmemoPep");
    accountStatus_->setObjectName("securityAccountStatus");
    actions->addWidget(toggleOmemo_);
    actions->addWidget(deletePep_);
#ifdef IRIS_ENABLE_OMEMO
    manageDevices_ = new QPushButton(tr("Devices and fingerprints…"), w_);
    actions->addWidget(manageDevices_);
    connect(manageDevices_, &QPushButton::clicked, w_, [this] {
        if (auto *account = currentAccount())
            OmemoDeviceView::showDialog(account, account->jid(), w_);
    });
#endif
    actions->addStretch();
    layout->addLayout(actions);
    connect(toggleOmemo_, &QPushButton::clicked, w_, [this] {
        QPointer<PsiAccount> account = currentAccount();
        if (!account)
            return;
        auto *controller = account->encryptionController();
        if (!controller || controller->omemoCleanupRunning())
            return;
        const bool enable = !controller->omemoEnabled();
        if (!enable && QMessageBox::question(w_, tr("Disable OMEMO"),
                tr("Disable OMEMO now for %1 on this client? Local keys and published data will be kept. "
                   "New OMEMO messages cannot be decrypted while disabled.").arg(account->jid().bare()),
                QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes)
            return;
        if (account && account == currentAccount() && !controller->setOmemoEnabled(enable))
            QMessageBox::warning(w_, tr("OMEMO"), tr("Could not change the account's OMEMO settings."));
    });
    connect(deletePep_, &QPushButton::clicked, w_, [this] {
        QPointer<PsiAccount> account = currentAccount();
        if (!account || !account->isAvailable())
            return;
        const auto jid = account->jid().bare();
        QMessageBox box(QMessageBox::Warning, tr("Delete OMEMO data"),
                        tr("Disable OMEMO here and delete the Legacy and OMEMO 2 device lists and public key "
                           "bundles for ALL devices of %1 from the server? This cannot be undone. "
                           "Local keys will be kept. Other active clients may publish their data again.").arg(jid),
                        QMessageBox::Cancel, w_);
        box.setTextFormat(Qt::PlainText);
        auto *remove = box.addButton(tr("Delete from server"), QMessageBox::DestructiveRole);
        box.setDefaultButton(QMessageBox::Cancel);
        box.exec();
        if (box.clickedButton() == remove && account && account == currentAccount() && account->jid().bare() == jid)
            account->encryptionController()->deleteOmemoPep();
    });
#endif

    methodTabs_ = new QTabWidget(w_);
    layout->addWidget(methodTabs_, 1);

    omemoPage_            = new QWidget(methodTabs_);
    auto *omemoPageLayout = new QVBoxLayout(omemoPage_);
    omemoPageLayout->setContentsMargins(0, 0, 0, 0);
    auto *tabs = new QTabWidget(omemoPage_);
    omemoPageLayout->addWidget(tabs);

    auto *knownKeysPage   = new QWidget(tabs);
    auto *knownKeysLayout = new QVBoxLayout(knownKeysPage);
    auto *knownKeysHint   = new QLabel(
        tr("Review every identity before trusting it. Trusted devices can receive encrypted messages; distrusted "
               "devices are excluded."),
        knownKeysPage);
    knownKeysHint->setWordWrap(true);
    knownKeysLayout->addWidget(knownKeysHint);
    knownKeys_ = new KeyTreeWidget(knownKeysPage);
    knownKeys_->setColumnCount(5);
    knownKeys_->setHeaderLabels({ tr("User"), tr("Device ID"), tr("Profile"), tr("Trust"), tr("Fingerprint") });
    knownKeys_->setRootIsDecorated(false);
    knownKeys_->sortByColumn(0, Qt::AscendingOrder);
    knownKeys_->setSortingEnabled(true);
    knownKeys_->setSelectionBehavior(QAbstractItemView::SelectRows);
    knownKeys_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    knownKeysLayout->addWidget(knownKeys_, 1);
    auto *knownKeyActions = new QHBoxLayout;
    trustKey_             = new QPushButton(tr("Trust"), knownKeysPage);
    distrustKey_          = new QPushButton(tr("Do not trust"), knownKeysPage);
    auto *copyKey         = new QPushButton(tr("Copy fingerprint"), knownKeysPage);
    knownKeyActions->addWidget(trustKey_);
    knownKeyActions->addWidget(distrustKey_);
    knownKeyActions->addStretch();
    knownKeyActions->addWidget(copyKey);
    knownKeysLayout->addLayout(knownKeyActions);
    tabs->addTab(knownKeysPage, tr("Known keys"));

    auto *ownDevicesPage   = new QWidget(tabs);
    auto *ownDevicesLayout = new QVBoxLayout(ownDevicesPage);
    auto *identityGroup    = new QGroupBox(tr("Current device"), ownDevicesPage);
    auto *identityLayout   = new QFormLayout(identityGroup);
    ownDeviceId_           = new QLabel(identityGroup);
    ownFingerprint_        = new QLabel(identityGroup);
    omemoProfiles_         = new QLabel(identityGroup);
    ownFingerprint_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    ownFingerprint_->setWordWrap(true);
    ownDeviceLabel_ = new QLineEdit(identityGroup);
    identityLayout->addRow(tr("Device ID:"), ownDeviceId_);
    identityLayout->addRow(tr("Device name:"), ownDeviceLabel_);
    auto *fingerprintRow = new QHBoxLayout;
    fingerprintRow->addWidget(ownFingerprint_, 1);
    showQr_ = new QPushButton(tr("Show QR code…"), identityGroup);
    showQr_->setEnabled(false);
    fingerprintRow->addWidget(showQr_);
    identityLayout->addRow(tr("Fingerprint:"), fingerprintRow);
#ifdef IRIS_ENABLE_OMEMO
    connect(showQr_, &QPushButton::clicked, w_, [this] {
        auto *account = currentAccount();
        auto *controller = account ? account->encryptionController() : nullptr;
        auto *omemo = controller ? controller->omemoEncryption() : nullptr;
        if (!omemo)
            return;
        const auto jid = account->jid().bare();
        const auto id = omemo->ownDeviceId();
        const auto uri = PsiOmemo::verificationUri(jid, id, omemo->legacyFingerprint(omemo->ownIdentityKey()));
        if (!uri.isEmpty())
            PsiQrCode::showDialog(w_, tr("Verify OMEMO device"),
                                  tr("%1\nDevice %2 · Legacy OMEMO fingerprint").arg(jid).arg(id), uri);
    });
#endif
    identityLayout->addRow(tr("Published profiles:"), omemoProfiles_);
    setUpOmemo_ = new QPushButton(identityGroup);
    identityLayout->addRow(setUpOmemo_);
#ifdef IRIS_ENABLE_OMEMO
    connect(ownDeviceLabel_, &QLineEdit::textChanged, w_, [this](const QString &name) {
        if (auto *account = currentAccount()) {
            auto *omemo = account->encryptionController()->omemoEncryption();
            if (omemo && omemo->isReady())
                setUpOmemo_->setText(name == omemo->ownDeviceLabel() ? tr("Republish keys") : tr("Save name"));
        }
    });
#endif
    ownDevicesLayout->addWidget(identityGroup);

    auto *otherDevicesHint = new QLabel(
        tr("Other devices registered for this account. Retiring one removes it from the published OMEMO device lists, "
           "so it will no longer receive encrypted messages."),
        ownDevicesPage);
    otherDevicesHint->setWordWrap(true);
    ownDevicesLayout->addWidget(otherDevicesHint);
    ownDevices_ = new KeyTreeWidget(ownDevicesPage);
    ownDevices_->setColumnCount(4);
    ownDevices_->setHeaderLabels({ tr("Device"), tr("Device ID"), tr("Profile"), tr("Fingerprint") });
    ownDevices_->setRootIsDecorated(false);
    ownDevices_->sortByColumn(0, Qt::AscendingOrder);
    ownDevices_->setSortingEnabled(true);
    ownDevices_->setSelectionBehavior(QAbstractItemView::SelectRows);
    ownDevices_->setSelectionMode(QAbstractItemView::SingleSelection);
    ownDevicesLayout->addWidget(ownDevices_, 1);
    auto *ownDeviceActions = new QHBoxLayout;
    retireOwnDevice_       = new QPushButton(tr("Retire device"), ownDevicesPage);
    sanitizePep_           = new QPushButton(tr("Sanitize OMEMO PEP"), ownDevicesPage);
    ownDeviceActions->addWidget(retireOwnDevice_);
    ownDeviceActions->addWidget(sanitizePep_);
    ownDeviceActions->addStretch();
    ownDevicesLayout->addLayout(ownDeviceActions);
    tabs->addTab(ownDevicesPage, tr("Own keys"));

    auto *configurationPage   = new QWidget(tabs);
    auto *configurationLayout = new QVBoxLayout(configurationPage);
    auto *policyGroup         = new QGroupBox(tr("OMEMO encryption policy"), configurationPage);
    auto *policyLayout        = new QVBoxLayout(policyGroup);
    alwaysEnabled_            = new QRadioButton(tr("Always enabled"), policyGroup);
    enabledByDefault_         = new QRadioButton(tr("Enabled by default"), policyGroup);
    disabledByDefault_        = new QRadioButton(tr("Disabled by default"), policyGroup);
    auto *policyButtons       = new QButtonGroup(policyGroup);
    policyButtons->addButton(alwaysEnabled_);
    policyButtons->addButton(enabledByDefault_);
    policyButtons->addButton(disabledByDefault_);
    policyLayout->addWidget(alwaysEnabled_);
    policyLayout->addWidget(enabledByDefault_);
    policyLayout->addWidget(disabledByDefault_);
    configurationLayout->addWidget(policyGroup);
    auto *policyHint = new QLabel(
        tr("This is the global default for new chats. A method selected in an individual chat overrides it for that "
           "contact. New OMEMO identities always require an explicit trust decision."),
        configurationPage);
    policyHint->setWordWrap(true);
    configurationLayout->addWidget(policyHint);
    auto *callsGroup  = new QGroupBox(tr("Calls, whiteboards and files"), configurationPage);
    auto *callsLayout = new QVBoxLayout(callsGroup);
    requireEndToEnd_  = new QCheckBox(tr("With contacts whose chat uses OMEMO: only with encryption verified by OMEMO"),
                                      callsGroup);
    requireEndToEnd_->setToolTip(
        tr("The encryption keys of a call or whiteboard are confirmed with a trusted OMEMO device of the "
           "contact, and files are encrypted end to end (JET-OMEMO). Sessions that cannot be protected are "
           "refused instead of running unprotected. Contacts whose chat is not encrypted with OMEMO are not "
           "affected. Files to OMEMO contacts are encrypted whenever the contact supports it, also without "
           "this option."));
    callsLayout->addWidget(requireEndToEnd_);
    configurationLayout->addWidget(callsGroup);
    configurationLayout->addStretch();
    tabs->addTab(configurationPage, tr("Configuration"));

    connect(accounts_, qOverload<int>(&QComboBox::currentIndexChanged), w_, [this](int) {
        updateControllerConnections();
        refresh();
    });
    connect(trustKey_, &QPushButton::clicked, w_, [this]() { setTrustForSelection(true); });
    connect(distrustKey_, &QPushButton::clicked, w_, [this]() { setTrustForSelection(false); });
    connect(knownKeys_, &QTreeWidget::itemSelectionChanged, w_, [this]() {
        const bool selected = !knownKeys_->selectedItems().isEmpty();
        trustKey_->setEnabled(selected);
        distrustKey_->setEnabled(selected);
    });
    connect(ownDevices_, &QTreeWidget::itemSelectionChanged, w_,
            [this]() { retireOwnDevice_->setEnabled(!ownDevices_->selectedItems().isEmpty()); });
    connect(copyKey, &QPushButton::clicked, w_, [this]() {
        QStringList fingerprints;
        for (const auto *item : knownKeys_->selectedItems())
            fingerprints.append(item->text(4));
        QApplication::clipboard()->setText(fingerprints.join(QLatin1Char('\n')));
    });
    connect(setUpOmemo_, &QPushButton::clicked, w_, [this]() {
#ifdef IRIS_ENABLE_OMEMO
        auto *account = currentAccount();
        if (!account)
            return;
        auto *controller = account->encryptionController();
        if (!controller || !controller->omemoEncryption())
            return;
        auto *omemo = controller->omemoEncryption();
        const auto label = ownDeviceLabel_->text();
        controller->setUpOmemo(label.isEmpty() ? QStringLiteral("") : label,
                               omemo->isReady() && label == omemo->ownDeviceLabel());
#endif
    });
    connect(sanitizePep_, &QPushButton::clicked, w_, [this]() {
#ifdef IRIS_ENABLE_OMEMO
        auto *account    = currentAccount();
        auto *controller = account ? account->encryptionController() : nullptr;
        auto *omemo      = controller ? controller->omemoEncryption() : nullptr;
        if (!omemo)
            return;

        const auto answer = QMessageBox::warning(
            w_, tr("Sanitize OMEMO PEP"),
            tr("Psi will verify this account's OMEMO 2 device list and bundles. A broken bundle for this device "
               "will be republished. Devices with no published bundle in either profile will be removed from "
               "the device lists and will stop receiving new encrypted messages."),
            QMessageBox::Cancel | QMessageBox::Ok, QMessageBox::Cancel);
        if (answer != QMessageBox::Ok)
            return;

        accountStatus_->setText(tr("Checking OMEMO PEP data…"));
        auto      *job      = omemo->sanitizeOwnPep();
        const auto finished = [this, job]() {
            if (!job->success())
                QMessageBox::warning(w_, tr("OMEMO"), job->errorString());
            else
                accountStatus_->setText(tr("OMEMO PEP data has been sanitized."));
            refreshOmemo();
            job->deleteLater();
        };
        if (job->isFinished())
            finished();
        else
            connect(job, &XMPP::EncryptionJob::finished, w_, finished);
#endif
    });
    connect(retireOwnDevice_, &QPushButton::clicked, w_, [this]() {
#ifdef IRIS_ENABLE_OMEMO
        auto *account    = currentAccount();
        auto *controller = account ? account->encryptionController() : nullptr;
        auto *omemo      = controller ? controller->omemoEncryption() : nullptr;
        if (!omemo)
            return;

        const auto selected = ownDevices_->selectedItems();
        if (selected.isEmpty())
            return;
        const auto answer = QMessageBox::warning(
            w_, tr("Retire OMEMO device"),
            tr("The selected device will stop receiving new encrypted messages. Its published bundle will remain on "
               "the server."),
            QMessageBox::Cancel | QMessageBox::Ok, QMessageBox::Cancel);
        if (answer != QMessageBox::Ok)
            return;

        const auto deviceId = selected.constFirst()->data(0, OwnDeviceIdRole).toUInt();
        const auto protocol
            = static_cast<XMPP::OmemoProtocol>(selected.constFirst()->data(0, OwnDeviceProtocolRole).toUInt());
        auto      *job      = omemo->retireOwnDevice(deviceId, protocol);
        const auto finished = [this, job]() {
            if (!job->success())
                QMessageBox::warning(w_, tr("OMEMO"), job->errorString());
            else
                refreshOmemo();
            job->deleteLater();
        };
        if (job->isFinished())
            finished();
        else
            connect(job, &XMPP::EncryptionJob::finished, w_, finished);
#endif
    });

    refreshAccounts();
    return w_;
}

void OptionsTabSecurity::setData(PsiCon *psi, QWidget *)
{
    psi_ = psi;
    if (w_)
        refreshAccounts();
}

void OptionsTabSecurity::applyOptions()
{
    if (!w_)
        return;

    PsiOptions::instance()->setOption(PsiEncryptionController::FollowPeerOption, followPeer_->isChecked());
    PsiOptions::instance()->setOption(OmemoAlwaysEnabledOption, alwaysEnabled_->isChecked());
    PsiOptions::instance()->setOption(OmemoEnabledByDefaultOption, enabledByDefault_->isChecked());
    PsiOptions::instance()->setOption(RequireEndToEndCallsOption, requireEndToEnd_->isChecked());

    // Snapshot because applying a provider may emit method-change notifications.
    QList<QPointer<QWidget>> pages;
    for (int i = 0; i < methodTabs_->count(); ++i)
        pages.append(methodTabs_->widget(i));
    for (const auto &page : pages) {
        if (page && page->metaObject()->indexOfSlot("applySettings()") >= 0)
            QMetaObject::invokeMethod(page.data(), "applySettings", Qt::DirectConnection);
    }
}

void OptionsTabSecurity::restoreOptions()
{
    if (!w_)
        return;

    followPeer_->setChecked(PsiOptions::instance()->getOption(PsiEncryptionController::FollowPeerOption, true).toBool());
    const bool alwaysEnabled    = PsiOptions::instance()->getOption(OmemoAlwaysEnabledOption, false).toBool();
    const bool enabledByDefault = PsiOptions::instance()->getOption(OmemoEnabledByDefaultOption, false).toBool();
    alwaysEnabled_->setChecked(alwaysEnabled);
    enabledByDefault_->setChecked(!alwaysEnabled && enabledByDefault);
    disabledByDefault_->setChecked(!alwaysEnabled && !enabledByDefault);
    requireEndToEnd_->setChecked(PsiOptions::instance()->getOption(RequireEndToEndCallsOption, false).toBool());
    for (int i = 0; i < methodTabs_->count(); ++i) {
        auto *page = methodTabs_->widget(i);
        if (page->metaObject()->indexOfSlot("restoreSettings()") >= 0)
            QMetaObject::invokeMethod(page, "restoreSettings", Qt::DirectConnection);
    }
}

PsiAccount *OptionsTabSecurity::currentAccount() const
{
    if (!psi_ || !accounts_)
        return nullptr;
    return psi_->contactList()->getAccount(accounts_->currentData().toString());
}

void OptionsTabSecurity::refreshAccounts()
{
    if (!accounts_ || !psi_)
        return;

    const QString currentId = accounts_->currentData().toString();
    accounts_->blockSignals(true);
    accounts_->clear();
    for (auto *account : psi_->contactList()->enabledAccounts())
        accounts_->addItem(account->nameWithJid(), account->id());
    const int previousIndex = accounts_->findData(currentId);
    accounts_->setCurrentIndex(previousIndex >= 0 ? previousIndex : (accounts_->count() ? 0 : -1));
    accounts_->blockSignals(false);

    updateControllerConnections();
    refresh();
}

void OptionsTabSecurity::updateControllerConnections()
{
    disconnect(cleanupConnection_);
    disconnect(activityConnection_);
    disconnect(methodsConnection_);
    disconnect(stateConnection_);
    disconnect(errorConnection_);

    auto *account    = currentAccount();
    auto *controller = account ? account->encryptionController() : nullptr;
    if (!controller || !w_)
        return;

#ifdef IRIS_ENABLE_OMEMO
    cleanupConnection_ = connect(controller, &PsiEncryptionController::omemoCleanupFinished, w_,
                                 [this](bool success, const QString &details) {
        refresh();
        accountStatus_->setText(success ? tr("Server cleanup completed. OMEMO remains disabled.")
                                        : tr("Server cleanup incomplete. %1").arg(details));
    });
    activityConnection_ = connect(account, &PsiAccount::updatedActivity, w_, [this] { refreshOmemo(); });
#endif
    methodsConnection_ = connect(controller, &PsiEncryptionController::methodsChanged, w_, [this]() {
        if (!changingTrust_)
            refresh();
    });
    stateConnection_   = connect(controller, &PsiEncryptionController::methodStateChanged, w_, [this](const QString &) {
        if (!changingTrust_)
            refreshOmemo();
    });
    errorConnection_   = connect(controller, &PsiEncryptionController::encryptionError, w_,
                                 [this](const XMPP::Jid &, const QString &message) { accountStatus_->setText(message); });
}

void OptionsTabSecurity::refresh()
{
    if (!w_)
        return;
    refreshMethods();
    refreshOmemo();
}

void OptionsTabSecurity::refreshMethods()
{
    if (!methodTabs_ || refreshingMethods_)
        return;
    const QScopedValueRollback<bool> refreshing(refreshingMethods_, true);

    const QString previousSettings = methodTabs_->currentWidget()
        ? methodTabs_->currentWidget()->property("encryptionSettingsId").toString()
        : QString();
    QHash<QString, QPointer<QWidget>> existing;
    for (int i = 0; i < methodTabs_->count(); ++i) {
        auto *page = methodTabs_->widget(i);
        existing.insert(page->property("encryptionMethodId").toString(), page);
    }

    auto *account = currentAccount();
    auto *controller = account ? account->encryptionController() : nullptr;
    struct Page {
        QPointer<QWidget> widget;
        QString title;
        QIcon icon;
    };
    QList<Page> desired;
    QSet<QString> settingsIds;
    if (controller) {
        for (const auto &method : controller->methods()) {
            QWidget *page = nullptr;
#ifdef IRIS_ENABLE_OMEMO
            if (method.id == XMPP::OmemoEncryption::methodId()) {
                page = omemoPage_;
            } else
#endif
            if (method.pluginProvided && method.uiCapabilities.testFlag(EncryptionMethodProvider::Settings)) {
                auto *old = existing.value(method.id).data();
                if (old && (settingsController_ == controller
                            || controller->rebindSettingsWidget(method.id, old, settingsController_.data()))) {
                    page = old;
                } else {
                    page = controller->createSettingsWidget(method.id, methodTabs_);
                    if (page) {
                        if (page->metaObject()->indexOfSignal("settingsChanged()") >= 0)
                            connect(page, SIGNAL(settingsChanged()), this, SIGNAL(dataChanged()), Qt::UniqueConnection);
                        else
                            emit connectDataChanged(page);
                    }
                }
            }
            // A protocol without its own settings is not an empty settings page.
            if (!page)
                continue;
            auto settingsId = page->property("encryptionSettingsId").toString();
            if (settingsId.isEmpty())
                settingsId = method.id;
            if (settingsIds.contains(settingsId)) {
                if (page != omemoPage_ && methodTabs_->indexOf(page) < 0)
                    delete page;
                continue;
            }
            settingsIds.insert(settingsId);
            page->setProperty("encryptionSettingsId", settingsId);
            page->setProperty("encryptionMethodId", method.id);
            auto title = page->property("encryptionSettingsName").toString();
            desired.append({ page, title.isEmpty() ? method.name : title, method.icon });
        }
    }
    settingsController_ = controller;

    // Reconcile instead of rebuilding live widgets; their unapplied settings
    // and key selection must survive unrelated method registration changes.
    QSet<QWidget *> retained;
    for (const auto &entry : desired) {
        if (entry.widget)
            retained.insert(entry.widget.data());
    }
    for (int i = methodTabs_->count() - 1; i >= 0; --i) {
        auto *page = methodTabs_->widget(i);
        if (!retained.contains(page)) {
            methodTabs_->removeTab(i);
            if (page != omemoPage_)
                delete page;
        }
    }

    int restoreIndex = -1;
    int index = 0;
    for (const auto &entry : desired) {
        auto *page = entry.widget.data();
        if (!page)
            continue;
        const int current = methodTabs_->indexOf(page);
        if (current < 0)
            methodTabs_->insertTab(index, page, entry.icon, entry.title);
        else if (current != index)
            methodTabs_->tabBar()->moveTab(current, index);
        methodTabs_->setTabText(index, entry.title);
        methodTabs_->setTabIcon(index, entry.icon);
        if (page->property("encryptionSettingsId").toString() == previousSettings)
            restoreIndex = index;
        ++index;
    }
    if (restoreIndex >= 0)
        methodTabs_->setCurrentIndex(restoreIndex);

    if (!controller)
        accountStatus_->setText(tr("Select an account to manage its encryption settings."));
    else if (methodTabs_->count() == 0)
        accountStatus_->setText(tr("No encryption settings are available for this account."));
    else
        accountStatus_->setText(tr("Manage the selected account's encryption methods, keys and trust decisions."));
}

void OptionsTabSecurity::refreshOmemo()
{
    showQr_->setEnabled(false);
    ownDeviceId_->clear();
    ownFingerprint_->clear();
    ownFingerprint_->setToolTip({});
    omemoProfiles_->clear();
    ownDeviceLabel_->clear();
    knownKeys_->clear();
    ownDevices_->clear();
    trustKey_->setEnabled(false);
    distrustKey_->setEnabled(false);
    retireOwnDevice_->setEnabled(false);
    sanitizePep_->setEnabled(false);

#ifdef IRIS_ENABLE_OMEMO
    auto *account    = currentAccount();
    auto *controller = account ? account->encryptionController() : nullptr;
    auto *omemo      = controller ? controller->omemoEncryption() : nullptr;
    const bool supported = controller && !account->isServerless();
    const bool busy = supported && controller->omemoCleanupRunning();
    toggleOmemo_->setVisible(supported);
    deletePep_->setVisible(supported);
    manageDevices_->setVisible(supported);
    manageDevices_->setEnabled(supported && !busy);
    toggleOmemo_->setEnabled(supported && !busy);
    toggleOmemo_->setText(supported && controller->omemoEnabled() ? tr("Disable OMEMO…") : tr("Enable OMEMO"));
    deletePep_->setEnabled(supported && !busy && account->isAvailable());
    deletePep_->setToolTip(tr("Connect this account to manage its published data."));
    if (busy)
        accountStatus_->setText(tr("Deleting OMEMO data from the server…"));
    if (!omemo) {
        ownDeviceId_->setText(tr("OMEMO is unavailable in this build."));
        setUpOmemo_->setEnabled(false);
        setUpOmemo_->setText(tr("Set up OMEMO"));
        ownDeviceLabel_->setEnabled(false);
        return;
    }

    ownDeviceId_->setText(omemo->isReady() ? QString::number(omemo->ownDeviceId()) : tr("Not set up"));
    ownFingerprint_->setText(formatFingerprint(omemo->ownIdentityKey()));
    const auto legacyTooltip = [omemo](const QByteArray &identity) {
        return PsiOmemo::legacyFingerprintTooltip(omemo, identity);
    };
    ownFingerprint_->setToolTip(legacyTooltip(omemo->ownIdentityKey()));
    showQr_->setEnabled(!PsiOmemo::verificationUri(account->jid().bare(), omemo->ownDeviceId(),
                                                   omemo->legacyFingerprint(omemo->ownIdentityKey())).isEmpty());
    ownDeviceLabel_->setEnabled(true);
    ownDeviceLabel_->setText(omemo->isReady() ? omemo->ownDeviceLabel() : QStringLiteral("Psi"));
    setUpOmemo_->setEnabled(true);
    setUpOmemo_->setText(omemo->isReady() ? tr("Republish keys") : tr("Set up OMEMO"));
    QStringList states;
    for (const auto profile : { XMPP::OmemoProtocol::Omemo2, XMPP::OmemoProtocol::Legacy }) {
        states.append(
            tr("%1 — %2").arg(omemoProtocolText(profile), omemoProfileStateText(omemo->profileState(profile))));
    }
    omemoProfiles_->setText(states.join(QLatin1Char('\n')));
    sanitizePep_->setEnabled(omemo->readyProtocols().testFlag(XMPP::OmemoProtocol::Omemo2));

    for (const auto &device : omemo->devices()) {
        if (device.identityKey.isEmpty())
            continue;
        auto *item = new DeviceKeyItem(knownKeys_, device.id);
        item->setText(0, device.owner.bare());
        item->setText(2, omemoProtocolText(device.protocol));
        item->setText(3, trustText(device.trust));
        item->setText(4, formatFingerprint(device.identityKey));
        item->setToolTip(4, legacyTooltip(device.identityKey));
        item->setData(0, DeviceOwnerRole, device.owner.bare());
        item->setData(0, DeviceIdentityKeyRole, device.identityKey);
    }

    for (const auto &device : omemo->devices(account->jid().bare())) {
        if (!device.active || device.id == omemo->ownDeviceId())
            continue;
        auto *item = new DeviceKeyItem(ownDevices_, device.id);
        item->setText(0, device.label.isEmpty() ? tr("Unnamed device") : device.label);
        item->setText(2, omemoProtocolText(device.protocol));
        item->setText(3, formatFingerprint(device.identityKey));
        item->setToolTip(3, legacyTooltip(device.identityKey));
        item->setData(0, OwnDeviceIdRole, device.id);
        item->setData(0, OwnDeviceProtocolRole, static_cast<quint32>(device.protocol));
    }
    knownKeys_->fitInitialColumns();
    ownDevices_->fitInitialColumns();
#else
    ownDeviceId_->setText(tr("OMEMO support is not compiled in."));
    setUpOmemo_->setEnabled(false);
    setUpOmemo_->setText(tr("Set up OMEMO"));
    ownDeviceLabel_->setEnabled(false);
#endif
}

void OptionsTabSecurity::setTrustForSelection(bool trusted)
{
#ifdef IRIS_ENABLE_OMEMO
    auto *account    = currentAccount();
    auto *controller = account ? account->encryptionController() : nullptr;
    auto *omemo      = controller ? controller->omemoEncryption() : nullptr;
    if (!omemo)
        return;

    const auto level = trusted ? XMPP::EncryptionTrustLevel::ManuallyTrusted : XMPP::EncryptionTrustLevel::Distrusted;
    QList<QPair<XMPP::Jid, QByteArray>> keys;
    for (const auto *item : knownKeys_->selectedItems())
        keys.append({ XMPP::Jid(item->data(0, DeviceOwnerRole).toString()),
                      item->data(0, DeviceIdentityKeyRole).toByteArray() });

    changingTrust_ = true;
    for (const auto &[owner, identityKey] : keys) {
        if (!omemo->setTrustLevel(owner, identityKey, level))
            QMessageBox::warning(w_, tr("OMEMO"), tr("Could not save the trust decision."));
    }
    changingTrust_ = false;
    refreshOmemo();
#else
    Q_UNUSED(trusted);
#endif
}
