// SPDX-License-Identifier: GPL-2.0-or-later
#include "pqomemovault.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#ifdef Q_OS_UNIX
#include <sys/stat.h>
#include <unistd.h>
#endif

using namespace XMPP;
namespace {
constexpr int    MaxSize = 128 * 1024 * 1024;
const QByteArray Magic("PSIPQ02");
const auto       PrivatePermissions = QFile::ReadOwner | QFile::WriteOwner;

// Detect accidental corruption and files copied between accounts.
QByteArray checksum(const QByteArray &binding, const QByteArray &payload)
{
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(binding);
    hash.addData(payload);
    return hash.result();
}
}

PqOmemoVault::PqOmemoVault(const QString &directory, const QString &accountId, const Jid &jid) :
    owner(jid.bare()), binding(accountId.toUtf8() + '\0' + owner.bare().toUtf8()),
    path(QDir(directory).filePath(
        "pqomemo-" + QString::fromLatin1(QCryptographicHash::hash(binding, QCryptographicHash::Sha256).toHex()))),
    lock(path + ".lock")
{
    lock.setStaleLockTime(0);
}

bool PqOmemoVault::exists() const { return QFileInfo::exists(path); }

bool PqOmemoVault::open(bool create)
{
    if (lock.isLocked() || !lock.tryLock() || create == exists() || QFileInfo(path).isSymLink())
        return false;
    if (!create) {
        QFile file(path);
        if (!QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly) || file.size() > MaxSize)
            return false;
#ifdef Q_OS_UNIX
        struct stat st { };
        if (::fstat(file.handle(), &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != ::geteuid()
            || (st.st_mode & (S_IRWXG | S_IRWXO)) != 0)
            return false;
#endif
        const auto digestSize = QCryptographicHash::hashLength(QCryptographicHash::Sha256);
        if (file.read(Magic.size()) != Magic)
            return false;
        const auto digest  = file.read(digestSize);
        const auto payload = file.readAll();
        if (file.error() != QFile::NoError || digest != checksum(binding, payload))
            return false;
        QDataStream in(payload);
        in.setVersion(QDataStream::Qt_5_15);
        in >> snapshot >> pins;
        if (in.status() != QDataStream::Ok || !in.atEnd() || snapshot.isEmpty())
            return false;
    }
    auto m = std::make_unique<PqOmemoEncryption>(owner, *this, [this](const QByteArray &s) { return save(s); });
    if (!m->setup(snapshot))
        return false;
    engine = std::move(m);
    return true;
}

bool PqOmemoVault::save(const QByteArray &state)
{
    QByteArray  payload;
    QDataStream out(&payload, QIODevice::WriteOnly);
    out.setVersion(QDataStream::Qt_5_15);
    out << state << pins;
    const auto digest = checksum(binding, payload);
    if (state.isEmpty() || out.status() != QDataStream::Ok || payload.size() > MaxSize - Magic.size() - digest.size())
        return false;
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || !file.setPermissions(PrivatePermissions)
        || file.write(Magic) != Magic.size() || file.write(digest) != digest.size()
        || file.write(payload) != payload.size() || !file.commit())
        return false;
    snapshot = state;
    return true;
}

EncryptionTrustLevel PqOmemoVault::trustLevel(const QString &method, const Jid &jid, const QByteArray &id) const
{
    return method == PqOmemoEncryption::namespaceUri() && pins.value(jid.bare()).contains(id)
        ? EncryptionTrustLevel::Authenticated
        : EncryptionTrustLevel::Undecided;
}

// Commit all checked identities together, including the user's other devices.
// A refreshed or reassigned ID must never inherit a stale checkbox.
bool PqOmemoVault::approveReviewed(const DeviceKeys &reviewed, const QMap<QString, QVariantMap> &current)
{
    if (!engine || reviewed.isEmpty())
        return false;
    auto next = pins;
    for (auto peer = reviewed.cbegin(); peer != reviewed.cend(); ++peer) {
        const Jid jid(peer.key());
        if (!jid.isValid() || jid.bare() != peer.key() || peer->isEmpty())
            return false;
        const auto devices = current.value(peer.key());
        auto &keys = next[peer.key()];
        for (auto it = peer->cbegin(); it != peer->cend(); ++it) {
            if (!it.key() || it.value().size() != 64
                || devices.value(QString::number(it.key())).toByteArray() != it.value())
                return false;
            if (!keys.contains(it.value()))
                keys.append(it.value());
        }
    }
    pins.swap(next);
    if (save(snapshot))
        return true;
    pins.swap(next);
    return false;
}

bool PqOmemoVault::approve(const Jid &jid, const QList<QByteArray> &keys)
{
    if (!engine || !jid.isValid())
        return false;
    for (const auto &keyId : keys)
        if (keyId.size() != 64)
            return false;
    const auto previous = pins;
    if (keys.isEmpty())
        pins.remove(jid.bare());
    else
        pins.insert(jid.bare(), keys);
    if (save(snapshot))
        return true;
    pins = previous;
    return false;
}

bool PqOmemoVault::setTrustLevel(const QString &method, const Jid &jid, const QByteArray &id,
                                 EncryptionTrustLevel level)
{
    if (method != PqOmemoEncryption::namespaceUri() || level != EncryptionTrustLevel::Authenticated)
        return false;
    auto keys = pins.value(jid.bare());
    if (!keys.contains(id))
        keys.append(id);
    return approve(jid, keys);
}

bool PqOmemoVault::removeTrust(const QString &method, const Jid &jid, const QByteArray &id)
{
    auto keys = pins.value(jid.bare());
    return method == PqOmemoEncryption::namespaceUri() && keys.removeAll(id) && approve(jid, keys);
}
