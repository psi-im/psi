// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "iris/xmpp_jid.h"

#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QStringList>

class PsiAccount;
namespace XMPP {
class PubSubItem;
}

// Account-scoped XEP-0490 state. Iris handles the wire format; this class
// resolves opaque server IDs against local history and coordinates publication.
class PsiDisplayedSync final : public QObject {
    Q_OBJECT
public:
    explicit PsiDisplayedSync(PsiAccount &account);

    static QString notificationFeature();
    void beginSession(const XMPP::Jid &owner);
    void endSession();
    void start();

    bool ready() const;
    QStringList ids(const XMPP::Jid &chat, bool room) const;
    QDateTime knownTime(const XMPP::Jid &chat, bool room) const;
    void notePosition(const XMPP::Jid &chat, bool room, const QString &stanzaId, const QDateTime &time);
    void publish(const XMPP::Jid &chat, bool room, const QString &stanzaId, const QDateTime &time);

signals:
    void stateChanged(const XMPP::Jid &chat, bool room);
    void readyChanged();
    void unreadQueueChanged(const XMPP::Jid &chat);

private:
    void receiveItem(const XMPP::PubSubItem &item);
    void remember(const XMPP::Jid &chat, bool room, const QString &stanzaId);

    PsiAccount &account_;
    quint64 generation_ = 0;
    bool sessionActive_ = false;
    bool fetching_ = false;
    bool ready_ = false;
    QString owner_;
    QHash<QString, QStringList> states_;
    QHash<QString, QDateTime> times_;
    QSet<QString> publishing_;
    QHash<QString, int> resolving_;
};
