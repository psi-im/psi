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

#include <optional>

// Account-owned, GUI-thread only. Readers never touch a database or take a lock.
class ContactSettings final : public QObject {
    Q_OBJECT
public:
    enum class Lifetime { Session, Roster, Persistent, Expiring };
    enum class RttSharing : quint8 { Off, Enabled, EncryptedOnly };
    enum class RoomProfile : quint8 { Default, Modern, Legacy };

    ContactSettings(const QString &directory, const QString &accountId, QObject *parent = nullptr);
    ~ContactSettings() override;

    // Account XML must remain available for retry until this returns true.
    bool migrateAccount(const QMap<QString, QString> &methods, const QStringList &visible,
                        const QStringList &history, const QStringList &pgpOn, const QStringList &pgpOff);
    bool readFailed() const { return readFailed_; }
    bool needsOmemoImport() const { return !omemoImported_; }
    void importOmemo(const QSet<QString> &enabled, const QSet<QString> &disabled);

    enum class History { Default, Always, Never };
    History history(const QString &bare) const { return directHistory_.value(bare, History::Default); }
    void setHistory(const QString &bare, History policy);
    bool logDirect(const QString &bare, bool accountDefault) const
    {
        const auto policy = history(bare);
        return policy == History::Default ? accountDefault : policy == History::Always;
    }

    enum class AutoJoin { Server, OnlyHere, ExceptHere };
    struct Bookmark {
        AutoJoin policy = AutoJoin::Server;
        QString nick;
    };
    bool migrateBookmarks(const QHash<QString, QString> &local, const QSet<QString> &ignored);
    Bookmark bookmark(const QString &room) const { return bookmarks_.value(room); }
    bool setBookmark(const QString &room, AutoJoin policy, const QString &nick = {});

    bool alwaysVisible(const QString &bare) const { return visible_.contains(bare); }
    void setAlwaysVisible(const QString &bare, bool visible);
    bool keepRoomOnline(const QString &room) const { return onlineRooms_.contains(room); }
    void setKeepRoomOnline(const QString &room, bool enabled);
    bool historyEnabled(const QString &room) const { return history_.contains(room); }
    void setHistoryEnabled(const QString &room, bool enabled);
    std::optional<QString> encryptionMethod(const QString &bare) const;
    bool setEncryptionMethod(const QString &bare, const QString &method);
    bool pgpEnabled(const QString &bare, bool defaultOn) const;
    bool omemoEnabled(const QString &bare, bool defaultOn) const;

    bool autoJid(const QString &bare, bool inherited) const { return autoJid_.value(bare, inherited); }
    void setAutoJid(const QString &bare, bool enabled, bool inherited);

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
    bool hasRosterSettings() const { return rosterEntries_ != 0 || !rtt_.isEmpty() || !visible_.isEmpty() || !autoJid_.isEmpty(); }
    bool flush();
    void discardAccount();

signals:
    void roomPresenceChanged(const QString &room);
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
    void clearAutoJid(const QString &bare);
    void startWrite();
    void completeWrite();
    void prune(const QSet<QString> *members);
    void record(const Row &row, const Entry &entry);

    void setFlag(QSet<QString> &column, const QString &key, const QString &bare, bool enabled, Lifetime life);
    void importFlags(const QHash<QString, quint8> &flags, const QString &key);
    QHash<QString, History> directHistory_;
    QHash<QString, Bookmark> bookmarks_;
    bool bookmarksImported_ = false;
    bool accountImported_ = false;
    bool omemoImported_ = false;
    bool readFailed_ = false;
    QSet<QString> visible_, history_, onlineRooms_;
    QHash<QString, QString> methods_;
    QHash<QString, quint8> pgp_, omemo_;
    QString file_;
    QHash<QString, bool> autoJid_;
    QHash<QString, RttSharing> rtt_;
    QHash<QString, RoomProfile> profiles_;
    QHash<Column, QHash<QString, Entry>> columns_;
    int rosterEntries_ = 0;
    QTimer timer_, expiry_;
    Batch pending_, writing_;
    QFutureWatcher<QString> worker_;
};
