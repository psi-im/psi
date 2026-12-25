/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "filesharingcatalog.h"

#include "filedatabase.h"

#include <QDateTime>
#include <QDebug>
#include <QDomDocument>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QSaveFile>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <algorithm>

using XMPP::Jingle::FileTransfer::File;

namespace {
const QString legacyImportMark = QStringLiteral("publications");

struct LocalCopy {
    QString path;
    qint64  size = 0, modified = 0;
};

// A file is only as good as it was when it was published.
LocalCopy localCopyOf(const QString &path, const File &file)
{
    const QFileInfo local(path);
    if (path.isEmpty() || !local.isFile() || !local.isReadable() || !file.size()
        || quint64(local.size()) != *file.size())
        return {};
    return { local.absoluteFilePath(), local.size(), local.lastModified().toMSecsSinceEpoch() };
}

bool parseXml(QDomDocument &doc, const QString &xml)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    return bool(doc.setContent(xml, QDomDocument::ParseOption::UseNamespaceProcessing));
#else
    return doc.setContent(xml, true);
#endif
}

QString fileXml(const File &file)
{
    QDomDocument doc;
    // The Jingle form requires hashes, which a URL-only file does not have.
    doc.appendChild(file.hasComputedHashes() ? file.toXml(&doc) : file.toMetadataXml(&doc));
    return doc.toString(-1);
}

bool insert(QSqlDatabase db, const FileSharingCatalog::PublicationId &id, const QString &account,
            const XMPP::Jid &announcer, bool serving, const QString &urlKey, const XMPP::MediaSharing &media,
            const LocalCopy &local, bool legacyHash = true, FileSharingCatalog::ServingPolicy policy = {})
{
    QSqlQuery query(db);
    query.prepare(QStringLiteral(
        "INSERT OR IGNORE INTO publications(id,account,announcer,serving,url_key,descriptor,local_path,local_size,"
        "local_modified,legacy_hash,access_scope,encryption_policy,recipient_bare,room_bare) "
        "VALUES(:id,:account,:announcer,:serving,:url_key,:descriptor,:path,:size,:modified,:legacy,:access,:encryption,:recipient,:room)"));
    query.bindValue(QStringLiteral(":id"), id);
    query.bindValue(QStringLiteral(":account"), account);
    query.bindValue(QStringLiteral(":announcer"), announcer.full());
    query.bindValue(QStringLiteral(":serving"), serving);
    query.bindValue(QStringLiteral(":url_key"), urlKey);
    query.bindValue(QStringLiteral(":descriptor"), fileXml(media.file));
    query.bindValue(QStringLiteral(":path"), local.path);
    query.bindValue(QStringLiteral(":size"), local.size);
    query.bindValue(QStringLiteral(":modified"), local.modified);
    query.bindValue(QStringLiteral(":legacy"), legacyHash);
    query.bindValue(QStringLiteral(":access"), int(policy.access));
    query.bindValue(QStringLiteral(":recipient"), policy.recipientBare);
    query.bindValue(QStringLiteral(":room"), policy.roomBare);
    // Map explicitly: the Iris enum is an API, not a database format.
    using Encryption = XMPP::Jingle::EncryptionPolicy;
    query.bindValue(QStringLiteral(":encryption"), policy.encryption == Encryption::Required ? 2
                                                   : policy.encryption == Encryption::Preferred ? 1 : 0);
    if (!query.exec())
        return false;
    if (query.numRowsAffected() < 1)
        return legacyHash; // Explicit grants must not collide with another record.
    query.prepare(QStringLiteral(
        "INSERT OR IGNORE INTO publication_hashes(publication_id,algorithm,digest) VALUES(:id,:algorithm,:digest)"));
    for (const auto &hash : media.file.computedHashes()) {
        query.bindValue(QStringLiteral(":id"), id);
        query.bindValue(QStringLiteral(":algorithm"), hash.stringType());
        query.bindValue(QStringLiteral(":digest"), hash.data());
        if (!query.exec())
            return false;
    }
    query.prepare(
        QStringLiteral("INSERT INTO publication_sources(publication_id,position,uri) VALUES(:id,:position,:uri)"));
    for (int position = 0; position < media.sources.size(); ++position) {
        query.bindValue(QStringLiteral(":id"), id);
        query.bindValue(QStringLiteral(":position"), position);
        query.bindValue(QStringLiteral(":uri"), media.sources.at(position));
        if (!query.exec())
            return false;
    }
    return true;
}

