// SPDX-License-Identifier: GPL-2.0-or-later
#include "omemodeviceview.h"
#ifdef IRIS_ENABLE_OMEMO
#include "contactsettings.h"
#include "omemodevicedecision.h"
#include "psiaccount.h"
#include "psiencryptioncontroller.h"
#include "widgets/KeyTreeWidget.h"
#ifdef PSI_ENABLE_PQOMEMO
#include "psipqomemo.h"
#endif
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QProgressBar>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <iris/xmpp_client.h>

using namespace XMPP;
namespace {
enum Column { Name, Id, Profile, Trust, Fingerprint };
enum Role { Identity = Qt::UserRole, Local, IsPq, LegacyFingerprint, AliasKey, PublishedName, Verified };
QString aliasKey(bool pq, const QByteArray &key)
{
    return (pq ? QStringLiteral("pq-") : QStringLiteral("omemo-")) + QString::fromLatin1(key.toHex());
}
}

OmemoDeviceView::OmemoDeviceView(PsiAccount *pa, const Jid &jid, QWidget *parent, bool local) :
    QWidget(parent), account(pa), peer(jid.bare()), includeLocal(local)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *hint = new QLabel(tr("Compare the full fingerprint over a trusted channel before trusting a device."), this);
    hint->setWordWrap(true);
    layout->addWidget(hint);
    keys = new KeyTreeWidget(this);
    keys->setRootIsDecorated(false);
    keys->setHeaderLabels({ tr("Device"), tr("ID"), tr("Profile"), tr("Trust"), tr("Fingerprint") });
    keys->setSelectionMode(QAbstractItemView::SingleSelection);
    layout->addWidget(keys, 1);
    detail = new QLabel(this);
    detail->setTextFormat(Qt::PlainText);
    detail->setWordWrap(true);
    detail->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    layout->addWidget(detail);
    auto *actions = new QHBoxLayout;
    layout->addLayout(actions);
    const auto button = [this](QHBoxLayout *row, const QString &text) {
        auto *b = new QPushButton(text, this);
        b->setAutoDefault(false);
        row->addWidget(b);
        return b;
    };
    trust    = button(actions, tr("Trust"));
    distrust = button(actions, tr("Do not trust"));
    rename   = button(actions, tr("Local name…"));
    actions->addStretch();
    actions = new QHBoxLayout;
    layout->addLayout(actions);
    copy = button(actions, tr("Copy fingerprint"));
    copy->setObjectName("copyOmemoFingerprint");
    copyLegacy = button(actions, tr("Copy legacy fingerprint"));
    actions->addStretch();
    status = new QLabel(this);
    status->setTextFormat(Qt::PlainText);
    status->setWordWrap(true);
    layout->addWidget(status);
    auto *controller = pa->encryptionController();
    connect(keys, &QTreeWidget::currentItemChanged, this, &OmemoDeviceView::updateActions);
    connect(trust, &QPushButton::clicked, this, [this] { setTrust(true); });
    connect(distrust, &QPushButton::clicked, this, [this] { setTrust(false); });
    connect(rename, &QPushButton::clicked, this, &OmemoDeviceView::editName);
    connect(copy, &QPushButton::clicked, this, [this] {
        if (auto item = keys->currentItem())
            QApplication::clipboard()->setText(item->text(Fingerprint));
    });
    connect(copyLegacy, &QPushButton::clicked, this, [this] {
        if (auto item = keys->currentItem())
            QApplication::clipboard()->setText(item->data(0, LegacyFingerprint).toString());
    });
    connect(controller, &PsiEncryptionController::methodsChanged, this, &OmemoDeviceView::rebuild,
            Qt::QueuedConnection);
    connect(pa, &QObject::destroyed, this, [this] {
        setEnabled(false);
        keys->clear();
    });
    connect(pa->contactSettings(), &ContactSettings::changed, this,
            [this](const QString &owner, const QString &, const QString &bare) {
                if (owner == "omemo-alias" && bare == peer)
                    rebuild();
            });
