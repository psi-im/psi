// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "pqomemovault.h"
#include <QPointer>
#include <QSet>
#include <QTimer>

class PsiAccount;
class PsiEncryptionController;
class QDialog;

class PsiPqOmemo final : public QObject {
    Q_OBJECT
public:
    PsiPqOmemo(PsiEncryptionController *, PsiAccount *, XMPP::Client *, const QString &, const QString &);
    ~PsiPqOmemo() override;
    void    manage(QWidget *parent, const XMPP::Jid &peer = { });
    void    online();
    void    decrypted(XMPP::EncryptionJob *);
    QString sendError(const XMPP::Jid &) const;

private:
    bool openVault(std::unique_ptr<PqOmemoVault> storage, bool create);
    void restore();
    void closeVault();
    void publish();
    void refresh(const XMPP::Jid &);
    void updatePanel();
    void deviceEvent(const XMPP::Jid &, const QString &node);

    PsiEncryptionController      *controller;
    PsiAccount                   *account;
    XMPP::Client                 *client;
    QString                       directory, accountId, owner, selected, publication;
    std::unique_ptr<PqOmemoVault> vault;
    QPointer<QDialog>             panel;
    QTimer                        rotation;
    bool                          publishing = false, republish = false, published = false;
    QSet<QString>                 pending, again, ready;
    QMap<QString, QVariantMap>    fingerprints;
    QMap<QString, QString>        errors;
};
