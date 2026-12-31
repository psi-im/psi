/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "historysqlreadworker.h"
#include "mucmessageauthor.h"

#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlError>
#include <QSqlQuery>
#include <QThread>
#include <utility>

namespace {
constexpr int AppendBatchSize = 24;
constexpr int AppendCommitDelayMs = 50;
// A local-history page resolves each original and its latest revision via
// multiple SQL statements. One read transaction guarantees a single snapshot
// even while live messages or MAM pages are being committed concurrently.
class ReadSnapshot {
public:
    explicit ReadSnapshot(QSqlDatabase &db) : db_(db), active_(db_.transaction()) { }
    ~ReadSnapshot()
    {
        if (active_)
            db_.rollback();
    }
    bool active() const { return active_; }
    bool commit()
    {
        if (!active_)
            return false;
        if (!db_.commit()) {
            qWarning() << "[history-read] Failed to finish read snapshot:" << db_.lastError().text();
            return false;
        }
        active_ = false;
        return true;
    }
private:
    QSqlDatabase &db_;
    bool active_;
};

// The room or archive can confirm a delivery's identity without retaining
// an identical projection (for example a failed encrypted replay). Only
// the fields involved in rendering have to agree for payload eviction.
QJsonObject presentationExtras(QJsonObject extras)
{
    for (const auto name : { "psi:message", "psi:origin", "psi:ids", "psi:occupant", "psi:muc-author", "psi:encrypted",
                             "psi:encryption-protocol", "psi:ciphertext-fingerprint", "psi:events" })
        extras.remove(QLatin1String(name));
    return extras;
}

}

void HistorySqlReadWorker::open()
{
    Q_ASSERT(QThread::currentThread() == thread());
    connectionName_ = QStringLiteral("history-reader-%1")
                          .arg(qulonglong(reinterpret_cast<quintptr>(this)), 0, 16);
    db_ = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName_);
    db_.setDatabaseName(path_);
    // The same worker serializes SQLite reads and new appends/erasures.
    // Migration and legacy archive APIs are still being moved off the GUI.
    db_.setConnectOptions(QStringLiteral("QSQLITE_OPEN_URI;QSQLITE_BUSY_TIMEOUT=2000"));
    if (!db_.open()) {
        qWarning() << "[history-db] Cannot open worker SQLite connection:" << db_.lastError().text();
        return;
    }
    QSqlQuery policy(db_);
    // Each SQLite connection has its own synchronous setting. FULL commits
    // can now wait for disk on the worker without freezing Qt's GUI thread.
    if (!policy.exec(QStringLiteral("PRAGMA synchronous=FULL")))
        qWarning() << "[history-db] Could not enable FULL synchronization:" << policy.lastError().text();
    if (!policy.exec(QStringLiteral("PRAGMA foreign_keys=ON")))
        qWarning() << "[history-db] Cannot enable foreign keys:" << policy.lastError().text();
    policy.finish();

    // Expiry is opt-in per event, never per conversation. The foreign key
    // removes the deadline on manual deletion before any row ID can be reused.
    if (policy.exec(QStringLiteral("CREATE TABLE IF NOT EXISTS history_note_expiry("
                                   "event_id INTEGER PRIMARY KEY REFERENCES events(id) ON DELETE CASCADE,"
                                   "expires INTEGER NOT NULL)"))
        && policy.exec(QStringLiteral("CREATE INDEX IF NOT EXISTS history_note_deadline "
                                      "ON history_note_expiry(expires)"))) {
        expireNotes();
        auto *timer = new QTimer(this);
        connect(timer, &QTimer::timeout, this, &HistorySqlReadWorker::expireNotes);
        timer->start(60000);
    } else {
        qWarning() << "[history-db] Cannot initialize temporary history" << policy.lastError();
    }

    // Coalesce burst writes while promptly acknowledging a quiet room.
    // Reads, standalone writes and shutdown remain commit barriers.
    appendCommitTimer_ = new QTimer(this);
    appendCommitTimer_->setSingleShot(true);
    appendCommitTimer_->setInterval(AppendCommitDelayMs);
    connect(appendCommitTimer_, &QTimer::timeout, this, &HistorySqlReadWorker::flushPendingAppends);
}