#ifdef PSI_ENABLE_PQOMEMO
    auto *progress = new QProgressBar(this);
    progress->setRange(0, 0);
    progress->hide();
    layout->addWidget(progress);
    auto *phase = new QLabel(this);
    phase->setTextFormat(Qt::PlainText);
    phase->setWordWrap(true);
    phase->hide();
    layout->addWidget(phase);
    setup = new QPushButton(this);
    setup->setAutoDefault(false);
    layout->addWidget(setup, 0, Qt::AlignLeft);
    if (auto *pq = controller->pqOmemo()) {
        connect(pq, &PsiPqOmemo::devicesChanged, this, &OmemoDeviceView::rebuild);
        if (includeLocal) {
            const auto update = [pq, phase, progress] {
                phase->setText(pq->publicationStatus());
                phase->setVisible(pq->enabled() && !phase->text().isEmpty());
                progress->setVisible(pq->publishingKeys());
            };
            connect(pq, &PsiPqOmemo::publicationChanged, this, update);
            connect(pq, &PsiPqOmemo::devicesChanged, this, update);
            update();
        }
        connect(setup, &QPushButton::clicked, pq, [this, pq] {
            if (!pq->enabled()) {
                QPointer<OmemoDeviceView> guard(this);
                QPointer<PsiPqOmemo>      method(pq);
                pq->enable(this);
                if (guard && account && method && pq->enabled() && peer != account->jid().bare())
                    pq->refresh(peer);
            } else {
                pq->publish();
            }
        });
    }
#endif
    rebuild();
}

bool OmemoDeviceView::hasDevices() const { return keys->topLevelItemCount() != 0; }

void OmemoDeviceView::rebuild()
{
    if (!account)
        return;
    auto *controller = account->encryptionController();
    auto *omemo      = controller->omemoEncryption();
    if (observed != omemo) {
        if (observed)
            disconnect(observed, nullptr, this, nullptr);
        observed = omemo;
        if (omemo) {
            const auto changed = [this](const Jid &owner) {
                if (owner.bare() == peer)
                    rebuild();
            };
            connect(omemo, &OmemoEncryption::deviceChanged, this, changed);
            connect(omemo, &OmemoEncryption::deviceRemoved, this, changed);
            connect(omemo, &OmemoEncryption::trustChanged, this, changed);
            connect(omemo, &OmemoEncryption::readyChanged, this, &OmemoDeviceView::rebuild);
        }
    }
    const QSignalBlocker blocker(keys);
    const auto          *current    = keys->currentItem();
    const auto           selected   = current ? current->data(0, Identity).toByteArray() : QByteArray();
    const auto           profile    = current ? current->text(Profile) : QString();
    const auto           selectedId = current ? current->text(Id) : QString();
    keys->clear();
    const auto add = [&](QString name, quint32 id, const QString &protocol, EncryptionTrustLevel level,
                         const QByteArray &key, bool local, bool pq, bool active = true) {
        if (key.isEmpty())
            return;
        auto *row = new DeviceKeyItem(keys, id);
        if (!id)
            row->setText(Id, QStringLiteral("—"));
        row->setData(0, Verified, level == EncryptionTrustLevel::Authenticated);
        row->setData(0, Identity, key);
        row->setData(0, Local, local);
        row->setData(0, IsPq, pq);
        row->setData(0, PublishedName, name);
        const auto alias = aliasKey(pq, key);
        row->setData(0, AliasKey, alias);
        if (!local) {
            const auto nickname = account->contactSettings()->value("omemo-alias", alias, peer).toString();
            if (!nickname.isEmpty()) {
                row->setToolTip(Name,
                                name.isEmpty() ? tr("Local name") : tr("Published name: %1").arg(name.toHtmlEscaped()));
                name = tr("%1 (local)").arg(nickname);
            }
        }
        if (local)
            name = name.isEmpty() ? tr("This device") : tr("%1 (this device)").arg(name);
        else if (name.isEmpty())
            name = tr("Unnamed device");
        if (!active)
            name += tr(" (inactive)");
        row->setText(Name, name);
        row->setText(Profile, protocol);
        row->setText(Trust, local ? tr("Own key") : PsiOmemo::trustText(level));
        row->setText(Fingerprint, PsiOmemo::formatFingerprint(key));
        if (!pq) {
            row->setToolTip(Fingerprint, PsiOmemo::legacyFingerprintTooltip(omemo, key));
            row->setData(0, LegacyFingerprint, PsiOmemo::formatFingerprint(omemo->legacyFingerprint(key)).toUpper());
        }
        if (key == selected && profile == protocol && selectedId == row->text(Id))
            keys->setCurrentItem(row);
    };
    const bool own = account->jid().bare() == peer;
    if (omemo) {
        if ((own || includeLocal) && omemo->ownDeviceId())
            add(omemo->ownDeviceLabel(), omemo->ownDeviceId(), tr("Legacy / OMEMO 2"),
                EncryptionTrustLevel::Authenticated, omemo->ownIdentityKey(), true, false);
        for (const auto &device : omemo->devices(peer)) {
            if (own && device.id == omemo->ownDeviceId() && device.identityKey == omemo->ownIdentityKey())
                continue;
            add(device.label, device.id,
                device.protocol == OmemoProtocol::Legacy ? tr("Legacy OMEMO") : QStringLiteral("OMEMO 2"), device.trust,
                device.identityKey, false, false, device.active);
        }
    }
    QString info;
#ifdef PSI_ENABLE_PQOMEMO
    auto *pq = controller->pqOmemo();
    setup->setVisible(pq && includeLocal);
    if (pq) {
        setup->setText(pq->enabled() ? tr("Republish PQ-OMEMO keys") : tr("Set up PQ-OMEMO…"));
        setup->setEnabled(!pq->enabled() || (account->isAvailable() && !pq->publishingKeys()));
        if (pq->enabled()) {
            if (own || includeLocal) {
                const auto d = pq->localDevice();
                add(d.name, d.id, "PQ-OMEMO", d.trust, d.fingerprint, true, true);
            }
            for (const auto &d : pq->devices(peer))
                add(d.name, d.id, "PQ-OMEMO", d.trust, d.fingerprint, false, true, d.id != 0);
            const auto state = pq->status(peer);
            if (!state.isEmpty())
                info = tr("PQ-OMEMO devices · %1 — %2").arg(peer, state);
        }
    }
#endif
    status->setText(info);
    status->setVisible(!info.isEmpty());
    if (!keys->currentItem() && selected.isEmpty() && hasDevices())
        keys->setCurrentItem(keys->topLevelItem(0));
    if (hasDevices() && !columnsFitted) {
        keys->fitInitialColumns();
        keys->setColumnWidth(Fingerprint,
                             qMin(keys->columnWidth(Fingerprint), fontMetrics().horizontalAdvance(QString(44, '0'))));
        columnsFitted = true;
    }
    updateActions();
    emit rowsChanged();
}

