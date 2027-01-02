// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "pqomemovault.h"
#include <QElapsedTimer>
#include <QPointer>
#include <QSet>
#include <QTimer>
#include <optional>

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
    QString       publicationStatus() const;
    QString       status(const QString &peer) const;
    QString       ownName() const;
    bool          rename(const QString &name);
    Device        localDevice() const;
    QList<Device> devices(const QString &peer) const;
    QStringList   contacts() const { return vault ? vault->contacts() : QStringList(); }
    bool          setVerified(const QString &peer, quint32 id, const QByteArray &key, bool verified);
    bool prepareReview(const QString &peer);
    bool reviewPending(const QString &peer) const;
    bool approveReviewed(const PqOmemoVault::DeviceKeys &reviewed);
    void          refresh(const XMPP::Jid &);
    void          online();
    void          decrypted(XMPP::EncryptionJob *);
    QString       sendError(const XMPP::Jid &) const;

signals:
    void devicesChanged();
    void publicationChanged();

private:
    bool openVault(std::unique_ptr<PqOmemoVault> storage, bool create);
    void restore();
    void closeVault();

    using Mode = XMPP::PqOmemoEncryption::PublicationMode;
    void synchronize(Mode mode);
    void refreshList(const XMPP::Jid &, const QDomElement &snapshot);
    void deviceEvent(const XMPP::Jid &, const QString &node, const QDomElement &payload);

    PsiEncryptionController      *controller;
    PsiAccount                   *account;
    XMPP::Client                 *client;
    QString                       directory, accountId, owner, publication;
    std::unique_ptr<PqOmemoVault> vault;
    QTimer                        rotation;
    bool                          publishing = false, published = false;
    std::optional<Mode>           queued;
    QDomElement                   ownList, pendingEvent;
    QElapsedTimer                 stageTime;
    QTimer                        progressTimer;
    QSet<QString>                 pending, again, ready;
    QMap<QString, QVariantMap>    fingerprints, labels;
    QMap<QString, QString>        errors;
};
