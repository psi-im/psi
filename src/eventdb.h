/*
 * eventdb.h - asynchronous I/O event database
 * Copyright (C) 2001-2002  Justin Karneges
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 */

#ifndef EVENTDB_H
#define EVENTDB_H

#include "historyarchive.h"
#include "iris/xmpp_jid.h"
#include "psicon.h"
#include "psievent.h"

#include <QDateTime>
#include <functional>
#include <QFile>
#include <QHash>
#include <QObject>
#include <QSharedPointer>
#include <QStringList>
#include <QTimer>

class EDBItem {
public:
    EDBItem(const PsiEvent::Ptr &, const QString &id, int historyState = HistoryArchive::Unverified,
            const QString &archiveId = {}, const QDateTime &revisionTime = {}, bool protocolOnly = false,
            const QString &reactionTarget = {}, const QString &retractionTarget = {}, MessageState::Flags messageFlags = {},
            qint64 revisionEventId = 0);
    ~EDBItem();

    PsiEvent::Ptr  event() const;
    const QString &id() const;
    int            historyState() const { return historyState_; }
    const QString &archiveId() const { return archiveId_; }
    QDateTime      revisionTime() const { return revisionTime_; }
    qint64         revisionEventId() const { return revisionEventId_ > 0 ? revisionEventId_ : v_id.toLongLong(); }
    bool           protocolOnly() const { return protocolOnly_; }
    QString        reactionTarget() const { return reactionTarget_; }
    QString        retractionTarget() const { return retractionTarget_; }
    MessageState::Flags messageFlags() const { return messageFlags_; }

private:
    int           historyState_;
    QString       archiveId_;
    QDateTime     revisionTime_;
    qint64        revisionEventId_;
    bool          protocolOnly_ = false;
    QString       reactionTarget_;
    QString       retractionTarget_;
    MessageState::Flags messageFlags_;
    QString       v_id;
    PsiEvent::Ptr e;
};

typedef QSharedPointer<EDBItem> EDBItemPtr;
typedef QList<EDBItemPtr>       EDBResult;

class EDB;
class EDBHandle : public QObject {
    Q_OBJECT
public:
    enum { Read, Write, Erase };
    EDBHandle(EDB *);
    ~EDBHandle();

    // operations
    void get(const QString &accId, const XMPP::Jid &jid, const QDateTime date, int direction, int begin, int len);
    void find(const QString &accId, const QString &, const XMPP::Jid &, const QDateTime date, int direction);
    void append(const QString &accId, const XMPP::Jid &, const PsiEvent::Ptr &, int);
    void erase(const QString &accId, const XMPP::Jid &);

    bool            busy() const;
    const EDBResult result() const;
    bool            writeSuccess() const;
    // Zero unless the last completed append has a durable local identity.
    qint64          writtenEventId() const;
    bool            writtenPayloadMatches() const;
    int             lastRequestType() const;
    int             beginRow() const;

signals:
    void finished();

private:
    class Private;
    Private *d;

    friend class EDB;
    void edb_resultReady(EDBResult);
    void edb_writeFinished(bool, qint64 eventId, bool payloadMatches);
    void listenFor(int request);
};

class EDB : public QObject {
    Q_OBJECT
public:
    enum { Forward, Backward };
    enum { Contact = 1, GroupChatContact = 2, GroupChat = 3 };
    enum {
        SeparateAccounts = 1,
        PrivateContacts  = 2,
        AllContacts      = 4,
        AllAccounts      = 8,
        ArchiveCache     = 16,
        LocalDeletion    = 32
    };
    struct ContactItem {
        QString   accId;
        XMPP::Jid jid;
        ContactItem(const QString &aId, XMPP::Jid j)
        {
            accId = aId;
            jid   = j;
        }
    };

    EDB(PsiCon *psi);
    virtual ~EDB()                                                                     = 0;
    virtual int                features() const                                        = 0;
    virtual QStringList historyAccountIds() const { return {}; }
    virtual QList<ContactItem> contacts(const QString &accId, int type)                = 0;
    virtual quint64            eventsCount(const QString &accId, const XMPP::Jid &jid) = 0;
    virtual QString            getStorageParam(const QString &key)                     = 0;
    virtual void               setStorageParam(const QString &key, const QString &val) = 0;

    virtual bool appendTemporaryNote(const QString &, const XMPP::Jid &, const QString &, int) { return false; }

