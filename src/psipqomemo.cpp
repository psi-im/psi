// SPDX-License-Identifier: GPL-2.0-or-later
#include "psipqomemo.h"
#include "psiaccount.h"
#include "psiencryptioncontroller.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>
#include <iris/xmpp_client.h>
#include <iris/xmpp_pubsub.h>

using namespace XMPP;
namespace {
template <typename F> void observe(EncryptionJob *job, F callback)
{
    auto done = [job, callback] {
        job->deleteLater();
        callback(job);
    };
    if (job->isFinished())
        done();
    else
        QObject::connect(job, &EncryptionJob::finished, job, done);
}

QString displayKey(const QByteArray &key)
{
    auto hex = QString::fromLatin1(key.toHex().toUpper());
    for (int i = hex.size() - 8; i > 0; i -= 8)
        hex.insert(i, ' ');
    return hex;
}

QLabel *label(QVBoxLayout *layout, const QString &text, const QString &name = { })
{
    auto *l = new QLabel(text);
    l->setTextFormat(Qt::PlainText);
    l->setWordWrap(true);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    l->setObjectName(name);
    layout->addWidget(l);
    return l;
}
}

PsiPqOmemo::PsiPqOmemo(PsiEncryptionController *c, PsiAccount *a, Client *xmpp, const QString &path,
                       const QString &id) : controller(c), account(a), client(xmpp), directory(path), accountId(id)
{
    rotation.setInterval(24 * 60 * 60 * 1000);
    connect(&rotation, &QTimer::timeout, this, &PsiPqOmemo::publish);
    auto *manager = client->pubSubManager();
    connect(manager, &PubSubManager::itemPublished, this, &PsiPqOmemo::deviceEvent);
    connect(manager, &PubSubManager::itemRetracted, this, &PsiPqOmemo::deviceEvent);
    connect(manager, &PubSubManager::nodeDeleted, this, &PsiPqOmemo::deviceEvent);
    connect(manager, &PubSubManager::nodePurged, this, &PsiPqOmemo::deviceEvent);
    connect(client, &Client::disconnected, this, [this] {
        ready.clear();
        published   = false;
        publication = tr("Disconnected");
        updatePanel();
    });
}

PsiPqOmemo::~PsiPqOmemo() { closeVault(); }

void PsiPqOmemo::closeVault()
{
    rotation.stop();
    delete panel.data();
    if (vault) {
        client->encryptionManager()->unregisterMethod(vault->method());
        vault.reset();
    }
    publishing = republish = published = false;
    pending.clear();
    again.clear();
    ready.clear();
    fingerprints.clear();
    errors.clear();
    publication.clear();
}

void PsiPqOmemo::online()
{
    if (!vault)
        return;
    if (client->jid().bare() != owner || account->jid().bare() != owner) {
        closeVault();
        return;
    }
    published = false;
    ready.clear();
    publish();
    for (const auto &peer : vault->contacts())
        if (peer != owner)
            refresh(peer);
}

void PsiPqOmemo::publish()
{
    if (!vault || !client->isActive())
        return;
    if (publishing) {
        republish = true;
        return;
    }
    publishing  = true;
    publication = tr("Publishing public keys…");
    updatePanel();
    observe(vault->method()->publish(client), [this](EncryptionJob *job) {
        publishing  = false;
        published   = job->success();
        publication = published ? tr("Public keys published") : tr("Publication failed. %1").arg(job->errorString());
        if (published)
            refresh(owner);
        if (republish) {
            republish = false;
            publish();
        }
        updatePanel();
    });
}

void PsiPqOmemo::decrypted(EncryptionJob *job)
{
    if (!job || !vault)
        return;
    auto done = [this, job] {
        if (job->success() && job->metadata().details.value("bundleChanged").toBool())
            QTimer::singleShot(0, vault->method(), [this] { publish(); });
    };
    if (job->isFinished())
        done();
    else
        connect(job, &EncryptionJob::finished, vault->method(), done);
}

void PsiPqOmemo::deviceEvent(const Jid &jid, const QString &node)
{
    if (vault && node == PqOmemoEncryption::devicesNode()
        && (jid.bare() == owner || vault->contacts().contains(jid.bare()) || (panel && jid.bare() == selected)))
        refresh(jid.bare());
}