bool removeServing(QSqlDatabase db, const QString &account, const QList<XMPP::Hash> &hashes)
{
    QSqlQuery query(db);
    query.prepare(QStringLiteral("DELETE FROM publications WHERE serving=1 AND legacy_hash=1 AND account=:account AND id IN ("
                                 "SELECT publication_id FROM publication_hashes "
                                 "WHERE algorithm=:algorithm AND digest=:digest)"));
    for (const auto &hash : hashes) {
        query.bindValue(QStringLiteral(":account"), account);
        query.bindValue(QStringLiteral(":algorithm"), hash.stringType());
        query.bindValue(QStringLiteral(":digest"), hash.data());
        if (!query.exec())
            return false;
    }
    return true;
}

// Takes the rows of one file's publications, the first ones decisive: a later one that
// contradicts them is about another file, whatever it claims.
std::optional<FileSharingCatalog::Record> merged(QSqlDatabase db, QSqlQuery &rows)
{
    std::optional<FileSharingCatalog::Record> record;
    QSqlQuery                                 sources(db);
    sources.prepare(QStringLiteral("SELECT uri FROM publication_sources WHERE publication_id=:id ORDER BY position"));
    while (rows.next()) {
        QDomDocument doc;
        if (!parseXml(doc, rows.value(2).toString()))
            continue;
        const File file(doc.documentElement());
        if (!file.isValid())
            continue;
        if (!record) {
            record             = FileSharingCatalog::Record {};
            record->media.file = file;
        } else {
            const auto size = record->media.file.size();
            auto       both = record->media.file;
            if ((size && file.size() && *size != *file.size()) || !both.merge(file))
                continue;
            record->media.file = both;
        }
        sources.bindValue(QStringLiteral(":id"), rows.value(0));
        if (sources.exec()) {
            QStringList uris;
            while (sources.next())
                uris.append(sources.value(0).toString());
            record->media.sources = uris + record->media.sources; // The newest come first.
        }
        const auto announcer = rows.value(1).toString();
        if (!announcer.isEmpty() && !record->peers.contains(announcer))
            record->peers.append(announcer);
        if (record->localPath.isEmpty() && !rows.value(3).toString().isEmpty()) {
            record->localPath     = rows.value(3).toString();
            record->localSize     = rows.value(4).toLongLong();
            record->localModified = rows.value(5).toLongLong();
        }
    }
    if (record)
        record->media.sources.removeDuplicates();
    return record;
}

// What the catalog before publications shared a file with.
struct LegacyDescriptor {
    XMPP::MediaSharing media;
    QStringList        peers;
    LocalCopy          local;
};

std::optional<LegacyDescriptor> parseLegacyDescriptor(const QString &descriptor)
{
    const auto      json = QJsonDocument::fromJson(descriptor.toUtf8()).object();
    QDomDocument    doc;
    XMPP::Reference reference;
    if (json.value(QStringLiteral("version")).toInt() != 1
        || !parseXml(doc, json.value(QStringLiteral("reference")).toString())
        || doc.documentElement().namespaceURI() != XMPP::REFERENCE_NS || !reference.fromXml(doc.documentElement())
        || !reference.mediaSharing().isValid())
        return {};
    LegacyDescriptor result;
    result.media = reference.mediaSharing();
    for (const auto &peer : json.value(QStringLiteral("peers")).toArray())
        result.peers.append(peer.toString());
    const auto local      = json.value(QStringLiteral("local")).toObject();
    result.local.path     = local.value(QStringLiteral("path")).toString();
    result.local.size     = local.value(QStringLiteral("size")).toString().toLongLong();
    result.local.modified = local.value(QStringLiteral("modified")).toString().toLongLong();
    return result;
}