    using RecentChatsCallback = std::function<void(HistoryArchive::RecentChats, bool)>;
    virtual void requestRecentChats(QObject *, RecentChatsCallback finished) { finished({}, false); }
    virtual EDBResult localHistoryPage(const QString &, const XMPP::Jid &, qint64, int) { return {}; }
    // Completion always runs on receiver's thread. Dropping the receiver
    // cancels delivery without cancelling an already executing database read.
    virtual void requestLocalHistoryPage(const QString &, const XMPP::Jid &, qint64, int, QObject *receiver,
                                         std::function<void(EDBResult, bool)> finished);
    virtual HistoryArchive::DisplayedCursor sentDisplayedCursor(const QString &, const XMPP::Jid &) { return {}; }
    virtual void requestSentDisplayedCursor(const QString &, const XMPP::Jid &, QObject *receiver,
                                            std::function<void(HistoryArchive::DisplayedCursor, bool)> finished);
    // Resolve any archived revision to its original anchored position and
    // latest known text, including corrections outside the requested page.
    virtual EDBItemPtr resolvedHistoryEvent(qint64) { return {}; }
    enum class HistoryResolution { Latest, ExactRevision };
    virtual void requestResolvedHistoryEvents(const QList<qint64> &, QObject *receiver,
                                              std::function<void(QHash<qint64, EDBItemPtr>, bool)> finished,
                                              HistoryResolution resolution = HistoryResolution::Latest);
    virtual EDBItemPtr archivedEvent(const HistoryArchive::Key &, const QString &, const QDateTime & = {})
    {
        return {};
    }
    virtual void requestArchivedEvent(const HistoryArchive::Key &, const QString &, const QDateTime &, QObject *,
                                      std::function<void(EDBItemPtr, bool)> finished);
    virtual void       requestLocalPlaintext(const HistoryArchive::Key &, const HistoryArchive::Entry &, QObject *,
                                             std::function<void(EDBItemPtr, bool)> finished);
    virtual EDBItemPtr localPlaintext(const HistoryArchive::Key &, const HistoryArchive::Entry &) { return {}; }

    // Optional persistent MAM support. Flat-file history keeps working without it.
    virtual HistoryArchive::Snapshot archiveSnapshot(const HistoryArchive::Key &) { return {}; }
    virtual bool saveArchiveSnapshot(const HistoryArchive::Key &, const HistoryArchive::Snapshot &) { return true; }
    virtual HistoryArchive::Page archivePage(const HistoryArchive::Key &, const QString &, int) { return {}; }
    virtual bool mergeArchivePage(const HistoryArchive::Key &, const QString &, int, HistoryArchive::Page &)
    {
        return false;
    }

    virtual HistoryArchive::Page archivePageAtIndex(const HistoryArchive::Key &, int, int, int) { return {}; }
    virtual HistoryArchive::Page archivePageAfter(const HistoryArchive::Key &, const QString &, int, int) { return {}; }
    enum class ArchiveReadMode { Before, After, Index };
    virtual void requestArchivePage(ArchiveReadMode mode, const HistoryArchive::Key &key, const QString &cursor,
                                    int index, int limit, int snapshotCount, QObject *receiver,
                                    std::function<void(HistoryArchive::Page, HistoryArchive::Snapshot, bool)> finished);
    virtual void requestStoreArchivePage(const HistoryArchive::Key &key, const QString &before, int limit,
                                         HistoryArchive::Page page, QObject *receiver,
                                         std::function<void(HistoryArchive::Page, bool)> finished);
    virtual void requestDeleteLocalMessage(const HistoryArchive::Key &, qint64 eventId, const QString &clientId,
                                           int direction, QObject *, std::function<void(bool)>);
    virtual void requestDeleteLocalMessages(const HistoryArchive::Key &, const QList<qint64> &, QObject *,
                                            std::function<void(bool)>);
    virtual void requestLocalSuppression(const HistoryArchive::Key &, HistoryArchive::Entry, QObject *,
                                         std::function<void(bool suppressed, bool success)>);

signals:
    void recentChatsChanged();
    // GUI notification after commit, shared by every materialized history view.
    void localMessagesDeleted(const QString &account, const QString &peer,
                              const HistoryArchive::LocalDeletionResult &changes);

public:
    // Older storage providers may omit island persistence while still displaying
    // them. Never reinterpret an island as their legacy tail checkpoint.
    virtual bool mergeArchiveIsland(const HistoryArchive::Key &, int, HistoryArchive::Page &) { return true; }

protected:
    int         genUniqueId() const;
#ifdef PSI_RC_MUC_RUNTIME_TEST
    int rcHandleCount() const;
#endif
    virtual int get(const QString &accId, const XMPP::Jid &jid, const QDateTime date, int direction, int start, int len)
        = 0;
    virtual int append(const QString &accId, const XMPP::Jid &, const PsiEvent::Ptr &, int)                         = 0;
    virtual int find(const QString &accId, const QString &, const XMPP::Jid &, const QDateTime date, int direction) = 0;
    virtual int erase(const QString &accId, const XMPP::Jid &)                                                      = 0;
    void        resultReady(int, EDBResult, int);
    void        writeFinished(int, bool, qint64 eventId = 0, bool payloadMatches = true);
    PsiCon     *psi();

private:
    class Private;
    Private *d;

    friend class EDBHandle;
    void reg(EDBHandle *);
    void unreg(EDBHandle *);
    void waitFor(EDBHandle *, int request);

    int op_get(const QString &accId, const XMPP::Jid &, const QDateTime date, int direction, int start, int len);
    int op_find(const QString &accId, const QString &, const XMPP::Jid &, const QDateTime date, int direction);
    int op_append(const QString &accId, const XMPP::Jid &, const PsiEvent::Ptr &, int);
    int op_erase(const QString &accId, const XMPP::Jid &);
};

#endif // EVENTDB_H
