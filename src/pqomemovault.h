// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QLockFile>
#include <QMap>
#include <QStringList>
#include <iris/xmpp_pqomemo.h>

class PqOmemoVault final : public XMPP::EncryptionTrustStorage {
public:
    PqOmemoVault(const QString &directory, const QString &accountId, const XMPP::Jid &owner);
    bool                       exists() const;
    bool                       open(bool create);
    XMPP::PqOmemoEncryption   *method() const { return engine.get(); }
    QStringList                contacts() const { return pins.keys(); }
    QList<QByteArray>          verifiedKeys(const QString &peer) const { return pins.value(peer); }
    using DeviceKeys = QMap<QString, QMap<quint32, QByteArray>>;
    bool approveReviewed(const DeviceKeys &reviewed, const QMap<QString, QVariantMap> &current);
    bool                       approve(const XMPP::Jid &jid, const QList<QByteArray> &keys);
    XMPP::EncryptionTrustLevel trustLevel(const QString &, const XMPP::Jid &, const QByteArray &) const override;
    bool setTrustLevel(const QString &, const XMPP::Jid &, const QByteArray &, XMPP::EncryptionTrustLevel) override;
    bool removeTrust(const QString &, const XMPP::Jid &, const QByteArray &) override;

private:
    bool                                     save(const QByteArray &state);
    XMPP::Jid                                owner;
    QByteArray                               binding, snapshot;
    QString                                  path;
    QLockFile                                lock;
    QMap<QString, QList<QByteArray>>         pins;
    std::unique_ptr<XMPP::PqOmemoEncryption> engine;
};