void OmemoDeviceView::updateActions()
{
    const auto *row       = keys->currentItem();
    const bool  local     = row && row->data(0, Local).toBool();
    bool        canDecide = row && !local;
#ifdef PSI_ENABLE_PQOMEMO
    if (canDecide && row->data(0, IsPq).toBool()) {
        auto *pq  = account ? account->encryptionController()->pqOmemo() : nullptr;
        canDecide = pq && !pq->refreshing(peer);
    }
#endif
    trust->setEnabled(canDecide && (!row->data(0, IsPq).toBool() || !row->data(0, Verified).toBool()));
    distrust->setEnabled(canDecide && (!row->data(0, IsPq).toBool() || row->data(0, Verified).toBool()));
    rename->setEnabled(row != nullptr);
    rename->setText(local ? tr("Rename device…") : tr("Local name…"));
    copy->setEnabled(row != nullptr);
    copyLegacy->setVisible(row && !row->data(0, LegacyFingerprint).toString().isEmpty());
    detail->setText(row ? row->text(Fingerprint) : QString());
}

void OmemoDeviceView::setTrust(bool trusted)
{
    const auto *row = keys->currentItem();
    if (!account || !row || row->data(0, Local).toBool())
        return;
    const auto key        = row->data(0, Identity).toByteArray();
    auto      *controller = account->encryptionController();
    bool       ok         = false;
    if (row->data(0, IsPq).toBool()) {
#ifdef PSI_ENABLE_PQOMEMO
        if (auto *pq = controller->pqOmemo())
            ok = pq->setVerified(peer, row->text(Id).toUInt(), key, trusted);
#endif
    } else if (auto *omemo = controller->omemoEncryption()) {
        ok = omemo->setTrustLevel(peer, key,
                                  trusted ? EncryptionTrustLevel::ManuallyTrusted : EncryptionTrustLevel::Distrusted);
    }
    if (!ok)
        QMessageBox::warning(this, tr("OMEMO"), tr("Could not save the trust decision."));
}

