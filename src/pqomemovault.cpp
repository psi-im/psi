// SPDX-License-Identifier: GPL-2.0-or-later
#include "pqomemovault.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <openssl/evp.h>
#include <openssl/rand.h>

using namespace XMPP;
namespace {
constexpr int    Salt = 16, Nonce = 12, Tag = 16;
constexpr int    MaxSize = 128 * 1024 * 1024;
const QByteArray Magic("PSIPQ01");

unsigned char       *bytes(QByteArray &data) { return reinterpret_cast<unsigned char *>(data.data()); }
const unsigned char *bytes(const QByteArray &data) { return reinterpret_cast<const unsigned char *>(data.constData()); }

bool cipher(bool encrypt, const unsigned char *key, const QByteArray &nonce, const QByteArray &aad,
            const QByteArray &input, QByteArray &output, QByteArray &tag)
{
    std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)> ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    auto                                                            c = ctx.get();
    output.resize(input.size() + EVP_MAX_BLOCK_LENGTH);
    int len = 0, end = 0;
    if (!c || EVP_CipherInit_ex(c, EVP_aes_256_gcm(), nullptr, key, bytes(nonce), encrypt) != 1
        || EVP_CipherUpdate(c, nullptr, &len, bytes(aad), aad.size()) != 1
        || EVP_CipherUpdate(c, bytes(output), &len, bytes(input), input.size()) != 1
        || (!encrypt && EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_SET_TAG, Tag, tag.data()) != 1)
        || EVP_CipherFinal_ex(c, bytes(output) + len, &end) != 1
        || (encrypt && EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_GET_TAG, Tag, tag.data()) != 1))
        return false;
    output.resize(len + end);
    return true;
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

PqOmemoVault::~PqOmemoVault() { OPENSSL_cleanse(key, sizeof key); }
bool PqOmemoVault::exists() const { return QFile::exists(path); }

bool PqOmemoVault::open(const QByteArray &password, bool create)
{
    if (password.isEmpty() || lock.isLocked() || !lock.tryLock() || create == exists())
        return false;
    QByteArray data;
    if (create) {
        salt.resize(Salt);
        if (RAND_bytes(bytes(salt), Salt) != 1)
            return false;
    } else {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly) || file.size() > MaxSize)
            return false;
        data = file.readAll();
        if (!data.startsWith(Magic) || data.size() <= Magic.size() + Salt + Nonce + Tag)
            return false;
        salt = data.mid(Magic.size(), Salt);
    }
    if (PKCS5_PBKDF2_HMAC(password.constData(), password.size(), bytes(salt), Salt, 600000, EVP_sha256(), sizeof key,
                          key)
        != 1)
        return false;
    if (!create) {
        const auto nonce = data.mid(Magic.size() + Salt, Nonce);
        auto       tag   = data.right(Tag);
        QByteArray plain;
        if (!cipher(false, key, nonce, Magic + binding, data.mid(Magic.size() + Salt + Nonce).chopped(Tag), plain, tag))
            return false;
        QDataStream in(plain);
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
    QByteArray  plain, nonce(Nonce, 0), tag(Tag, 0), encrypted;
    QDataStream out(&plain, QIODevice::WriteOnly);
    out.setVersion(QDataStream::Qt_5_15);
    out << state << pins;
    if (state.isEmpty() || out.status() != QDataStream::Ok || plain.size() + Magic.size() + Salt + Nonce + Tag > MaxSize
        || RAND_bytes(bytes(nonce), Nonce) != 1 || !cipher(true, key, nonce, Magic + binding, plain, encrypted, tag))
        return false;
    const auto data = Magic + salt + nonce + encrypted + tag;
    QSaveFile  file(path);
    if (!file.open(QIODevice::WriteOnly) || !file.setPermissions(QFile::ReadOwner | QFile::WriteOwner)
        || file.write(data) != data.size() || !file.commit())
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
