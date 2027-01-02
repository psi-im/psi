// SPDX-License-Identifier: GPL-2.0-or-later
#include "psipqomemo.h"
#include "applicationinfo.h"
#include "contactsettings.h"
#include "psiaccount.h"
#include "psiencryptioncontroller.h"
#include <QMessageBox>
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

}

PsiPqOmemo::PsiPqOmemo(PsiEncryptionController *c, PsiAccount *a, Client *xmpp, const QString &path,
                       const QString &id) : controller(c), account(a), client(xmpp), directory(path), accountId(id)
{
    // PsiAccount assigns its JID after constructing the encryption controller.
    connect(account, &PsiAccount::updatedAccount, this, &PsiPqOmemo::restore);
    rotation.setInterval(24 * 60 * 60 * 1000);
    connect(&rotation, &QTimer::timeout, this, [this] { synchronize(Mode::Check); });
    progressTimer.setInterval(1000);
    connect(&progressTimer, &QTimer::timeout, this, &PsiPqOmemo::publicationChanged);
    auto *manager = client->pubSubManager();
    connect(manager, &PubSubManager::itemPublished, this,
            [this](const Jid &jid, const QString &node, const PubSubItem &item) {
                if (item.id() == "current")
                    deviceEvent(jid, node, item.payload());
            });
    const auto removed = [this](const Jid &jid, const QString &node, const QString &id) {
        if (!vault || !jid.resource().isEmpty())
            return;
        if (node == PqOmemoEncryption::bundlesNode() && jid.bare() == owner
            && (id.isEmpty() || id == QString::number(vault->method()->deviceId()))) {
            published = false;
            synchronize(Mode::Force);
        } else if (node == PqOmemoEncryption::devicesNode() && (id.isEmpty() || id == "current")) {
            if (jid.bare() == owner)
                synchronize(Mode::Check);
            else
                deviceEvent(jid, node, { });
        }
    };
    connect(manager, &PubSubManager::itemRetracted, this, removed);
    const auto cleared = [removed](const Jid &jid, const QString &node) { removed(jid, node, { }); };
    connect(manager, &PubSubManager::nodeDeleted, this, cleared);
    connect(manager, &PubSubManager::nodePurged, this, cleared);
    connect(client, &Client::disconnected, this, [this] {
        ready.clear();
        queued.reset();
        ownList = pendingEvent = { };
        progressTimer.stop();
        published   = false;
        publication = tr("Disconnected");
        emit devicesChanged();
    });
}

PsiPqOmemo::~PsiPqOmemo() { closeVault(); }

bool PsiPqOmemo::openVault(std::unique_ptr<PqOmemoVault> storage, bool create)
{
    owner = account->jid().bare();
    if (owner.isEmpty())
        return false;
    if (!storage->open(create))
        return false;
    vault = std::move(storage);
    if (!client->encryptionManager()->registerMethod(vault->method())) {
        vault.reset();
        return false;
    }
    rotation.start();
    return true;
}

void PsiPqOmemo::restore()
{
    if (vault && owner != account->jid().bare())
        closeVault();
    if (vault || account->jid().bare().isEmpty())
        return;
    auto storage = std::make_unique<PqOmemoVault>(directory, accountId, account->jid());
    if (storage->exists() && !openVault(std::move(storage), false))
        qWarning("Could not load the PQ-OMEMO device from the profile");
}

void PsiPqOmemo::closeVault()
{
    rotation.stop();
    if (vault) {
        client->encryptionManager()->unregisterMethod(vault->method());
        vault.reset();
    }
    publishing = published = false;
    queued.reset();
    ownList = pendingEvent = { };
    progressTimer.stop();
    pending.clear();
    again.clear();
    ready.clear();
    fingerprints.clear();
    labels.clear();
    errors.clear();
    publication.clear();
}

void PsiPqOmemo::online()
{
    restore();
    if (!vault)
        return;
    if (client->jid().bare() != owner || account->jid().bare() != owner) {
        closeVault();
        return;
    }
    published = false;
    publication.clear();
    ready.clear();
    synchronize(Mode::Check);
    for (const auto &peer : vault->contacts())
        if (peer != owner)
            refresh(peer);
}

void PsiPqOmemo::publish() { synchronize(Mode::Force); }

QString PsiPqOmemo::publicationStatus() const
{
    if (!progressTimer.isActive())
        return publication;
    return tr("%1 · waiting for server %2 s").arg(publication).arg(stageTime.elapsed() / 1000);
}