void OmemoDeviceView::editName()
{
    const auto *row = keys->currentItem();
    if (!account || !row)
        return;
    const bool local    = row->data(0, Local).toBool();
    const bool pq       = row->data(0, IsPq).toBool();
    const auto alias    = row->data(0, AliasKey).toString();
    const auto target   = peer;
    const auto owner    = account->jid().bare();
    auto      *settings = account->contactSettings();
    const auto previous
        = local ? row->data(0, PublishedName).toString() : settings->value("omemo-alias", alias, target).toString();
    QPointer<OmemoDeviceView> guard(this);
    bool                      accepted = false;
    const auto                name
        = QInputDialog::getText(this, tr("Device name"),
                                local ? tr("Published name for %1 (up to 52 characters):").arg(row->text(Profile))
                                      : tr("Local name for device %1 (leave empty to clear):").arg(row->text(Id)),
                                QLineEdit::Normal, previous, &accepted)
              .trimmed();
    if (!guard || !account || account->jid().bare() != owner || !accepted || name == previous)
        return;
    if (name.toUcs4().size() > 52) {
        QMessageBox::warning(this, tr("Device name"), tr("Use at most 52 characters."));
        return;
    }
    if (!local) {
        if (!settings->set("omemo-alias", alias, target, name.isEmpty() ? QVariant() : QVariant(name),
                           ContactSettings::Lifetime::Persistent))
            QMessageBox::warning(this, tr("Device name"), tr("Could not save the local name."));
        return;
    }
    auto *controller = account->encryptionController();
    if (pq) {
#ifdef PSI_ENABLE_PQOMEMO
        if (!controller->pqOmemo() || !controller->pqOmemo()->rename(name))
            QMessageBox::warning(this, tr("Device name"), tr("Could not save the device name."));
#endif
    } else {
        controller->setUpOmemo(name.isEmpty() ? QStringLiteral("") : name);
    }
    rebuild();
}

void OmemoDeviceView::load()
{
    if (!account || !account->isAvailable()) {
        rebuild();
        return;
    }
    auto *controller = account->encryptionController();
    if (auto *omemo = controller->omemoEncryption(); omemo && omemo->isReady()) {
        auto *job = omemo->refreshDevices(peer, true);
        if (job->isFinished())
            job->deleteLater();
        else
            connect(job, &EncryptionJob::finished, job, &QObject::deleteLater);
    }
#ifdef PSI_ENABLE_PQOMEMO
    if (auto *pq = controller->pqOmemo(); pq && pq->enabled())
        pq->refresh(peer);
#endif
    rebuild();
}

void OmemoDeviceView::showDialog(PsiAccount *account, const Jid &jid, QWidget *parent)
{
    auto *dialog = new QDialog(parent);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setObjectName("omemoDeviceList");
    dialog->setWindowTitle(tr("OMEMO devices — %1").arg(account->jid().bare()));
    auto *layout  = new QVBoxLayout(dialog);
    auto *address = new QComboBox(dialog);
    address->setEditable(true);
    address->addItem(account->jid().bare());
    auto *controller = account->encryptionController();
    if (auto *omemo = controller->omemoEncryption())
        for (const auto &d : omemo->devices())
            if (address->findText(d.owner.bare()) < 0)
                address->addItem(d.owner.bare());
#ifdef PSI_ENABLE_PQOMEMO
    if (auto *pq = controller->pqOmemo())
        for (const auto &contact : pq->contacts())
            if (address->findText(contact) < 0)
                address->addItem(contact);
#endif
    address->setEditText(jid.bare());
    auto *row = new QHBoxLayout;
    row->addWidget(address, 1);
    auto *reload = new QPushButton(tr("Load devices"), dialog);
    row->addWidget(reload);
    layout->addLayout(row);
    auto *view = new OmemoDeviceView(account, jid, dialog, true);
    layout->addWidget(view, 1);
    connect(reload, &QPushButton::clicked, dialog, [view, address] {
        const Jid target(address->currentText().trimmed());
        if (!target.isValid() || target.node().isEmpty() || !target.resource().isEmpty()) {
            QMessageBox::warning(view, tr("OMEMO"), tr("Enter an address like user@example.org."));
            return;
        }
        view->peer = target.bare();
        address->setEditText(view->peer);
        view->setEnabled(true);
        view->load();
    });
    connect(address, &QComboBox::editTextChanged, view,
            [view](const QString &text) { view->setEnabled(text.trimmed() == view->peer); });
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, dialog);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(account, &QObject::destroyed, dialog, &QDialog::close);
    layout->addWidget(buttons);
    view->load();
    view->keys->fitDialog(parent);
    dialog->show();
}
#endif
