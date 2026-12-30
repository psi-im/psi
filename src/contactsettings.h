// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QDateTime>
#include <QFutureWatcher>
#include <QHash>
#include <QMap>
#include <QSet>
#include <QString>
#include <QTimer>
#include <QVariant>

// Account-owned, GUI-thread only. Readers never touch a database or take a lock.
class ContactSettings final : public QObject {
    Q_OBJECT
public:
    enum class Lifetime { Session, Roster, Persistent, Expiring };
    enum class RttSharing : quint8 { Off, Enabled, EncryptedOnly };
    enum class RoomProfile : quint8 { Default, Modern, Legacy };

    ContactSettings(const QString &directory, const QString &accountId, QObject *parent = nullptr);
    ~ContactSettings() override;

    RttSharing rttSharing(const QString &bare) const { return rtt_.value(bare, RttSharing::Off); }
    void setRttSharing(const QString &bare, RttSharing sharing);

    RoomProfile roomProfile(const QString &bare) const { return profiles_.value(bare, RoomProfile::Default); }
    void setRoomProfile(const QString &bare, RoomProfile profile);

    QVariant value(const QString &owner, const QString &key, const QString &bare) const;
    // An invalid QVariant removes the override. Expiration is UTC milliseconds since epoch.
    bool set(const QString &owner, const QString &key, const QString &bare, const QVariant &value,
             Lifetime lifetime = Lifetime::Roster, qint64 expires = 0);
    void rosterRemoved(const QString &bare);
    void reconcileRoster(const QSet<QString> &members);
    bool hasRosterSettings() const { return rosterEntries_ != 0 || !rtt_.isEmpty(); }
    bool flush();
    void discardAccount();

signals:
    void rttSharingChanged(const QString &bare);
    void changed(const QString &owner, const QString &key, const QString &bare);
    void writeFailed(const QString &error);

private:
    struct Entry {
        QVariant value;
        Lifetime lifetime = Lifetime::Session;
        qint64 expires = 0;
    };
    using Column = QPair<QString, QString>;
    using Row = QPair<Column, QString>;
    using Batch = QMap<Row, Entry>;
    static QString save(const QString &file, const Batch &batch);
    void load();
    void startWrite();
    void completeWrite();
    void prune(const QSet<QString> *members);
    void record(const Row &row, const Entry &entry);

    QString file_;
    QHash<QString, RttSharing> rtt_;
    QHash<QString, RoomProfile> profiles_;
    QHash<Column, QHash<QString, Entry>> columns_;
    int rosterEntries_ = 0;
    QTimer timer_, expiry_;
    Batch pending_, writing_;
    QFutureWatcher<QString> worker_;
};