void PsiPqOmemo::synchronize(Mode mode)
{
    if (!vault || !client->isActive() || client->jid().bare() != owner)
        return;
    if (publishing) {
        // A manual repair takes precedence. Check also covers a queued rename.
        if (!queued || mode == Mode::Force || (mode == Mode::Check && *queued == Mode::Rename))
            queued = mode;
        return;
    }
    publication.clear();
    publishing   = true;
    pendingEvent = { };
    PqOmemoEncryption::Publication options;
    options.mode  = mode == Mode::Rename && !published ? Mode::Check : mode;
    options.label = ownName();
    if (options.label.isEmpty())
        options.label = QStringLiteral("");
    options.receipt  = account->contactSettings()->value("pqomemo", "bundle-receipt", owner).toByteArray();
    options.progress = [this](PqOmemoEncryption::PublicationStage stage) {
        using Stage = PqOmemoEncryption::PublicationStage;
        switch (stage) {
        case Stage::CheckBundle:
            publication = tr("Checking PQ-OMEMO keys");
            break;
        case Stage::PublishBundle:
            publication = tr("Publishing PQ-OMEMO keys");
            break;
        case Stage::ReadDevices:
            publication = tr("Reading the device list");
            break;
        case Stage::PublishDevices:
            publication = tr("Updating the device list");
            break;
        }
        stageTime.start();
        progressTimer.start();
        emit publicationChanged();
    };
    emit devicesChanged();
    observe(vault->method()->synchronize(client, options), [this, mode = options.mode](EncryptionJob *job) {
        progressTimer.stop();
        publishing  = false;
        published   = job->success() && client->isActive();
        if (!client->isActive())
            publication = tr("Disconnected");
        else if (published)
            publication = tr("Public keys up to date");
        else {
            const auto stage = publication.isEmpty() ? tr("Preparing PQ-OMEMO keys") : publication;
            const auto reason = job->errorString().isEmpty() ? tr("No error details available.") : job->errorString();
            publication = tr("%1 failed. %2").arg(stage, reason);
        }
        const bool onlyName = published && mode == Mode::Rename && ready.contains(owner)
            && PqOmemoEncryption::sameDeviceList(ownList, job->stanza(), vault->method()->deviceId());
        if (published) {
            account->contactSettings()->set("pqomemo", "bundle-receipt", owner,
                                            job->metadata().details.value("bundleReceipt"),
                                            ContactSettings::Lifetime::Persistent);
            ownList = job->stanza();
        }
        if (queued && client->isActive()) {
            const auto next = *queued;
            queued.reset();
            synchronize(next);
        } else if (published) {
            const bool newer = !pendingEvent.isNull() && !PqOmemoEncryption::sameDeviceList(ownList, pendingEvent);
            pendingEvent     = { };
            if (newer || !onlyName)
                refreshList(owner, newer ? QDomElement() : ownList);
        }
        emit devicesChanged();
    });
}

void PsiPqOmemo::decrypted(EncryptionJob *job)
{
    if (!job || !vault)
        return;
    auto done = [this, job] {
        if (job->success() && job->metadata().details.value("bundleChanged").toBool())
            QTimer::singleShot(0, vault->method(), [this] { synchronize(Mode::Check); });
    };
    if (job->isFinished())
        done();
    else
        connect(job, &EncryptionJob::finished, vault->method(), done);
}

void PsiPqOmemo::deviceEvent(const Jid &jid, const QString &node, const QDomElement &payload)
{
    if (!vault || node != PqOmemoEncryption::devicesNode() || !jid.resource().isEmpty())
        return;
    if (jid.bare() == owner) {
        if (publishing) {
            if (!PqOmemoEncryption::sameDeviceList(ownList, payload, vault->method()->deviceId()))
                ready.remove(owner);
            pendingEvent = payload;
            return;
        }
        if (PqOmemoEncryption::sameDeviceList(ownList, payload))
            return;
    } else if (!vault->contacts().contains(jid.bare()) && !fingerprints.contains(jid.bare())
               && !pending.contains(jid.bare())) {
        return;
    }
    refresh(jid.bare());
}