bool importSharedFiles(QSqlDatabase legacy, QSqlDatabase db, const QHash<QString, XMPP::Jid> &accounts)
{
    QSqlQuery     read(legacy);
    QSet<QString> decided, served;
    const auto    tables = legacy.tables();
    if (tables.contains(QStringLiteral("served_files_imported"))) {
        if (!read.exec(QStringLiteral("SELECT account_id FROM served_files_imported")))
            return false;
        while (read.next())
            decided.insert(read.value(0).toString());
        if (read.lastError().isValid())
            return false;
    }
    if (tables.contains(QStringLiteral("served_files"))) {
        if (!read.exec(QStringLiteral("SELECT account_id,hash FROM served_files")))
            return false;
        while (read.next())
            served.insert(read.value(0).toString() + QLatin1Char('\n') + read.value(1).toString());
        if (read.lastError().isValid())
            return false;
    }
    if (!tables.contains(QStringLiteral("shared_files")))
        return true;
    if (!read.exec(QStringLiteral("SELECT account_id,hash,descriptor FROM shared_files")))
        return false;
    QSet<QString> imported; // One descriptor was stored per hash of its file.
    while (read.next()) {
        const auto account = read.value(0).toString();
        const auto key     = account + QLatin1Char('\n') + read.value(2).toString();
        if (!accounts.contains(account) || imported.contains(key))
            continue;
        const auto descriptor = parseLegacyDescriptor(read.value(2).toString());
        if (!descriptor)
            continue;
        const auto self = accounts.value(account);
        // What an account shared was recognized by its own JID and a local copy,
        // until the catalog began to record it.
        const bool own = decided.contains(account)
            ? served.contains(account + QLatin1Char('\n') + read.value(1).toString())
            : !descriptor->local.path.isEmpty()
                && std::any_of(descriptor->peers.cbegin(), descriptor->peers.cend(),
                               [&self](const QString &peer) { return XMPP::Jid(peer).compare(self, false); });
        if (!own)
            continue;
        imported.insert(key);
        if (!insert(db, QUuid::createUuid().toRfc4122(), account, self, true, {}, descriptor->media, descriptor->local))
            return false;
    }
    return !read.lastError().isValid();
}

bool importUrlContent(QSqlDatabase legacy, QSqlDatabase db)
{
    // The first version of these mappings had no timestamps. They are only a cache.
    QSqlQuery read(legacy);
    if (!legacy.tables().contains(QStringLiteral("url_content")))
        return true;
    if (!read.exec(QStringLiteral("PRAGMA table_info(url_content)")))
        return false;
    bool hasTimestamp = false;
    while (read.next())
        hasTimestamp |= read.value(1).toString() == QLatin1String("updated");
    if (read.lastError().isValid())
        return false;
    if (!hasTimestamp)
        return true; // This known old schema had no expirable mappings.
    if (!read.exec(QStringLiteral("SELECT account_id,url_key,content_hash,updated FROM url_content")))
        return false;
    QSqlQuery write(db);
    write.prepare(QStringLiteral("INSERT OR IGNORE INTO url_content(account,url_key,content_hash,updated) "
                                 "VALUES(:account,:key,:content_hash,:updated)"));
    while (read.next()) {
        write.bindValue(QStringLiteral(":account"), read.value(0));
        write.bindValue(QStringLiteral(":key"), read.value(1));
        write.bindValue(QStringLiteral(":content_hash"), read.value(2));
        write.bindValue(QStringLiteral(":updated"), read.value(3));
        if (!write.exec())
            return false;
    }
    return !read.lastError().isValid();
}
}

QString FileSharingCatalog::Record::readableLocalPath() const
{
    const QFileInfo file(localPath);
    if (localPath.isEmpty() || !file.isFile() || !file.isReadable() || file.size() != localSize
        || file.lastModified().toMSecsSinceEpoch() != localModified)
        return {};
    return localPath;
}

FileSharingCatalog::FileSharingCatalog()
{
    const auto db = FileDatabase::connection();
    if (!db.isOpen())
        return;
    QSqlQuery query(db);
    query.prepare(QStringLiteral("DELETE FROM url_content WHERE updated < :cutoff"));
    query.bindValue(QStringLiteral(":cutoff"), QDateTime::currentSecsSinceEpoch() - UrlContentTtl);
    query.exec();
}

bool FileSharingCatalog::add(const PublicationId &id, const QString &account, const XMPP::Jid &announcer,
                             const MessageFileShares::FileShare &file)
{
    return addBatch({ { id, account, announcer, file } });
}