void HistorySqlReadWorker::expireNotes()
{
    if (!db_.isOpen())
        return;
    flushPendingAppends();
    QSqlQuery q(db_);
    q.prepare(QStringLiteral("DELETE FROM events WHERE type=:note AND id IN "
                             "(SELECT event_id FROM history_note_expiry WHERE expires<=:now)"));
    q.bindValue(":note", HistoryEventFactory::TemporaryNote);
    q.bindValue(":now", QDateTime::currentMSecsSinceEpoch());
    if (!q.exec())
        qWarning() << "[history-db] Cannot expire temporary notes" << q.lastError();
}

void HistorySqlReadWorker::read(HistoryReadRequest request)
{
    Q_ASSERT(QThread::currentThread() == thread());
    HistoryReadResult result;
    result.id = request.id;
    if (!db_.isOpen()) {
        emit completed(result);
        return;
    }
    // A reader must observe all earlier appends in the same worker queue.
    // Complete their transaction and notify write handles before reading.
    flushPendingAppends();
    if (request.type == HistoryReadRequest::ChatMediaLinks || request.type == HistoryReadRequest::ChatMediaStatistics) {
        QSqlError attachError;
        if (!HistoryMediaRefs::attachFileDatabase(db_, request.fileDatabasePath, &attachError)) {
            qWarning() << "[history-media] Cannot read file registry:" << attachError.text();
            emit completed(result);
            return;
        }
    }
    ReadSnapshot snapshot(db_);
    if (!snapshot.active()) {
        qWarning() << "[history-read] Cannot open read transaction:" << db_.lastError().text();
        emit completed(result);
        return;
    }
    QSqlError  error;
    const auto finish = [&] {
        if (error.isValid())
            qWarning() << "[history-read] Could not read history projection:" << error.text();
        result.success = !error.isValid() && snapshot.commit();
        if (!result.success) {
            // Never expose an incomplete projection or turn a failed read
            // into a successfully restored empty cursor/page.
            result    = HistoryReadResult();
            result.id = request.id;
        }
        emit completed(result);
    };
    if (request.type == HistoryReadRequest::RecentChats) {
        result.recentChats = HistoryArchive::recentChats(db_, &error);
        finish();
        return;
    }
    if (request.type == HistoryReadRequest::MediaLinks || request.type == HistoryReadRequest::ChatMediaLinks) {
        result.mediaLinks = request.type == HistoryReadRequest::MediaLinks
            ? HistoryMediaRefs::linksAfter(db_, request.before, request.limit, &error)
            : HistoryMediaRefs::chatAssets(db_, request.archiveKey, request.mediaQuery, &error);
        finish();
        return;
    }
    if (request.type == HistoryReadRequest::ChatMediaStatistics) {
        result.mediaStatistics
            = HistoryMediaRefs::chatAssetStatistics(db_, request.archiveKey, request.mediaQuery.filter, &error);
        finish();
        return;
    }
    if (request.type == HistoryReadRequest::MediaLinked) {
        const auto linked = HistoryMediaRefs::linked(db_, request.publicationIds, &error);
        if (linked)
            result.linkedPublications = *linked;
        finish();
        return;
    }
    if (request.type == HistoryReadRequest::ArchiveLookup) {
        QSqlQuery q(db_);
        q.prepare(QStringLiteral(
            "SELECT e.*,c.acc_id,c.jid,i.xml AS archive_xml FROM archive_items i "
            "JOIN events e ON e.id=i.event_id JOIN contacts c ON c.id=e.contact_id "
            "WHERE i.account=:account AND i.archive=:archive AND i.peer=:peer AND i.uid=:uid"));
        q.bindValue(QStringLiteral(":account"), request.archiveKey.account);
        q.bindValue(QStringLiteral(":archive"), request.archiveKey.archive);
        q.bindValue(QStringLiteral(":peer"), request.archiveKey.peer);
        q.bindValue(QStringLiteral(":uid"), request.cursor);
        if (!q.exec()) {
            error = q.lastError();
        } else if (q.next()) {
            result.rows.append(q.record());
            result.archiveExact = true;
        } else if (q.lastError().isValid()) {
            error = q.lastError();
        }
        q.finish();
        // Exact decoded archive hits are by far the common path. Avoid
        // transferring every message in the ten-minute fallback window for
        // each element of an already cached page.
        const bool decoded = result.archiveExact && HistoryArchive::isDecodedRecord(result.rows.first());
        if (!error.isValid() && !decoded && request.identity.timestamp.isValid()) {
            if (request.archiveKey.room) {
                const auto room = HistoryArchive::archivedRoomRecord(db_, request.archiveKey, request.cursor,
                                                                     request.identity.timestamp, &error);
                if (!room.isEmpty())
                    result.rows.append(room);
                finish();
                return;
            }
            q.prepare(QStringLiteral(
                "SELECT e.*,c.acc_id,c.jid FROM events e JOIN contacts c ON c.id=e.contact_id "
                "WHERE c.acc_id=:account AND c.jid=:peer AND e.history_date_ms BETWEEN :start AND :end"));
            q.bindValue(QStringLiteral(":account"), request.archiveKey.account);
            q.bindValue(QStringLiteral(":peer"), request.archiveKey.peer);
            q.bindValue(QStringLiteral(":start"), request.identity.timestamp.toMSecsSinceEpoch() - 300000);
            q.bindValue(QStringLiteral(":end"), request.identity.timestamp.toMSecsSinceEpoch() + 300000);
            if (!q.exec()) {
                error = q.lastError();
            } else {
                while (q.next())
                    result.rows.append(q.record());
                error = q.lastError();
            }
        }
        finish();
        return;
    }
    if (request.type == HistoryReadRequest::LocalPlaintext) {
        const auto id = HistoryArchive::matchingLocalPlaintext(db_, request.archiveKey, request.identity, &error);
        if (id > 0) {
            QSqlQuery q(db_);
            q.prepare(QStringLiteral("SELECT e.*,c.acc_id,c.jid FROM events e "
                                     "JOIN contacts c ON c.id=e.contact_id WHERE e.id=:id"));
            q.bindValue(QStringLiteral(":id"), id);
            if (q.exec() && q.next())
                result.rows.append(q.record());
            error = q.lastError();
        }
        finish();
        return;
    }
    if (request.type == HistoryReadRequest::ResolveBatch || request.type == HistoryReadRequest::ResolveRevisionBatch) {
        for (const auto id : request.eventIds) {
            if (id <= 0 || result.resolvedRows.contains(id))
                continue;
            const auto row = HistoryArchive::resolvedRecord(db_, id, &error,
                request.type == HistoryReadRequest::ResolveRevisionBatch);
            if (!row.isEmpty())
                result.resolvedRows.insert(id, row);
        }
        finish();
        return;
    }
    if (request.type == HistoryReadRequest::ArchiveBefore
        || request.type == HistoryReadRequest::ArchiveAfter
        || request.type == HistoryReadRequest::ArchiveIndex) {
        const auto &key = request.archiveKey;
        result.archiveSnapshot = HistoryArchive::readSnapshot(db_, key, &error);
        if (request.type == HistoryReadRequest::ArchiveBefore)
            result.archivePage = HistoryArchive::readPage(db_, key, request.cursor, request.limit, &error);
        else if (request.type == HistoryReadRequest::ArchiveAfter)
            result.archivePage
                = HistoryArchive::readAfter(db_, key, request.cursor, request.limit, request.snapshotCount, &error);
        else
            result.archivePage = HistoryArchive::readIndex(db_, key, request.archiveIndex, request.limit,
                                                           request.snapshotCount, &error);
        finish();
        return;
    }
    if (request.type == HistoryReadRequest::DisplayedCursor) {
        if (!request.account.isEmpty() && !request.peer.isEmpty()) {
            result.cursor = HistoryArchive::sentDisplayedCursor(db_, request.account, request.peer, &error);
            finish();
        } else {
            emit completed(result);
        }
        return;
    }
    if (request.type == HistoryReadRequest::LocalPage) {
        if (!request.account.isEmpty() && !request.peer.isEmpty() && request.limit > 0) {
            result.rows = HistoryArchive::localRecords(db_, request.account, request.peer, request.before,
                                                       request.limit, &error);
            finish();
        } else {
            emit completed(result);
        }
        return;
    }

    const bool allAccounts = request.account.isEmpty();
    const bool allContacts = request.peer.isEmpty();
    const bool backwards = request.direction == 1; // EDB::Backward
    const bool dateQuery = !request.date.isNull();

    QString sql = "SELECT contacts.acc_id, events.id, contacts.jid, events.date, events.type, direction, "
                  "subject, m_text, lang, extra_data, history_state, "
                  "COALESCE((SELECT root.message_flags FROM message_revisions r JOIN events root "
                  "ON root.id=r.root_id WHERE r.event_id=events.id),events.message_flags) AS message_flags, "
                  "(SELECT uid FROM archive_items WHERE event_id=events.id LIMIT 1) AS archive_uid, "
                  "(SELECT xml FROM archive_items WHERE event_id=events.id LIMIT 1) AS archive_xml "
                  "FROM events, contacts WHERE contacts.id=events.contact_id AND (events.message_flags & 16)=0";
    if (!allContacts)
        sql += QStringLiteral(" AND contacts.jid=:jid");
    if (!allAccounts)
        sql += QStringLiteral(" AND contacts.acc_id=:acc_id");
    if (request.type == HistoryReadRequest::Get) {
        if (dateQuery)
            sql += backwards ? QStringLiteral(" AND history_date_ms < :date")
                             : QStringLiteral(" AND history_date_ms >= :date");
        sql += backwards ? QStringLiteral(" ORDER BY history_date_ms DESC, events.id DESC")
                         : QStringLiteral(" ORDER BY history_date_ms ASC, events.id ASC");
        sql += QStringLiteral(" LIMIT :start, :cnt");
    } else {
        sql += QStringLiteral(" AND m_text IS NOT NULL ORDER BY history_date_ms, events.id");
    }

    QSqlQuery q(db_);
    if (!q.prepare(sql)) {
        qWarning() << "[history-read] Cannot prepare history query:" << q.lastError().text();
        emit completed(result);
        return;
    }
    if (!allContacts)
        q.bindValue(QStringLiteral(":jid"), request.peer);
    if (!allAccounts)
        q.bindValue(QStringLiteral(":acc_id"), request.account);
    if (request.type == HistoryReadRequest::Get) {
        if (dateQuery)
            q.bindValue(QStringLiteral(":date"), request.date.toMSecsSinceEpoch());
        q.bindValue(QStringLiteral(":start"), request.start);
        q.bindValue(QStringLiteral(":cnt"), request.limit);
    }
    if (!q.exec()) {
        qWarning() << "[history-read] Cannot execute history query:" << q.lastError().text();
        emit completed(result);
        return;
    }

    const QString needle = request.text.toLower();
    while (q.next()) {
        const QSqlRecord row = q.record();
        if (request.type == HistoryReadRequest::Find
            && !row.value(QStringLiteral("m_text")).toString().toLower().contains(needle, Qt::CaseSensitive))
            continue;
        result.rows.append(row);
    }
    error = q.lastError();
    q.finish();

    if (request.type == HistoryReadRequest::Get) {
        if (!backwards && !dateQuery) {
            result.beginRow = request.start;
        } else {
            QString countSql = QStringLiteral("SELECT count(*) FROM events, contacts "
                                              "WHERE contacts.id=events.contact_id AND (events.message_flags & 16)=0");
            if (!allContacts)
                countSql += QStringLiteral(" AND contacts.jid=:jid");
            if (!allAccounts)
                countSql += QStringLiteral(" AND contacts.acc_id=:acc_id");
            if (dateQuery)
                countSql += QStringLiteral(" AND history_date_ms < :date");
            QSqlQuery count(db_);
            if (!count.prepare(countSql)) {
                result.rows.clear();
                emit completed(result);
                return;
            }
            if (!allContacts)
                count.bindValue(QStringLiteral(":jid"), request.peer);
            if (!allAccounts)
                count.bindValue(QStringLiteral(":acc_id"), request.account);
            if (dateQuery)
                count.bindValue(QStringLiteral(":date"), request.date.toMSecsSinceEpoch());
            if (!count.exec() || !count.next()) {
                result.rows.clear();
                emit completed(result);
                return;
            }
            const int total = count.value(0).toInt();
            result.beginRow = backwards ? qMax(0, total - request.limit + 1) : total + 1;
        }
    }
    finish();
}