bool PsiPqOmemo::prepareReview(const QString &peer)
{
    if (!vault || !client->isActive() || owner != account->jid().bare() || (!published && !publishing))
        return false;
    // A first conversation has no saved pins and is not discovered at login.
    if (!pending.contains(peer) && !ready.contains(peer) && !fingerprints.contains(peer)
        && !(peer == owner && publishing))
        refresh(peer);
    return true;
}

bool PsiPqOmemo::reviewPending(const QString &peer) const
{
    return publishing || pending.contains(owner) || pending.contains(peer);
}

bool PsiPqOmemo::approveReviewed(const PqOmemoVault::DeviceKeys &reviewed)
{
    if (!vault || !published || publishing || !client->isActive() || owner != account->jid().bare())
        return false;
    for (const auto &peer : reviewed.keys())
        if (pending.contains(peer))
            return false;
    if (!vault->approveReviewed(reviewed, fingerprints))
        return false;
    for (const auto &peer : reviewed.keys())
        refresh(peer);
    return true;
}

void PsiPqOmemo::refresh(const Jid &jid) { refreshList(jid, { }); }

void PsiPqOmemo::refreshList(const Jid &jid, const QDomElement &snapshot)
{
    if (!vault)
        return;
    const auto peer = jid.bare();
    if (peer == owner && publishing)
        return;
    ready.remove(peer);
    if (!client->isActive())
        return;
    if (pending.contains(peer)) {
        again.insert(peer);
        return;
    }
    pending.insert(peer);
    errors.remove(peer);
    emit devicesChanged();
    if (peer == owner && snapshot.isNull())
        ownList = { };
    auto *request = snapshot.isNull() ? vault->method()->refresh(client, peer)
                                      : vault->method()->refreshOwnDevices(client, snapshot);
    observe(request, [this, peer](EncryptionJob *job) {
        pending.remove(peer);
        if (again.remove(peer)) {
            refresh(peer);
            return;
        }
        fingerprints.remove(peer);
        labels.remove(peer);
        if (job->success() || job->error() == EncryptionJob::Error::UntrustedIdentity) {
            fingerprints[peer] = job->metadata().details.value("fingerprints").toMap();
            labels[peer]       = job->metadata().details.value("labels").toMap();
        }
        if (job->success()) {
            if (peer == owner)
                ownList = job->stanza();
            ready.insert(peer);
        } else if (job->error() == EncryptionJob::Error::UntrustedIdentity) {
            QStringList ids;
            for (const auto &device : devices(peer)) {
                if (device.id && device.trust != EncryptionTrustLevel::Authenticated)
                    ids << QString::number(device.id);
            }
            errors[peer] = ids.isEmpty() ? tr("Verify all device fingerprints before sending.")
                                         : tr("Unverified PQ-OMEMO device IDs for %1: %2. Compare the fingerprints "
                                              "in Devices and fingerprints before choosing Trust.")
                                               .arg(peer, ids.join(", "));
        } else if (job->error() == EncryptionJob::Error::AuthenticationFailed) {
            errors[peer] = tr("Could not authenticate the PQ-OMEMO bundle for %1.").arg(peer);
        } else if (job->error() == EncryptionJob::Error::StorageError) {
            errors[peer] = tr("Could not save PQ-OMEMO session data for %1.").arg(peer);
        } else {
            errors[peer] = tr("Cannot load PQ-OMEMO devices for %1. %2").arg(peer, job->errorString());
        }
        emit devicesChanged();
        emit controller->peerAvailabilityChanged(peer);
    });
}

QString PsiPqOmemo::sendError(const Jid &jid) const
{
    if (!vault || owner != account->jid().bare())
        return tr("Set up PQ-OMEMO under Security → Devices and fingerprints.");
    if (!client->isActive())
        return tr("Connect this account before sending with PQ-OMEMO.");
    if (!published) {
        if (publishing)
            return tr("PQ-OMEMO is not ready yet. %1").arg(publicationStatus());
        if (publication.isEmpty())
            return tr("Waiting for PQ-OMEMO setup to start. Try again after account discovery.");
        return tr("%1 Open Devices and fingerprints to retry PQ-OMEMO publication.").arg(publication);
    }
    if (!ready.contains(owner)) {
        if (pending.contains(owner))
            return tr("Checking your other PQ-OMEMO devices. Try again when the check finishes.");
        return tr("Check your own PQ-OMEMO devices in Devices and fingerprints. %1").arg(errors.value(owner)).trimmed();
    }
    const auto peer = jid.bare();
    if (pending.contains(peer))
        return tr("Checking the contact’s PQ-OMEMO devices. Try again when the check finishes.");
    if (!ready.contains(peer)) {
        if (errors.contains(peer))
            return errors.value(peer);
        return tr("Open Devices and fingerprints to load PQ-OMEMO devices for %1.").arg(peer);
    }
    if (fingerprints.value(peer).isEmpty())
        return tr("No other PQ-OMEMO devices were found for %1.").arg(peer);
    if (vault->method()->availability(jid) != EncryptionMethod::Availability::Available)
        return tr("PQ-OMEMO is unavailable for %1. Reload the device list in Devices and fingerprints.").arg(peer);
    return { };
}

