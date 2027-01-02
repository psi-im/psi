// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "pqomemovault.h"
#include <QPointer>
#include <QSet>
#include <QTimer>

class PsiAccount;
class PsiEncryptionController;
class QWidget;

class PsiPqOmemo final : public QObject {
    Q_OBJECT
public:
    PsiPqOmemo(PsiEncryptionController *, PsiAccount *, XMPP::Client *, const QString &, const QString &);
    ~PsiPqOmemo() override;
    struct Device {
        quint32                    id;
        QString                    name;
        QByteArray                 fingerprint;
        XMPP::EncryptionTrustLevel trust;
    };
    void          publish();
    bool          refreshing(const QString &peer) const { return pending.contains(peer); }
    void          enable(QWidget *parent);
    bool          enabled() const { return bool(vault); }
    bool          publishingKeys() const { return publishing; }
    QString       publicationStatus() const { return publication; }
    QString       status(const QString &peer) const;
    QString       ownName() const;
    bool          rename(const QString &name);
    Device        localDevice() const;
    QList<Device> devices(const QString &peer) const;
    QStringList   contacts() const { return vault ? vault->contacts() : QStringList(); }
    bool          setVerified(const QString &peer, quint32 id, const QByteArray &key, bool verified);
    void          refresh(const XMPP::Jid &);
    void          online();
    void          decrypted(XMPP::EncryptionJob *);
    QString       sendError(const XMPP::Jid &) const;

signals:
    void devicesChanged();

private:
    bool openVault(std::unique_ptr<PqOmemoVault> storage, bool create);
    void restore();
    void closeVault();

    void deviceEvent(const XMPP::Jid &, const QString &node);

    PsiEncryptionController      *controller;
    PsiAccount                   *account;
    XMPP::Client                 *client;
    QString                       directory, accountId, owner, publication;
    std::unique_ptr<PqOmemoVault> vault;
    QTimer                        rotation;
    bool                          publishing = false, republish = false, published = false;
    QSet<QString>                 pending, again, ready;
    QMap<QString, QVariantMap>    fingerprints, labels;
    QMap<QString, QString>        errors;
};
