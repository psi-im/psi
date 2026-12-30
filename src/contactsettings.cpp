// SPDX-License-Identifier: GPL-2.0-or-later
#include "contactsettings.h"

#include <QDataStream>
#include <QDebug>
#include <QFile>
#include <QIODevice>
#include <QDir>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <QtConcurrent/QtConcurrentRun>
#include <utility>

namespace {
using Life = ContactSettings::Lifetime;
const QString rttKey = QStringLiteral("rtt.sharing");
const QString profileKey = QStringLiteral("omemo.room-profile");

// Never share a Qt SQL handle between threads. Close after each batch.
struct Database {
    const QString name = QUuid::createUuid().toString();
    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
    ~Database()
    {
        db = QSqlDatabase();
        QSqlDatabase::removeDatabase(name);
    }
    QString open(const QString &file)
    {
        db.setDatabaseName(file);
        db.setConnectOptions(QStringLiteral("QSQLITE_BUSY_TIMEOUT=2000"));
        if (!db.open())
            return db.lastError().text();
        QSqlQuery query(db);
        for (auto sql : { "PRAGMA journal_mode=WAL", "PRAGMA synchronous=FULL",
                          "CREATE TABLE IF NOT EXISTS prefs(owner TEXT, name TEXT, jid TEXT, life INTEGER,"
                          " expires INTEGER, data BLOB, PRIMARY KEY(owner,name,jid)) WITHOUT ROWID" }) {
            if (!query.exec(QLatin1String(sql)))
                return query.lastError().text();
            query.finish();
        }
        return {};
    }
};

bool supported(const QVariant &v)
{
    switch (v.userType()) {
    case QMetaType::Bool:
    case QMetaType::Int:
    case QMetaType::UInt:
    case QMetaType::LongLong:
    case QMetaType::ULongLong:
    case QMetaType::Double:
    case QMetaType::QString:
    case QMetaType::QStringList:
    case QMetaType::QByteArray:
    case QMetaType::QDateTime:
        return true;
    default:
        return false;
    }
}
}

ContactSettings::ContactSettings(const QString &directory, const QString &accountId, QObject *parent) : QObject(parent)
{
    if (!accountId.isEmpty() && !directory.isEmpty()) {
        file_ = QDir(directory).filePath(QStringLiteral("contacts-%1.sqlite")
                                           .arg(QString::fromLatin1(accountId.toUtf8().toHex())));
    }
    timer_.setSingleShot(true);
    connect(&timer_, &QTimer::timeout, this, &ContactSettings::startWrite);
    connect(&worker_, &QFutureWatcher<QString>::finished, this, &ContactSettings::completeWrite);
    connect(&expiry_, &QTimer::timeout, this, [this] { prune(nullptr); });
    if (!file_.isEmpty() && QFile::exists(file_))
        load();
}

ContactSettings::~ContactSettings()
{
    if (!flush())
        qWarning("Could not flush contact settings");
}

void ContactSettings::load()
{
    Database connection;
    const auto error = connection.open(file_);
    QSqlQuery query(connection.db);
    if (!error.isEmpty() || !query.exec(QStringLiteral("SELECT owner,name,jid,life,expires,data FROM prefs"))) {
        qWarning() << "Cannot read contact settings" << error << query.lastError();
        return;
    }
    while (query.next()) {
        const Column column { query.value(0).toString(), query.value(1).toString() };
        const auto bare = query.value(2).toString();
        Entry entry;
        entry.lifetime = Life(query.value(3).toInt());
        entry.expires = query.value(4).toLongLong();
        QDataStream stream(query.value(5).toByteArray());
        stream.setVersion(QDataStream::Qt_5_15);
        stream >> entry.value;
        if (stream.status() != QDataStream::Ok || !supported(entry.value))
            continue;
        if (column.first.isEmpty()) {
            const int code = entry.value.toInt();
            if (column.second == profileKey && (code == int(RoomProfile::Legacy) || code == int(RoomProfile::Modern)))
                profiles_.insert(bare, RoomProfile(code));
            else if (column.second == rttKey && entry.lifetime == Life::Roster && entry.value.userType() == QMetaType::Int
                     && !entry.expires && (code == int(RttSharing::Enabled) || code == int(RttSharing::EncryptedOnly)))
                rtt_.insert(bare, RttSharing(code));
        } else {
            columns_[column].insert(bare, entry);
            rosterEntries_ += entry.lifetime == Life::Roster;
            if (entry.lifetime == Life::Expiring && !expiry_.isActive())
                expiry_.start(60000);
        }
    }
    if (expiry_.isActive())
        prune(nullptr);
}