bool FileSharingCatalog::addBatch(const QList<Announcement> &announcements)
{
    if (announcements.isEmpty())
        return true;
    auto db = FileDatabase::connection();
    if (!db.isOpen() || !db.transaction())
        return false;
    bool ok = true;
    for (const auto &announcement : announcements) {
        const auto &file = announcement.file;
        if (announcement.id.isEmpty() || announcement.account.isEmpty()) {
            ok = false;
        } else if (file.hasContentHashes()) {
            ok = insert(db, announcement.id, announcement.account, announcement.announcer, false, {},
                        file.reference.mediaSharing(), {});
        } else if (const auto url = file.url(); url.isValid()) {
            XMPP::MediaSharing media;
            media.file.setDescription(file.description);
            media.sources.append(file.reference.uri());
            ok = insert(db, announcement.id, announcement.account, announcement.announcer, false,
                        MessageFileShares::urlIdentity(url).toString(), media, {});
        } else {
            ok = false;
        }
        if (!ok)
            break;
    }
    if (ok && db.commit())
        return true;
    db.rollback();
    return false;
}

bool FileSharingCatalog::remove(const QList<PublicationId> &ids)
{
    if (ids.isEmpty())
        return true;
    auto db = FileDatabase::connection();
    if (!db.isOpen() || !db.transaction())
        return false;
    QSqlQuery query(db);
    query.prepare(QStringLiteral("DELETE FROM publications WHERE id=:id AND serving=0"));
    bool ok = true;
    for (const auto &id : ids) {
        query.bindValue(QStringLiteral(":id"), id);
        if (!query.exec()) {
            ok = false;
            break;
        }
    }
    query.finish();
    if (ok && db.commit())
        return true;
    db.rollback();
    return false;
}

QList<FileSharingCatalog::PublicationId> FileSharingCatalog::missing(const QList<PublicationId> &ids,
                                                                     QSqlError                  *error) const
{
    const auto db = FileDatabase::connection();
    if (!db.isOpen()) {
        if (error)
            *error = QSqlError(QStringLiteral("File catalog is closed"), {}, QSqlError::ConnectionError);
        return {};
    }
    QSqlQuery query(db);
    query.prepare(QStringLiteral("SELECT 1 FROM publications WHERE id=:id"));
    QList<PublicationId> result;
    for (const auto &id : ids) {
        query.bindValue(QStringLiteral(":id"), id);
        if (!query.exec()) {
            if (error)
                *error = query.lastError();
            return {};
        }
        if (!query.next())
            result.append(id);
        if (query.lastError().isValid()) {
            if (error)
                *error = query.lastError();
            return {};
        }
        query.finish();
    }
    return result;
}

QList<FileSharingCatalog::PublicationId> FileSharingCatalog::announcementsAfter(const PublicationId &id, int limit,
                                                                                QSqlError *error) const
{
    const auto db = FileDatabase::connection();
    if (!db.isOpen()) {
        if (error)
            *error = QSqlError(QStringLiteral("File catalog is closed"), {}, QSqlError::ConnectionError);
        return {};
    }
    QSqlQuery query(db);
    query.prepare(QStringLiteral("SELECT id FROM publications WHERE id>:id AND serving=0 ORDER BY id LIMIT :limit"));
    query.bindValue(QStringLiteral(":id"), id.isEmpty() ? QByteArray(1, '\0') : id); // That is below any ID.
    query.bindValue(QStringLiteral(":limit"), limit);
    QList<PublicationId> result;
    if (query.exec())
        while (query.next())
            result.append(query.value(0).toByteArray());
    if (query.lastError().isValid()) {
        if (error)
            *error = query.lastError();
        return {};
    }
    return result;
}

std::optional<FileSharingCatalog::Record> FileSharingCatalog::find(const QString &account, const XMPP::Hash &hash) const
{
    const auto db = FileDatabase::connection();
    if (!db.isOpen() || account.isEmpty() || !hash.isValid() || hash.data().isEmpty())
        return {};
    QSqlQuery rows(db);
    rows.prepare(QStringLiteral(
        "SELECT p.id,p.announcer,p.descriptor,p.local_path,p.local_size,p.local_modified FROM publication_hashes h "
        "JOIN publications p ON p.id=h.publication_id "
        "WHERE h.algorithm=:algorithm AND h.digest=:digest AND p.account=:account "
        "AND p.legacy_hash=1 ORDER BY p.serving DESC,p.rowid"));
    rows.bindValue(QStringLiteral(":algorithm"), hash.stringType());
    rows.bindValue(QStringLiteral(":digest"), hash.data());
    rows.bindValue(QStringLiteral(":account"), account);
    if (rows.exec())
        if (auto record = merged(db, rows))
            return record;
    rows.prepare(QStringLiteral("SELECT id,announcer,descriptor,local_path,local_size,local_modified "
                                "FROM publications WHERE account=:account AND url_key=:key ORDER BY rowid"));
    rows.bindValue(QStringLiteral(":account"), account);
    rows.bindValue(QStringLiteral(":key"), hash.toString());
    if (!rows.exec())
        return {};
    auto record = merged(db, rows);
    if (record)
        record->urlOnly = true;
    return record;
}