void HistorySqlReadWorker::write(HistoryWriteRequest request)
{
    Q_ASSERT(QThread::currentThread() == thread());
    HistoryWriteResult result;
    result.id = request.id;
#ifdef PSI_RC_MUC_RUNTIME_TEST
    rcAppendStats_.started += request.type == HistoryWriteRequest::Append;
#endif
    if (!db_.isOpen()) {
        if (request.type == HistoryWriteRequest::Append)
            finishAppend(std::move(result), false);
        else
            emit writeCompleted(std::move(result));
        return;
    }
    // An ordinary ingress check reads identity only. A miss cannot mutate
    // state and need not flush the append batch. A match crosses the commit
    // barrier before learning aliases or hiding anything in the GUI.
    if (request.type == HistoryWriteRequest::CheckSuppression) {
        const auto matched = HistoryArchive::matchesLocalSuppression(db_, request.archiveKey, request.identity);
        if (!matched || !*matched) {
            result.success = result.localDeletion.success = matched.has_value();
            emit writeCompleted(result);
            return;
        }
    }
    // Erase and atomic MAM stores are barriers: they must neither overtake
    // queued appends nor be accidentally included in an append batch.
    if (request.type != HistoryWriteRequest::Append)
        flushPendingAppends();
    result.changedKey = request.archiveKey;
    if (request.type == HistoryWriteRequest::DeleteLocal || request.type == HistoryWriteRequest::CheckSuppression) {
        if (request.type == HistoryWriteRequest::CheckSuppression)
            result.localDeletion = HistoryArchive::checkLocalSuppression(db_, request.archiveKey, request.identity);
        else if (!request.eventIds.isEmpty())
            result.localDeletion = HistoryArchive::deleteLocalMessages(db_, request.archiveKey, request.eventIds);
        else
            result.localDeletion = HistoryArchive::deleteLocalMessage(db_, request.archiveKey, request.eventId,
                                                                      request.identity.messageId, request.identity.direction);
        result.success           = result.localDeletion.success;
        result.mediaLinksRemoved = result.success && !result.localDeletion.hiddenEvents.isEmpty();
        emit writeCompleted(result);
        return;
    }
    if (request.type == HistoryWriteRequest::StorePage) {
        // storePage owns its transaction: message rows, identity, revisions,
        // adjacency and persistent cursor either all commit or roll back.
        result.archivePage = request.archivePage;
        result.success     = HistoryArchive::storePage(
            db_, request.archiveKey, request.before, request.limit, result.archivePage, [this, &result](qint64 id) {
                return !eventStoredHook_ || eventStoredHook_(db_, id, &result.mediaLinksRemoved);
            });
        result.localDeletion = result.archivePage.localChanges;
        result.mediaLinksRemoved |= result.success && !result.localDeletion.hiddenEvents.isEmpty();
        emit writeCompleted(result);
        return;
    }
    // Claim the SQLite writer slot *before* reading contacts or revisions.
    // A deferred BEGIN can otherwise observe an old WAL snapshot and fail
    // with SQLITE_BUSY_SNAPSHOT when a second connection commits first.
    // BEGIN IMMEDIATE honors the configured busy timeout without GUI stalls.
    if (!appendTransactionOpen_) {
        QSqlQuery begin(db_);
        if (!begin.exec(QStringLiteral("BEGIN IMMEDIATE TRANSACTION"))) {
            qWarning() << "[history-db] Cannot begin history write:" << begin.lastError().text();
            if (request.type == HistoryWriteRequest::Append)
                finishAppend(std::move(result), false);
            else
                emit writeCompleted(std::move(result));
            return;
        }
        begin.finish();
        if (request.type == HistoryWriteRequest::Append)
            appendTransactionOpen_ = true;
    }

    // One write is one transaction. In particular, events, revisions and
    // message-state materialization are never committed separately.
    bool ok = false;
    if (request.type == HistoryWriteRequest::Append) {
        const auto &event = request.encoded;
        const auto mucAuthor = event.type == 9 ? MucMessageAuthor::fromExtra(event.extras) : QString();
        // JID resource can contain '/', so never try to reconstruct it
        // by splitting the full JID string in this Qt-only worker.
        const QString jid = request.contactPeer;
        if (event.valid && !request.account.isEmpty() && !jid.isEmpty()) {
            QSqlQuery contact(db_);
            contact.prepare(QStringLiteral("SELECT id FROM contacts WHERE acc_id=:account AND jid=:jid"));
            contact.bindValue(QStringLiteral(":account"), request.account);
            contact.bindValue(QStringLiteral(":jid"), jid);
            qint64 contactId = 0;
            if (contact.exec()) {
                if (contact.next())
                    contactId = contact.value(0).toLongLong();
                contact.finish();
                if (!contactId) {
                    contact.prepare(QStringLiteral("INSERT INTO contacts(acc_id,type,jid,lifetime) "
                                                    "VALUES(:account,:type,:jid,-1)"));
                    contact.bindValue(QStringLiteral(":account"), request.account);
                    contact.bindValue(QStringLiteral(":type"), request.jidType);
                    contact.bindValue(QStringLiteral(":jid"), jid);
                    if (contact.exec())
                        contactId = contact.lastInsertId().toLongLong();
                }
            }
            if (contactId) {
                HistoryArchive::Entry delivery;
                delivery.messageId = event.messageId;
                delivery.sender = event.sender;
                delivery.timestamp = event.timestamp;
                delivery.type = event.type;
                delivery.direction = event.direction;
                delivery.body = event.matchBody;
                delivery.subject = event.matchSubject;
                delivery.replaceId = event.replaceId;
                delivery.extra     = event.extras;
                result.changedKey  = { request.account, {}, jid, request.jidType != 1 };
                const auto suppressed
                    = HistoryArchive::applyLocalSuppression(db_, result.changedKey, delivery, &result.localDeletion);
                result.localDeletion.suppressed = suppressed && *suppressed;
                // Match a room-assigned ID plus the original message identity,
                // or a confirmed archived delivery. No match on text alone.
                QSqlError  error;
                qint64 roomDelivery = 0;
                if (suppressed && !*suppressed && event.isMessage && request.jidType == 3) {
                    const auto extra = QJsonDocument::fromJson(event.extras.toUtf8()).object();
                    QString uid;
                    for (const auto &value : extra.value("psi:ids").toArray()) {
                        const auto sid = value.toObject();
                        if (sid.value("by").toString() == jid) {
                            uid = sid.value("id").toString();
                            break;
                        }
                    }
                    roomDelivery = HistoryArchive::matchingRoomDelivery(db_, contactId, jid, uid,
                                                                        delivery, &error);
                }
                qint64 existingDelivery = roomDelivery;
                if (!existingDelivery && suppressed && !*suppressed && event.isMessage && !error.isValid())
                    existingDelivery = HistoryArchive::matchingDelivery(db_, contactId, delivery, true, &error);
                const bool existing = suppressed && !*suppressed && event.isMessage && existingDelivery > 0;
                if (!suppressed || error.isValid()) {
                    qWarning() << "[history-db] Could not match live delivery:" << error.text();
                } else if (existing || *suppressed) {
                    ok = true;
                    if (existing) {
                        result.eventId = existingDelivery;
                        const auto incoming = QJsonDocument::fromJson(event.extras.toUtf8()).object();
                        QSqlQuery previous(db_);
                        previous.prepare("SELECT m_text,subject,lang,extra_data FROM events WHERE id=:id");
                        previous.bindValue(":id", existingDelivery);
                        ok = previous.exec() && previous.next();
                        const auto saved = QJsonDocument::fromJson(previous.value(3).toString().toUtf8()).object();
                        result.payloadMatches = ok && previous.value(0).toString() == event.body
                            && previous.value(1).toString() == event.subject && previous.value(2).toString() == event.language
                            && presentationExtras(saved) == presentationExtras(incoming);
                        previous.finish();
                        // A later successful room delivery may repair an
                        // undecryptable projection. Keep known plaintext
                        // when an encrypted replay fails.
                        if (ok && roomDelivery && incoming.value("psi:decoded").toBool()
                            && saved.value("psi:decryption-error").toBool()) {
                            QSqlQuery update(db_);
                            update.prepare("UPDATE events SET m_text=:body,subject=:subject,lang=:lang,"
                                           "extra_data=:extra WHERE id=:id");
                            update.bindValue(":body", event.body);
                            update.bindValue(":subject", event.subject);
                            update.bindValue(":lang", event.language);
                            update.bindValue(":extra", event.extras);
                            update.bindValue(":id", roomDelivery);
                            ok = update.exec()
                                && HistoryArchive::recordRevision(db_, roomDelivery, contactId, event.type,
                                                                   event.direction, event.sender, event.messageId,
                                                                   event.replaceId, mucAuthor)
                                && HistoryArchive::recordMessageStates(db_, { roomDelivery })
                                && (!eventStoredHook_ || eventStoredHook_(db_, roomDelivery, &result.mediaLinksRemoved));
                            result.payloadMatches = ok;
                        }
                    }
                } else {
                    QSqlQuery q(db_);
                    q.prepare(QStringLiteral(
                        "INSERT INTO events(contact_id,resource,date,type,direction,subject,m_text,lang,extra_data,"
                        "history_state,history_date_ms) VALUES(:contact,:resource,:date,:type,:direction,"
                        ":subject,:body,:lang,:extra,:state,:timestamp)"));
                    q.bindValue(QStringLiteral(":contact"), contactId);
                    q.bindValue(QStringLiteral(":resource"),
                                request.jidType == 2 ? QString() : request.resource);
                    q.bindValue(QStringLiteral(":date"), event.timestamp);
                    q.bindValue(QStringLiteral(":type"), event.type);
                    q.bindValue(QStringLiteral(":direction"), event.direction);
                    q.bindValue(QStringLiteral(":subject"), event.isMessage ? QVariant(event.subject) : QVariant());
                    q.bindValue(QStringLiteral(":body"), (event.isMessage || event.type == HistoryEventFactory::TemporaryNote)
                                    ? QVariant(event.body) : QVariant());
                    q.bindValue(QStringLiteral(":lang"), event.isMessage ? QVariant(event.language) : QVariant());
                    q.bindValue(QStringLiteral(":extra"), event.isMessage ? QVariant(event.extras) : QVariant());
                    q.bindValue(QStringLiteral(":state"),
                                event.isMessage ? HistoryArchive::Unverified : HistoryArchive::LocalOnly);
                    q.bindValue(QStringLiteral(":timestamp"),
                                event.timestamp.isValid() ? event.timestamp.toMSecsSinceEpoch() : qint64(0));
                    ok = q.exec();
                    if (ok) {
                        result.inserted = true;
                        const qint64 eventId = q.lastInsertId().toLongLong();
                        result.eventId = eventId;
                        if (event.type == HistoryEventFactory::TemporaryNote) {
                            QSqlQuery expiry(db_);
                            expiry.prepare(QStringLiteral("INSERT INTO history_note_expiry(event_id,expires) VALUES(?,?)"));
                            expiry.addBindValue(eventId);
                            expiry.addBindValue(event.expiresAt);
                            ok = event.expiresAt > 0 && expiry.exec();
                        } else if (event.isMessage)
                            ok = HistoryArchive::recordRevision(db_, eventId, contactId, event.type, event.direction,
                                                                event.sender, event.messageId, event.replaceId, mucAuthor)
                                && HistoryArchive::recordMessageStates(db_, { eventId })
                                && (!eventStoredHook_ || eventStoredHook_(db_, eventId, &result.mediaLinksRemoved));
                    }
                }
            }
        }
    } else if (request.type == HistoryWriteRequest::Erase) {
        if (request.account.isEmpty() && request.peer.isEmpty()) {
            QSqlQuery q(db_);
            ok = q.exec(QStringLiteral("DELETE FROM contacts"));
        } else if (!request.account.isEmpty() && !request.peer.isEmpty()) {
            QSqlQuery contact(db_);
            contact.prepare(QStringLiteral("SELECT id FROM contacts WHERE acc_id=:account AND jid=:jid"));
            contact.bindValue(QStringLiteral(":account"), request.account);
            contact.bindValue(QStringLiteral(":jid"), request.peer);
            if (contact.exec() && contact.next()) {
                const qint64 contactId = contact.value(0).toLongLong();
                contact.finish();
                QSqlQuery q(db_);
                q.prepare(QStringLiteral("DELETE FROM events WHERE contact_id=:id"));
                q.bindValue(QStringLiteral(":id"), contactId);
                if (q.exec()) {
                    q.prepare(QStringLiteral("DELETE FROM contacts WHERE id=:id AND lifetime=-1"));
                    q.bindValue(QStringLiteral(":id"), contactId);
                    ok = q.exec();
                }
            }
        }
        if (ok)
            ok = HistoryArchive::invalidate(db_, request.account, request.peer);
    }

    if (request.type == HistoryWriteRequest::Append) {
        if (!ok) {
            // No successful callback may escape a failed batch. All writes
            // in the transaction roll back together, including revisions.
            db_.rollback();
            appendTransactionOpen_ = false;
            if (appendCommitTimer_)
                appendCommitTimer_->stop();
#ifdef PSI_RC_MUC_RUNTIME_TEST
            rcAppendStats_.transactionSize = 0;
#endif
            for (auto &pending : pendingAppends_)
                finishAppend(std::move(pending), false);
            pendingAppends_.clear();
            finishAppend(std::move(result), false);
            return;
        }
        pendingAppends_.append(std::move(result));
#ifdef PSI_RC_MUC_RUNTIME_TEST
        rcAppendStats_.transactionSize = pendingAppends_.size();
        rcAppendStats_.peakTransactionSize = qMax(rcAppendStats_.peakTransactionSize.load(),
                                                 qint64(pendingAppends_.size()));
#endif
        if (pendingAppends_.size() >= AppendBatchSize) {
            flushPendingAppends();
        } else if (appendCommitTimer_ && !appendCommitTimer_->isActive()) {
            appendCommitTimer_->start();
        }
        return;
    }

    // Erase operations are standalone transactions and notify only after
    // commit. MAM StorePage already committed inside HistoryArchive.
    if (ok)
        ok = db_.commit();
    if (!ok)
        db_.rollback();
    result.success = ok;
    if (!ok)
        result.inserted = false;
    emit writeCompleted(result);
}