void ContactSettings::setRttSharing(const QString &bare, RttSharing sharing)
{
    if (bare.isEmpty() || rttSharing(bare) == sharing)
        return;
    if (sharing == RttSharing::Off)
        rtt_.remove(bare);
    else
        rtt_.insert(bare, sharing);
    record({ { QStringLiteral(""), rttKey }, bare },
           sharing == RttSharing::Off ? Entry {} : Entry { int(sharing), Life::Roster });
    emit rttSharingChanged(bare);
}

void ContactSettings::setRoomProfile(const QString &bare, RoomProfile profile)
{
    if (bare.isEmpty() || roomProfile(bare) == profile)
        return;
    if (profile == RoomProfile::Default)
        profiles_.remove(bare);
    else
        profiles_.insert(bare, profile);
    record({ { QStringLiteral(""), profileKey }, bare },
           profile == RoomProfile::Default ? Entry {} : Entry { int(profile), Life::Persistent });
}

QVariant ContactSettings::value(const QString &owner, const QString &key, const QString &bare) const
{
    const auto column = columns_.constFind({ owner, key });
    if (column == columns_.cend())
        return {};
    const auto it = column->constFind(bare);
    if (it == column->cend() || (it->expires && it->expires <= QDateTime::currentMSecsSinceEpoch()))
        return {};
    return it->value;
}

bool ContactSettings::set(const QString &owner, const QString &key, const QString &bare, const QVariant &value,
                          Lifetime lifetime, qint64 expires)
{
    if (owner.isEmpty() || key.isEmpty() || bare.isEmpty() || (value.isValid() && !supported(value)))
        return false;
    if (lifetime != Life::Expiring)
        expires = 0;
    else if (expires <= QDateTime::currentMSecsSinceEpoch())
        return false;
    const Column column { owner, key };
    if (!value.isValid() && !columns_.contains(column))
        return true;
    auto &values = columns_[column];
    const auto old = values.value(bare);
    if (!old.value.isValid() && !value.isValid())
        return true;
    if (old.lifetime == lifetime && old.expires == expires && old.value.userType() == value.userType()
        && old.value == value)
        return true;
    const Entry entry { value, lifetime, expires };
    rosterEntries_ -= old.lifetime == Life::Roster;
    if (value.isValid()) {
        values.insert(bare, entry);
        rosterEntries_ += lifetime == Life::Roster;
        if (expires && !expiry_.isActive())
            expiry_.start(60000);
    } else {
        values.remove(bare);
        if (values.isEmpty())
            columns_.remove(column);
    }
    if ((value.isValid() && lifetime != Life::Session) || old.lifetime != Life::Session)
        record({ column, bare }, entry);
    else
        emit changed(owner, key, bare);
    return true;
}

void ContactSettings::rosterRemoved(const QString &bare)
{
    setRttSharing(bare, RttSharing::Off);
    if (!rosterEntries_)
        return;
    QList<Column> remove;
    for (auto it = columns_.cbegin(); it != columns_.cend(); ++it)
        if (it->value(bare).lifetime == Life::Roster)
            remove.append(it.key());
    for (const auto &column : remove)
        set(column.first, column.second, bare, {});
}

void ContactSettings::reconcileRoster(const QSet<QString> &members)
{
    const auto saved = rtt_.keys();
    for (const auto &bare : saved)
        if (!members.contains(bare))
            setRttSharing(bare, RttSharing::Off);
    prune(&members);
}