bool FileSharingCatalog::serve(const QString &account, const XMPP::Jid &self, const XMPP::MediaSharing &media,
                               const QString &localPath, const PublicationId &id, ServingPolicy policy)
{
    using Encryption = XMPP::Jingle::EncryptionPolicy;
    const bool legacy = id.isEmpty();
    if (!policy.roomBare.isEmpty()) {
        const XMPP::Jid room(policy.roomBare);
        if (legacy || !room.isValid() || room.node().isEmpty() || room.bare() != policy.roomBare
            || !policy.recipientBare.isEmpty() || policy.encryption != Encryption::Required)
            return false;
    }
    if (!policy.recipientBare.isEmpty()) {
        const XMPP::Jid recipient(policy.recipientBare);
        if (legacy || !recipient.isValid() || recipient.node().isEmpty() || recipient.bare() != policy.recipientBare
            || policy.encryption != Encryption::Required)
            return false;
    }
    if (legacy && (policy.access != AccessScope::Public || policy.encryption != Encryption::Disabled))
        return false;
    if (!legacy && (id.size() != 16 || !self.isValid()))
        return false;
    auto db = FileDatabase::connection();
    if (!db.isOpen() || account.isEmpty() || !media.file.hasComputedHashes() || !db.transaction())
        return false;
    bool removed = false;
    if (legacy) {
        removed = removeServing(db, account, media.file.computedHashes());
    } else {
        QSqlQuery query(db);
        query.prepare(QStringLiteral("DELETE FROM publications WHERE serving=1 AND legacy_hash=0 "
                                     "AND account=:account AND id=:id"));
        query.bindValue(QStringLiteral(":account"), account);
        query.bindValue(QStringLiteral(":id"), id);
        removed = query.exec();
    }
    if (removed
        && insert(db, legacy ? QUuid::createUuid().toRfc4122() : id, account, self, true, {}, media,
                  localCopyOf(localPath, media.file), legacy, policy)
        && db.commit())
        return true;
    db.rollback();
    return false;
}

bool FileSharingCatalog::authorizeRoom(const QString &account, const PublicationId &id, const XMPP::Jid &room,
                                       const QStringList &recipients)
{
    if (account.isEmpty() || id.size() != 16 || !room.isValid() || room.node().isEmpty() || recipients.isEmpty())
        return false;
    for (const auto &bare : recipients) {
        const XMPP::Jid peer(bare);
        if (!peer.isValid() || peer.node().isEmpty() || peer.bare() != bare || bare == room.bare())
            return false;
    }
    // Single assignment. Retries and later affiliation changes cannot add readers.
    QSqlQuery query(FileDatabase::connection());
    query.prepare(QStringLiteral("UPDATE publications SET room_recipients=:readers WHERE id=:id AND account=:account "
                                 "AND room_bare=:room AND room_recipients IS NULL AND serving=1 AND legacy_hash=0 "
                                 "AND encryption_policy=2"));
    query.bindValue(QStringLiteral(":id"), id);
    query.bindValue(QStringLiteral(":account"), account);
    query.bindValue(QStringLiteral(":room"), room.bare());
    query.bindValue(QStringLiteral(":readers"),
                    QString::fromUtf8(QJsonDocument(QJsonArray::fromStringList(recipients)).toJson(QJsonDocument::Compact)));
    return query.exec() && query.numRowsAffected() == 1;
}

void FileSharingCatalog::stopServing(const QString &account, const PublicationId &id)
{
    if (account.isEmpty() || id.isEmpty())
        return;
    const auto db = FileDatabase::connection();
    if (!db.isOpen())
        return;
    QSqlQuery query(db);
    query.prepare(QStringLiteral("DELETE FROM publications WHERE serving=1 AND legacy_hash=0 "
                                 "AND account=:account AND id=:id"));
    query.bindValue(QStringLiteral(":account"), account);
    query.bindValue(QStringLiteral(":id"), id);
    query.exec();
}

