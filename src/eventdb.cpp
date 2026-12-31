/*
 * eventdb.cpp - asynchronous I/O event database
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

#include "eventdb.h"
#include <QPointer>
#include <QSet>

#include "jidutil.h"
#include "psievent.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QTextStream>
#include <QTimer>
#include <QVector>

using namespace XMPP;

//----------------------------------------------------------------------------
// EDBItem
//----------------------------------------------------------------------------
EDBItem::EDBItem(const PsiEvent::Ptr &event, const QString &id, int historyState, const QString &archiveId,
                 const QDateTime &revisionTime, bool protocolOnly, const QString &reactionTarget,
                 const QString &retractionTarget, MessageState::Flags messageFlags, qint64 revisionEventId) :
    historyState_(historyState), archiveId_(archiveId), revisionTime_(revisionTime), revisionEventId_(revisionEventId),
    protocolOnly_(protocolOnly),
    reactionTarget_(reactionTarget), retractionTarget_(retractionTarget), messageFlags_(messageFlags)
{
    e    = event;
    v_id = id;
}

EDBItem::~EDBItem() { }

PsiEvent::Ptr EDBItem::event() const { return e; }

const QString &EDBItem::id() const { return v_id; }

//----------------------------------------------------------------------------
// EDBHandle
//----------------------------------------------------------------------------
class EDBHandle::Private {
public:
    Private() = default;

    EDB      *edb       = nullptr;
    int       beginRow_ = 0;
    EDBResult r;
    bool      busy            = false;
    bool      writeSuccess    = false;
    bool      payloadMatches  = true;
    qint64    writtenEventId  = 0;
    int       listeningFor    = 0;
    int       lastRequestType = 0;
};

EDBHandle::EDBHandle(EDB *edb) : QObject(nullptr)
{
    d                  = new Private;
    d->edb             = edb;
    d->beginRow_       = 0;
    d->busy            = false;
    d->writeSuccess    = false;
    d->listeningFor    = -1;
    d->lastRequestType = Read;

    d->edb->reg(this);
}

EDBHandle::~EDBHandle()
{
    d->edb->unreg(this);

    delete d;
}

void EDBHandle::get(const QString &accId, const XMPP::Jid &jid, const QDateTime date, int direction, int begin, int len)
{
    d->writtenEventId  = 0;
    d->busy            = true;
    d->lastRequestType = Read;
    listenFor(d->edb->op_get(accId, jid, date, direction, begin, len));
}

void EDBHandle::find(const QString &accId, const QString &str, const XMPP::Jid &jid, const QDateTime date,
                     int direction)
{
    d->writtenEventId  = 0;
    d->busy            = true;
    d->lastRequestType = Read;
    listenFor(d->edb->op_find(accId, str, jid, date, direction));
}

void EDBHandle::append(const QString &accId, const Jid &j, const PsiEvent::Ptr &e, int type)
{
    d->writtenEventId  = 0;
    d->busy            = true;
    d->lastRequestType = Write;
    listenFor(d->edb->op_append(accId, j, e, type));
}

void EDBHandle::erase(const QString &accId, const Jid &j)
{
    d->writtenEventId  = 0;
    d->busy            = true;
    d->lastRequestType = Erase;
    listenFor(d->edb->op_erase(accId, j));
}

bool EDBHandle::busy() const { return d->busy; }

const EDBResult EDBHandle::result() const { return d->r; }

bool EDBHandle::writeSuccess() const { return d->writeSuccess; }

qint64 EDBHandle::writtenEventId() const { return d->writtenEventId; }

bool EDBHandle::writtenPayloadMatches() const { return d->writtenEventId > 0 && d->payloadMatches; }

void EDBHandle::edb_resultReady(EDBResult r)
{
    d->busy         = false;
    d->r            = r;
    d->listeningFor = -1;
    emit finished();
}

void EDBHandle::edb_writeFinished(bool b, qint64 eventId, bool payloadMatches)
{
    d->busy           = false;
    d->writeSuccess   = b;
    d->writtenEventId = b && d->lastRequestType == Write ? eventId : 0;
    d->payloadMatches = payloadMatches;
    d->listeningFor = -1;
    emit finished();
}

void EDBHandle::listenFor(int request)
{
    d->edb->waitFor(this, request);
    d->listeningFor = request;
}

int EDBHandle::lastRequestType() const { return d->lastRequestType; }

int EDBHandle::beginRow() const { return d->beginRow_; }

//----------------------------------------------------------------------------
// EDB
//----------------------------------------------------------------------------
class EDB::Private {
public:
    Private() = default;

    QSet<EDBHandle *> handles;
    QHash<int, EDBHandle *> waiting;
    int                reqid_base = 0;
    PsiCon            *psi        = nullptr;
};

EDB::EDB(PsiCon *psi)
{
    d             = new Private;
    d->reqid_base = 0;
    d->psi        = psi;
}

EDB::~EDB()
{
    while (!d->handles.isEmpty())
        delete *d->handles.begin();
    delete d;
}

void EDB::requestSentDisplayedCursor(const QString &account, const XMPP::Jid &peer,
                                     QObject *receiver,
                                     std::function<void(HistoryArchive::DisplayedCursor, bool)> finished)
{
    if (!receiver)
        return;
    const QPointer<EDB> database(this);
    QTimer::singleShot(0, receiver, [database, account, peer, finished] {
        if (database)
            finished(database->sentDisplayedCursor(account, peer), true);
    });
}

void EDB::requestLocalHistoryPage(const QString &account, const XMPP::Jid &peer, qint64 before, int limit,
                                  QObject *receiver, std::function<void(EDBResult, bool)> finished)
{
    if (!receiver)
        return;
    // Compatibility for EDB providers that do not implement the worker API.
    // Qt schedules this on the receiver; the SQLite provider overrides it
    // with a genuinely asynchronous disk read.
    const QPointer<EDB> database(this);
    QTimer::singleShot(0, receiver, [database, account, peer, before, limit, finished] {
        if (database)
            finished(database->localHistoryPage(account, peer, before, limit), true);
    });
}

void EDB::requestArchivedEvent(
    const HistoryArchive::Key &key, const QString &uid, const QDateTime &time, QObject *receiver,
    std::function<void(EDBItemPtr, bool)> finished)
{
    if (!receiver)
        return;
    const QPointer<EDB> database(this);
    QTimer::singleShot(0, receiver, [database, key, uid, time, finished] {
        if (database)
            finished(database->archivedEvent(key, uid, time), true);
    });
}

void EDB::requestLocalPlaintext(const HistoryArchive::Key &key, const HistoryArchive::Entry &identity,
                                QObject *receiver, std::function<void(EDBItemPtr, bool)> finished)
{
    if (!receiver)
        return;
    const QPointer<EDB> database(this);
    QTimer::singleShot(0, receiver, [database, key, identity, finished] {
        if (database)
            finished(database->localPlaintext(key, identity), true);
    });
}

void EDB::requestResolvedHistoryEvents(
    const QList<qint64> &ids, QObject *receiver,
    std::function<void(QHash<qint64, EDBItemPtr>, bool)> finished, HistoryResolution resolution)
{
    if (!receiver)
        return;
    const QPointer<EDB> database(this);
    QTimer::singleShot(0, receiver, [database, ids, finished, resolution] {
        if (!database)
            return;
        if (resolution == HistoryResolution::ExactRevision) {
            finished({}, false);
            return;
        }
        QHash<qint64, EDBItemPtr> values;
        for (auto id : ids) {
            if (const auto item = database->resolvedHistoryEvent(id))
                values.insert(id, item);
        }
        finished(std::move(values), true);
    });
}

void EDB::requestArchivePage(
    ArchiveReadMode mode, const HistoryArchive::Key &key, const QString &cursor, int index, int limit,
    int snapshotCount, QObject *receiver,
    std::function<void(HistoryArchive::Page, HistoryArchive::Snapshot, bool)> finished)
{
    if (!receiver)
        return;
    QPointer<EDB> database(this);
    QTimer::singleShot(0, receiver, [database, mode, key, cursor, index, limit, snapshotCount, finished] {
        if (!database)
            return;
        const auto snapshot = database->archiveSnapshot(key);
        HistoryArchive::Page page;
        if (mode == ArchiveReadMode::Before)
            page = database->archivePage(key, cursor, limit);
        else if (mode == ArchiveReadMode::After)
            page = database->archivePageAfter(key, cursor, limit, snapshotCount);
        else
            page = database->archivePageAtIndex(key, index, limit, snapshotCount);
        finished(page, snapshot, true);
    });
}

void EDB::requestStoreArchivePage(
    const HistoryArchive::Key &key, const QString &before, int limit, HistoryArchive::Page page,
    QObject *receiver, std::function<void(HistoryArchive::Page, bool)> finished)
{
    if (!receiver)
        return;
    QPointer<EDB> database(this);
    QTimer::singleShot(0, receiver, [database, key, before, limit, page, finished]() mutable {
        if (!database)
            return;
        bool ok = page.checkpoint ? database->mergeArchivePage(key, before, limit, page)
                                  : database->mergeArchiveIsland(key, limit, page);
        finished(page, ok);
    });
}

int EDB::genUniqueId() const { return d->reqid_base++; }

void EDB::reg(EDBHandle *h) { d->handles.insert(h); }

void EDB::unreg(EDBHandle *h)
{
    d->waiting.remove(h->d->listeningFor);
    d->handles.remove(h);
}

void EDB::waitFor(EDBHandle *handle, int request)
{
    d->waiting.remove(handle->d->listeningFor);
    d->waiting.insert(request, handle);
}

#ifdef PSI_RC_MUC_RUNTIME_TEST
int EDB::rcHandleCount() const { return d->handles.size(); }
#endif

int EDB::op_get(const QString &accId, const Jid &jid, const QDateTime date, int direction, int start, int len)
{
    return get(accId, jid, date, direction, start, len);
}

int EDB::op_find(const QString &accId, const QString &str, const Jid &j, const QDateTime date, int direction)
{
    return find(accId, str, j, date, direction);
}

int EDB::op_append(const QString &accId, const Jid &j, const PsiEvent::Ptr &e, int type)
{
    return append(accId, j, e, type);
}

int EDB::op_erase(const QString &accId, const Jid &j) { return erase(accId, j); }

void EDB::resultReady(int req, EDBResult r, int begin_row)
{
    if (auto *handle = d->waiting.take(req)) {
        handle->d->beginRow_ = begin_row;
        handle->edb_resultReady(std::move(r));
    }
}

void EDB::writeFinished(int req, bool b, qint64 eventId, bool payloadMatches)
{
    if (auto *handle = d->waiting.take(req))
        handle->edb_writeFinished(b, eventId, payloadMatches);
}

PsiCon *EDB::psi() { return d->psi; }

void EDB::requestDeleteLocalMessage(const HistoryArchive::Key &, qint64, const QString &, int, QObject *receiver,
                                    std::function<void(bool)> finished)
{
    if (receiver)
        QTimer::singleShot(0, receiver, [finished] { finished(false); });
}

void EDB::requestDeleteLocalMessages(const HistoryArchive::Key &, const QList<qint64> &, QObject *receiver,
                                     std::function<void(bool)> finished)
{
    if (receiver)
        QTimer::singleShot(0, receiver, [finished] { finished(false); });
}

void EDB::requestLocalSuppression(const HistoryArchive::Key &, HistoryArchive::Entry, QObject *receiver,
                                  std::function<void(bool, bool)> finished)
{
    if (receiver)
        QTimer::singleShot(0, receiver, [finished] { finished(false, true); });
}