void PsiPqOmemo::enable(QWidget *parent)
{
    restore();
    if (!vault) {
        const auto jid     = account->jid().bare();
        const auto title   = tr("Experimental PQ-OMEMO — %1").arg(jid);
        auto       storage = std::make_unique<PqOmemoVault>(directory, accountId, jid);
        const bool create  = !storage->exists();
        if (create) {
            QPointer<PsiPqOmemo> guard(this);
            const auto           answer
                = QMessageBox::question(parent, title,
                                        tr("Create a PQ-OMEMO device and publish its public keys when online? "
                                           "Private keys are stored in your Psi profile without a separate password."),
                                        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
            if (!guard || answer != QMessageBox::Yes || vault || account->jid().bare() != jid)
                return;
        }
        if (!openVault(std::move(storage), create)) {
            QMessageBox::warning(parent, title,
                                 tr("Could not open the PQ-OMEMO device. Check the profile file permissions "
                                    "and whether another instance is using it."));
            return;
        }
        if (account->isAvailable())
            online();
    }

    emit devicesChanged();
}

QString PsiPqOmemo::ownName() const
{
    const auto name = account->contactSettings()->value("pqomemo", "device-name", owner);
    return name.isValid() ? name.toString() : ApplicationInfo::name();
}

bool PsiPqOmemo::rename(const QString &name)
{
    if (!vault || !PqOmemoEncryption::isValidDeviceLabel(name)
        || !account->contactSettings()->set("pqomemo", "device-name", owner, name,
                                            ContactSettings::Lifetime::Persistent))
        return false;
    synchronize(Mode::Rename);
    emit devicesChanged();
    return true;
}

PsiPqOmemo::Device PsiPqOmemo::localDevice() const
{
    Q_ASSERT(vault);
    return { vault->method()->deviceId(), ownName(), vault->method()->fingerprint(),
             EncryptionTrustLevel::Authenticated };
}

QList<PsiPqOmemo::Device> PsiPqOmemo::devices(const QString &peer) const
{
    QList<Device> result;
    if (!vault)
        return result;
    const auto prints  = fingerprints.value(peer);
    auto       missing = vault->verifiedKeys(peer);
    for (auto it = prints.cbegin(); it != prints.cend(); ++it) {
        const auto key = it.value().toByteArray();
        missing.removeAll(key);
        result.append(Device { it.key().toUInt(), labels.value(peer).value(it.key()).toString(), key,
                               vault->trustLevel(vault->method()->id(), peer, key) });
    }
    // A removed device must still be revocable, even after a key change.
    if (fingerprints.contains(peer))
        for (const auto &key : missing)
            result.append(Device { 0, { }, key, EncryptionTrustLevel::Authenticated });
    return result;
}

bool PsiPqOmemo::setVerified(const QString &peer, quint32 id, const QByteArray &key, bool verified)
{
    if (!vault || pending.contains(peer) || key.size() != 64
        || (id ? fingerprints.value(peer).value(QString::number(id)).toByteArray() != key : verified))
        return false;
    const auto method = vault->method()->id();
    if (verified ? !vault->setTrustLevel(method, peer, key, EncryptionTrustLevel::Authenticated)
                 : !vault->removeTrust(method, peer, key))
        return false;
    refresh(peer);
    emit devicesChanged();
    return true;
}

QString PsiPqOmemo::status(const QString &peer) const
{
    if (!client->isActive())
        return tr("Connect to publish and check devices.");
    if (pending.contains(peer))
        return tr("Loading…");
    if (ready.contains(peer))
        return fingerprints.value(peer).isEmpty() ? tr("No other devices found") : tr("Devices verified");
    return errors.value(peer);
}