void HistorySqlReadWorker::flushPendingAppends()
{
    Q_ASSERT(QThread::currentThread() == thread());
    if (!appendTransactionOpen_)
        return;
    if (appendCommitTimer_)
        appendCommitTimer_->stop();
    // FULL-sync durability applies at each batch commit, not each message.
    const bool committed = db_.commit();
    if (!committed) {
        qWarning() << "[history-db] Failed to commit append batch:" << db_.lastError().text();
        db_.rollback();
    }
    appendTransactionOpen_ = false;
#ifdef PSI_RC_MUC_RUNTIME_TEST
    rcAppendStats_.commits += committed;
    rcAppendStats_.transactionSize = 0;
#endif
    for (auto &result : pendingAppends_)
        finishAppend(std::move(result), committed);
    pendingAppends_.clear();
}

void HistorySqlReadWorker::finishAppend(HistoryWriteResult result, bool committed)
{
    result.success = committed;
    if (!committed) {
        result.inserted = false;
        result.eventId = 0;
        result.mediaLinksRemoved = false;
    }
#ifdef PSI_RC_MUC_RUNTIME_TEST
    ++rcAppendStats_.completed;
#endif
    emit writeCompleted(std::move(result));
}

void HistorySqlReadWorker::close()
{
    Q_ASSERT(QThread::currentThread() == thread());
    flushPendingAppends(); // Shutdown is also a durability boundary.
    db_.close();
    db_ = QSqlDatabase();
    if (!connectionName_.isEmpty())
        QSqlDatabase::removeDatabase(connectionName_);
    emit stopped();
}