void FileSharingCatalog::stopServing(const QString &account, const QList<XMPP::Hash> &hashes)
{
    const auto db = FileDatabase::connection();
    if (db.isOpen())
        removeServing(db, account, hashes);
}

bool FileSharingCatalog::isServed(const QString &account, const QList<XMPP::Hash> &hashes) const
{
    return bool(servedRecord(account, hashes));
}

std::optional<FileSharingCatalog::ServedRecord>
FileSharingCatalog::servedRecord(const QString &account, const QList<XMPP::Hash> &requested,
                                 const PublicationId &publicationId, const XMPP::Jid &peer) const
{
    const auto db = FileDatabase::connection();
    if (!db.isOpen() || account.isEmpty() || requested.isEmpty())
        return {};
    QSqlQuery query(db);
    query.prepare(
        QStringLiteral("SELECT p.id,p.descriptor,p.local_path,p.local_size,p.local_modified,"
                       "p.announcer,p.access_scope,p.encryption_policy,p.recipient_bare,p.room_bare,p.room_recipients FROM publication_hashes h "
                       "JOIN publications p ON p.id=h.publication_id "
                       "WHERE h.algorithm=:algorithm AND h.digest=:digest AND p.account=:account "
                       "AND p.serving=1 AND ")
        + (publicationId.isEmpty() ? QStringLiteral("p.legacy_hash=1")
                                   : QStringLiteral("p.legacy_hash=0 AND p.id=:publication"))
        + QStringLiteral(" ORDER BY p.rowid"));
    QSet<PublicationId> checked;
    for (const auto &hash : requested) {
        if (!hash.isValid() || hash.data().isEmpty())
            return {};
        query.bindValue(QStringLiteral(":algorithm"), hash.stringType());
        query.bindValue(QStringLiteral(":digest"), hash.data());
        query.bindValue(QStringLiteral(":account"), account);
        if (!publicationId.isEmpty())
            query.bindValue(QStringLiteral(":publication"), publicationId);
        if (!query.exec())
            return {};
        while (query.next()) {
            const auto id = query.value(0).toByteArray();
            if (checked.contains(id))
                continue;
            checked.insert(id);
            const auto access = AccessScope(query.value(6).toInt());
            if (!publicationId.isEmpty()) {
                const XMPP::Jid owner(query.value(5).toString());
                if (!peer.isValid() || !owner.isValid() || access == AccessScope::LinkOnly
                    || (access == AccessScope::SameServer && peer.domain() != owner.domain())
                    || (access != AccessScope::Public && access != AccessScope::SameServer))
                    continue;
            }
            QDomDocument doc;
            if (!parseXml(doc, query.value(1).toString()))
                continue;
            const File file(doc.documentElement());
            if (!file.isValid())
                continue;
            const auto known = file.computedHashes();
            if (std::all_of(requested.cbegin(), requested.cend(), [&known](const XMPP::Hash &value) {
                    return value.isValid() && !value.data().isEmpty() && known.contains(value);
                })) {
                ServedRecord record;
                record.id = id;
                record.policy.access = access;
                using Encryption = XMPP::Jingle::EncryptionPolicy;
                const int encryption = query.value(7).toInt();
                if (encryption < 0 || encryption > 2)
                    continue;
                record.policy.encryption = encryption == 2 ? Encryption::Required
                    : encryption == 1 ? Encryption::Preferred : Encryption::Disabled;
                record.policy.recipientBare = query.value(8).toString();
                if (!record.policy.recipientBare.isEmpty()
                    && (publicationId.isEmpty() || peer.bare() != record.policy.recipientBare
                        || record.policy.encryption != Encryption::Required))
                    continue;
                record.policy.roomBare = query.value(9).toString();
                if (!record.policy.roomBare.isEmpty()) {
                    if (publicationId.isEmpty() || !record.policy.recipientBare.isEmpty()
                        || record.policy.encryption != Encryption::Required || peer.node().isEmpty()
                        || !QJsonDocument::fromJson(query.value(10).toByteArray()).array().contains(QJsonValue(peer.bare())))
                        continue;
                }
                record.media.file    = file;
                record.localPath     = query.value(2).toString();
                record.localSize     = query.value(3).toLongLong();
                record.localModified = query.value(4).toLongLong();
                return record;
            }
        }
        if (query.lastError().isValid())
            return {};
        query.finish();
    }
    return {};
}