void ContactSettings::prune(const QSet<QString> *members)
{
    const auto now = QDateTime::currentMSecsSinceEpoch();
    QList<Row> remove;
    bool expiring = false;
    for (auto col = columns_.cbegin(); col != columns_.cend(); ++col) {
        for (auto it = col->cbegin(); it != col->cend(); ++it) {
            if ((it->expires && it->expires <= now)
                || (members && it->lifetime == Life::Roster && !members->contains(it.key())))
                remove.append(Row { col.key(), it.key() });
            else if (it->expires)
                expiring = true;
        }
    }
    if (!expiring)
        expiry_.stop();
    for (const auto &row : remove)
        set(row.first.first, row.first.second, row.second, {});
}

void ContactSettings::record(const Row &row, const Entry &entry)
{
    if (!file_.isEmpty()) {
        pending_.insert(row, entry);
        if (!timer_.isActive() && writing_.isEmpty())
            timer_.start(150);
    }
    emit changed(row.first.first, row.first.second, row.second);
}

QString ContactSettings::save(const QString &file, const Batch &batch)
{
    Database connection;
    const auto error = connection.open(file);
    if (!error.isEmpty())
        return error;
    auto &db = connection.db;
    if (!db.transaction())
        return db.lastError().text();
    QSqlQuery put(db), remove(db);
    if (!put.prepare(QStringLiteral("INSERT OR REPLACE INTO prefs VALUES(?,?,?,?,?,?)")))
        return put.lastError().text();
    if (!remove.prepare(QStringLiteral("DELETE FROM prefs WHERE owner=? AND name=? AND jid=?")))
        return remove.lastError().text();
    for (auto it = batch.cbegin(); it != batch.cend(); ++it) {
        const bool persist = it->value.isValid() && it->lifetime != Life::Session;
        auto &query = persist ? put : remove;
        query.bindValue(0, it.key().first.first);
        query.bindValue(1, it.key().first.second);
        query.bindValue(2, it.key().second);
        if (persist) {
            QByteArray bytes;
            QDataStream stream(&bytes, QIODevice::WriteOnly);
            stream.setVersion(QDataStream::Qt_5_15);
            stream << it->value;
            query.bindValue(3, int(it->lifetime));
            query.bindValue(4, it->expires);
            query.bindValue(5, bytes);
        }
        if (!query.exec())
            return query.lastError().text();
    }
    return db.commit() ? QString() : db.lastError().text();
}

void ContactSettings::startWrite()
{
    if (!writing_.isEmpty() || pending_.isEmpty())
        return;
    writing_.swap(pending_);
    worker_.setFuture(QtConcurrent::run([file = file_, batch = writing_] { return save(file, batch); }));
}

void ContactSettings::completeWrite()
{
    if (writing_.isEmpty())
        return;
    const auto error = worker_.result();
    if (!error.isEmpty()) {
        // A more recent edit must win over the failed batch.
        for (auto it = writing_.cbegin(); it != writing_.cend(); ++it)
            if (!pending_.contains(it.key()))
                pending_.insert(it.key(), it.value());
    }
    writing_.clear();
    if (!pending_.isEmpty())
        timer_.start(error.isEmpty() ? 150 : 2000);
    if (!error.isEmpty()) {
        qWarning() << "Contact settings write failed" << error;
        emit writeFailed(error);
    }
}

bool ContactSettings::flush()
{
    if (!writing_.isEmpty()) {
        worker_.waitForFinished();
        completeWrite();
    }
    timer_.stop();
    if (pending_.isEmpty())
        return true;
    startWrite();
    worker_.waitForFinished();
    completeWrite();
    return pending_.isEmpty();
}

void ContactSettings::discardAccount()
{
    timer_.stop();
    if (!writing_.isEmpty())
        worker_.waitForFinished();
    pending_.clear();
    writing_.clear();
    if (file_.isEmpty())
        return;
    for (const auto &suffix : { QStringLiteral("-wal"), QStringLiteral("-shm"), QStringLiteral("") })
        if (QFile::exists(file_ + suffix) && !QFile::remove(file_ + suffix))
            qWarning("Failed to remove account settings file");
    file_.clear();
}