void PsiPqOmemo::refresh(const Jid &jid)
{
    const auto peer = jid.bare();
    ready.remove(peer);
    if (!client->isActive())
        return;
    if (pending.contains(peer)) {
        again.insert(peer);
        return;
    }
    pending.insert(peer);
    fingerprints.remove(peer);
    errors.remove(peer);
    updatePanel();
    observe(vault->method()->refresh(client, peer), [this, peer](EncryptionJob *job) {
        pending.remove(peer);
        if (again.remove(peer)) {
            refresh(peer);
            return;
        }
        if (job->success() || job->error() == EncryptionJob::Error::UntrustedIdentity)
            fingerprints[peer] = job->metadata().details.value("fingerprints").toMap();
        if (job->success())
            ready.insert(peer);
        else if (job->error() == EncryptionJob::Error::UntrustedIdentity)
            errors[peer] = tr("Verify all device fingerprints before sending.");
        else
            errors[peer] = tr("Cannot load devices. %1").arg(job->errorString());
        updatePanel();
        emit controller->peerAvailabilityChanged(peer);
    });
}

QString PsiPqOmemo::sendError(const Jid &jid) const
{
    if (!vault || owner != account->jid().bare() || !published)
        return tr("Unlock PQ-OMEMO and publish your device in Security settings.");
    if (!ready.contains(owner))
        return tr("Check your other devices in PQ-OMEMO settings.");
    if (!ready.contains(jid.bare()) || vault->method()->availability(jid) != EncryptionMethod::Availability::Available)
        return tr("Open PQ-OMEMO devices and verify the contact's fingerprints.");
    return { };
}

void PsiPqOmemo::manage(QWidget *parent, const Jid &peer)
{
    if (vault && owner != account->jid().bare())
        closeVault();
    if (panel) {
        if (peer.isValid() && selected != peer.bare()) {
            selected = peer.bare();
            panel->findChild<QComboBox *>()->setEditText(selected);
            refresh(selected);
            updatePanel();
        }
        panel->raise();
        panel->activateWindow();
        return;
    }
    if (!vault) {
        owner                        = account->jid().bare();
        auto                 storage = std::make_unique<PqOmemoVault>(directory, accountId, owner);
        const bool           create  = !storage->exists();
        const auto           title   = tr("Experimental PQ-OMEMO — %1").arg(owner);
        QPointer<PsiPqOmemo> guard(this);
        bool                 ok       = false;
        const auto           password = QInputDialog::getText(
            parent, title,
            create ? tr("Create a new device and publish its public keys when online? Enter a new passphrase. "
                        "You will need it after every restart. Lost passphrases cannot be recovered.")
                   : tr("Enter the passphrase to unlock this device and publish its public keys when online."),
            QLineEdit::Password, { }, &ok);
        if (!guard || !ok || password.isEmpty())
            return;
        if (create) {
            const auto confirmation
                = QInputDialog::getText(parent, title, tr("Repeat the new passphrase"), QLineEdit::Password, { }, &ok);
            if (!guard || !ok)
                return;
            if (confirmation != password) {
                QMessageBox::warning(parent, title, tr("Passphrases do not match."));
                return;
            }
        }
        if (vault || owner != account->jid().bare() || !storage->open(password.toUtf8(), create)) {
            QMessageBox::warning(parent, title,
                                 tr("Could not open the device. Check the passphrase, file permissions "
                                    "and whether another instance is using it."));
            return;
        }
        vault = std::move(storage);
        if (!client->encryptionManager()->registerMethod(vault->method())) {
            vault.reset();
            QMessageBox::warning(parent, title, tr("Could not register PQ-OMEMO."));
            return;
        }
        rotation.start();
        if (account->isAvailable())
            online();
    }

    panel = new QDialog(parent);
    panel->setAttribute(Qt::WA_DeleteOnClose);
    panel->setWindowTitle(tr("Experimental PQ-OMEMO — %1").arg(owner));
    panel->resize(580, 520);
    auto *layout = new QVBoxLayout(panel);
    label(layout, tr("This device · %1").arg(vault->method()->deviceId()));
    label(layout, displayKey(vault->method()->fingerprint()));
    label(layout, { }, "publication");
    auto *publishButton = new QPushButton(tr("Publish public keys"));
    publishButton->setObjectName("publishKeys");
    layout->addWidget(publishButton);
    connect(publishButton, &QPushButton::clicked, this, &PsiPqOmemo::publish);
    label(layout,
          tr("Enter a contact address or select your own address to check other devices. "
             "Compare each fingerprint over an independent, trusted channel before checking it."));
    auto *row     = new QHBoxLayout;
    auto *address = new QComboBox;
    address->setEditable(true);
    address->addItem(owner);
    for (const auto &jid : vault->contacts())
        if (jid != owner)
            address->addItem(jid);
    selected = peer.isValid() ? peer.bare() : owner;
    address->setEditText(selected);
    row->addWidget(address, 1);
    auto *load = new QPushButton(tr("Load devices"));
    load->setObjectName("loadDevices");
    load->setDefault(true);
    row->addWidget(load);
    layout->addLayout(row);
    connect(load, &QPushButton::clicked, this, [this, address] {
        Jid jid(address->currentText().trimmed());
        if (!jid.isValid() || jid.node().isEmpty() || !jid.resource().isEmpty()) {
            QMessageBox::warning(panel, tr("PQ-OMEMO"), tr("Enter an address like user@example.org."));
            return;
        }
        selected = jid.bare();
        refresh(jid);
        updatePanel();
    });
    label(layout, { }, "status");
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    layout->addWidget(scroll, 1);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    auto *lock    = buttons->addButton(tr("Lock device"), QDialogButtonBox::ActionRole);
    lock->setToolTip(tr("Stops encryption and decryption. Published keys remain on the server."));
    connect(lock, &QPushButton::clicked, this, &PsiPqOmemo::closeVault, Qt::QueuedConnection);
    connect(buttons, &QDialogButtonBox::rejected, panel, &QDialog::close);
    layout->addWidget(buttons);
    if (!pending.contains(selected) && (selected != owner || !publishing))
        refresh(selected);
    updatePanel();
    panel->show();
}