std::optional<XMPP::Hash> FileSharingCatalog::contentForUrl(const QString &account, const XMPP::Hash &urlIdentity) const
{
    const auto db = FileDatabase::connection();
    if (!db.isOpen() || account.isEmpty() || !urlIdentity.isValid())
        return {};
    QSqlQuery query(db);
    query.prepare(QStringLiteral("SELECT content_hash FROM url_content WHERE account=:account AND url_key=:key"));
    query.bindValue(QStringLiteral(":account"), account);
    query.bindValue(QStringLiteral(":key"), urlIdentity.toString());
    if (!query.exec() || !query.next())
        return {};
    const auto hash = XMPP::Hash::from(query.value(0).toString());
    return hash.isValid() ? std::optional<XMPP::Hash> { hash } : std::nullopt;
}

bool FileSharingCatalog::rememberUrlContent(const QString &account, const XMPP::Hash &urlIdentity,
                                            const XMPP::Hash &contentHash)
{
    const auto db = FileDatabase::connection();
    if (!db.isOpen() || account.isEmpty() || !urlIdentity.isValid() || !contentHash.isValid())
        return false;
    QSqlQuery query(db);
    query.prepare(QStringLiteral("INSERT OR REPLACE INTO url_content(account,url_key,content_hash,updated) "
                                 "VALUES(:account,:key,:content_hash,:updated)"));
    query.bindValue(QStringLiteral(":account"), account);
    query.bindValue(QStringLiteral(":key"), urlIdentity.toString());
    query.bindValue(QStringLiteral(":content_hash"), contentHash.toString());
    query.bindValue(QStringLiteral(":updated"), QDateTime::currentSecsSinceEpoch());
    return query.exec();
}

void FileSharingCatalog::forgetUrlContent(const QString &account, const XMPP::Hash &urlIdentity)
{
    const auto db = FileDatabase::connection();
    if (!db.isOpen() || account.isEmpty() || !urlIdentity.isValid())
        return;
    QSqlQuery query(db);
    query.prepare(QStringLiteral("DELETE FROM url_content WHERE account=:account AND url_key=:key"));
    query.bindValue(QStringLiteral(":account"), account);
    query.bindValue(QStringLiteral(":key"), urlIdentity.toString());
    query.exec();
}

bool FileSharingCatalog::importLegacy(const QString &path, const QHash<QString, XMPP::Jid> &accounts)
{
    auto db = FileDatabase::connection();
    if (!db.isOpen() || !db.transaction())
        return false;
    // This migration consumes an old serving decision exactly once per
    // profile, even if the rebuildable file database is later lost. Keeping
    // the completion marker outside that database prevents accidental re-sharing.
    const auto marker       = db.databaseName() + QStringLiteral(".publications-imported");
    const auto markImported = [&marker] {
        if (QFile::exists(marker))
            return true;
        QSaveFile file(marker);
        return file.open(QIODevice::WriteOnly) && file.commit();
    };
    QSqlQuery query(db);
    query.prepare(QStringLiteral("INSERT OR IGNORE INTO file_legacy_imports(partition) VALUES(:mark)"));
    query.bindValue(QStringLiteral(":mark"), legacyImportMark);
    if (!query.exec()) {
        db.rollback();
        return false;
    }
    if (query.numRowsAffected() < 1) {
        db.rollback();
        return markImported();
    }
    query.finish();

    bool ok = true;
    if (!QFile::exists(marker) && QFile::exists(path)) {
        const auto connection = QStringLiteral("psi-legacy-shared-files");
        {
            auto legacy = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
            legacy.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
            legacy.setDatabaseName(path);
            ok = legacy.open() && !legacy.tables().isEmpty() && importSharedFiles(legacy, db, accounts)
                && importUrlContent(legacy, db);
            if (!ok)
                qWarning() << "Cannot read the legacy shared file catalog:" << path << legacy.lastError().text();
            legacy.close();
        }
        QSqlDatabase::removeDatabase(connection);
    }
    if (ok && db.commit())
        return markImported();
    qWarning() << "Cannot import the legacy shared file catalog:" << db.lastError().text();
    db.rollback();
    return false;
}