void PsiPqOmemo::updatePanel()
{
    if (!panel)
        return;
    panel->findChild<QPushButton *>("publishKeys")->setEnabled(client->isActive() && !publishing);
    panel->findChild<QPushButton *>("loadDevices")->setEnabled(client->isActive());
    panel->findChild<QLabel *>("publication")
        ->setText(client->isActive() ? publication : tr("Connect to publish and check devices."));
    auto      *status  = panel->findChild<QLabel *>("status");
    const auto devices = fingerprints.value(selected);
    auto       info    = errors.value(selected);
    if (pending.contains(selected))
        info = tr("Loading…");
    else if (ready.contains(selected))
        info = devices.isEmpty() ? tr("No other devices found") : tr("Devices verified");
    status->setText(selected + " — " + info);
    // An unrelated PEP update must not discard a partly reviewed checklist.
    auto *scroll = panel->findChild<QScrollArea *>();
    if (auto *current = scroll->widget()) {
        if (current->property("peer").toString() == selected && current->property("devices").toMap() == devices
            && current->property("loaded").toBool() == fingerprints.contains(selected))
            return;
    }
    auto *list = new QWidget;
    list->setProperty("peer", selected);
    list->setProperty("devices", devices);
    list->setProperty("loaded", fingerprints.contains(selected));
    auto              *layout = new QVBoxLayout(list);
    QList<QCheckBox *> checks;
    for (auto it = devices.begin(); it != devices.end(); ++it) {
        const auto key   = it.value().toByteArray();
        auto      *check = new QCheckBox(tr("Verified device %1").arg(it.key()));
        check->setChecked(vault->trustLevel(vault->method()->id(), selected, key)
                          == EncryptionTrustLevel::Authenticated);
        check->setProperty("fingerprint", key);
        checks << check;
        layout->addWidget(check);
        label(layout, displayKey(key));
    }
    if (fingerprints.contains(selected) && (!checks.isEmpty() || vault->contacts().contains(selected))) {
        auto *save = new QPushButton(checks.isEmpty() ? tr("Forget previously verified devices for %1").arg(selected)
                                                      : tr("Save verified devices for %1").arg(selected));
        layout->addWidget(save);
        save->setEnabled(!pending.contains(selected));
        connect(save, &QPushButton::clicked, this, [this, checks, jid = selected] {
            QList<QByteArray> keys;
            for (const auto *check : checks)
                if (check->isChecked())
                    keys << check->property("fingerprint").toByteArray();
            if (!vault->approve(jid, keys)) {
                QMessageBox::warning(panel, tr("PQ-OMEMO"), tr("Failed to save verified devices."));
                return;
            }
            refresh(jid);
        });
    }
    layout->addStretch();
    if (auto *old = scroll->takeWidget()) {
        old->hide();
        old->deleteLater();
    }
    scroll->setWidget(list);
}
