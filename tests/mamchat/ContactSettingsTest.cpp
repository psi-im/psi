// SPDX-License-Identifier: GPL-2.0-or-later
#include "contactsettings.h"
#include "historyhints.h"
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QtTest>

using Profile = ContactSettings::RoomProfile;
using Life = ContactSettings::Lifetime;
class ContactSettingsTest : public QObject {
    Q_OBJECT
    const QString room = "room@conference.example.org";
private slots:
    void directHistory()
    {
        QTemporaryDir dir;
        using Policy = ContactSettings::History;
        const QString peer = "bob@example.org";
        {
            ContactSettings s(dir.path(), "a");
            QVERIFY(s.logDirect(peer, true));
            QVERIFY(!s.logDirect(peer, false));
            s.setHistory(peer, Policy::Never);
            s.setHistory("other", Policy::Always);
            s.rosterRemoved(peer);
            s.reconcileRoster({});
            QVERIFY(s.flush());
        }
        {
            ContactSettings s(dir.path(), "a"), other(dir.path(), "b");
            QVERIFY(!s.logDirect(peer, true));
            QVERIFY(s.logDirect("other", false));
            QVERIFY(other.logDirect(peer, true));
            s.setHistory(peer, Policy::Default);
            QVERIFY(s.flush());
        }
        ContactSettings s(dir.path(), "a");
        QCOMPARE(s.history(peer), Policy::Default);
    }

    void outgoingHistoryHints()
    {
        QDomDocument doc;
        auto stanza = doc.createElement("message");
        doc.appendChild(stanza);
        const QString ns = "urn:xmpp:hints";
        stanza.appendChild(doc.createElementNS(ns, "store"));
        stanza.appendChild(doc.createElementNS("other", "store"));
        stanza.appendChild(doc.createElementNS(ns, "no-copy"));
        stanza.appendChild(doc.createElementNS("urn:xmpp:omemo:2", "encrypted"));
        HistoryHints::avoidArchiving(stanza);
        HistoryHints::avoidArchiving(stanza);
        QCOMPARE(doc.elementsByTagNameNS(ns, "store").count(), 0);
        QCOMPARE(doc.elementsByTagNameNS(ns, "no-permanent-store").count(), 1);
        QCOMPARE(doc.elementsByTagNameNS(ns, "no-copy").count(), 1);
        QCOMPARE(doc.elementsByTagNameNS("other", "store").count(), 1);
        QCOMPARE(doc.elementsByTagNameNS("urn:xmpp:omemo:2", "encrypted").count(), 1);
        auto stronger = doc.createElement("message");
        auto hint = doc.createElement("no-store");
        hint.setAttribute("xmlns", ns);
        stronger.appendChild(hint);
        HistoryHints::avoidArchiving(stronger);
        QCOMPARE(stronger.childNodes().count(), 1);
        QCOMPARE(stronger.firstChildElement().tagName(), QString("no-store"));
    }

    void automaticResourceSelection()
    {
        QTemporaryDir dir;
        const QString a = "a@example.org", b = "b@example.org";
        {
            ContactSettings s(dir.path(), "a");
            QVERIFY(s.autoJid(a, true));
            QVERIFY(!s.autoJid(a, false));
            s.setAutoJid(a, false, true);
            s.setAutoJid(b, true, false);
            QVERIFY(s.hasRosterSettings());
            QVERIFY(s.flush());
        }
        {
            ContactSettings s(dir.path(), "a"), other(dir.path(), "b");
            QVERIFY(!s.autoJid(a, true));
            QVERIFY(other.autoJid(a, true));
            QVERIFY(s.autoJid(b, false));
            s.reconcileRoster({ a });
            QVERIFY(!s.autoJid(b, false));
            s.setAutoJid(a, true, true);
            QVERIFY(!s.hasRosterSettings());
            QVERIFY(!s.autoJid(a, false));
            s.setAutoJid(b, true, false);
            s.rosterRemoved(b);
            QVERIFY(s.flush());
        }
        ContactSettings s(dir.path(), "a");
        QVERIFY(!s.hasRosterSettings());
    }

    void localBookmarks()
    {
        QTemporaryDir dir;
        using Join = ContactSettings::AutoJoin;
        const QString second = "second@example.org", third = "third@example.org";
        const QString nick = QString::fromUtf8("Nick / ☕");
        const auto migrate = [&](ContactSettings &s) {
            return s.migrateBookmarks({ { room, nick }, { second, {} } }, { room, third });
        };
        {
            ContactSettings s(dir.path(), "a");
            QVERIFY(s.migrateAccount({}, {}, { room }, {}, {}));
        }
        {
            ContactSettings s(dir.path(), "a");
            QVERIFY(migrate(s));
            s.reconcileRoster({});
            QVERIFY(s.historyEnabled(room));
        }
        {
            ContactSettings s(dir.path(), "a");
            QCOMPARE(s.bookmark(room).policy, Join::OnlyHere);
            QCOMPARE(s.bookmark(room).nick, nick);
            QCOMPARE(s.bookmark(second).policy, Join::OnlyHere);
            QVERIFY(s.bookmark(second).nick.isEmpty());
            QCOMPARE(s.bookmark(third).policy, Join::ExceptHere);
            QVERIFY(!s.setBookmark(room, Join::OnlyHere, nick));
            QVERIFY(s.setBookmark(room, Join::OnlyHere, "Edited"));
            QVERIFY(s.setBookmark(second, Join::ExceptHere));
            QVERIFY(s.setBookmark(third, Join::Server));
            QVERIFY(s.flush());
        }
        {
            ContactSettings s(dir.path(), "a");
            QVERIFY(migrate(s)); // Simulate stale XML after a committed migration.
            QCOMPARE(s.bookmark(room).nick, QString("Edited"));
            QCOMPARE(s.bookmark(second).policy, Join::ExceptHere);
            QCOMPARE(s.bookmark(third).policy, Join::Server);
        }
        ContactSettings other(dir.path(), "b");
        QCOMPARE(other.bookmark(room).policy, Join::Server);
    }

    void migrateAndReopen()
    {
        QTemporaryDir dir;
        const QString bob = "bob@example.org", carol = "carol@example.org", dave = "dave@example.org";
        const QMap<QString, QString> methods { { bob, QString() }, { room, "omemo" }, { carol, "missing-plugin" } };
        const auto migrate = [&](ContactSettings &s) {
            return s.migrateAccount(methods, { bob, carol, bob }, { room }, { bob, dave }, { dave });
        };
        {
            ContactSettings s(dir.path(), "alice");
            s.setRoomProfile(room, Profile::Legacy);
            s.setRttSharing(bob, ContactSettings::RttSharing::Enabled);
            QVERIFY(s.flush());
        }
        {
            ContactSettings s(dir.path(), "alice");
            QVERIFY(migrate(s));
            QVERIFY(s.alwaysVisible(bob));
            QVERIFY(s.alwaysVisible(carol));
            QVERIFY(s.historyEnabled(room));
            QCOMPARE(s.roomProfile(room), Profile::Legacy);
            QCOMPARE(s.rttSharing(bob), ContactSettings::RttSharing::Enabled);
            s.importOmemo({ bob, dave }, { carol, dave });
            QVERIFY(s.flush());
        }
        {
            ContactSettings s(dir.path(), "alice");
            QVERIFY(!s.needsOmemoImport());
            QVERIFY(s.encryptionMethod(bob).has_value());
            QVERIFY(s.encryptionMethod(bob)->isEmpty());
            QVERIFY(!s.encryptionMethod(dave));
            QCOMPARE(s.encryptionMethod(carol).value(), QString("missing-plugin"));
            QCOMPARE(s.encryptionMethod(room).value(), QString("omemo"));
            // Even conflicting historical lists retain their exact precedence.
            QVERIFY(s.pgpEnabled(dave, false));
            QVERIFY(!s.pgpEnabled(dave, true));
            QVERIFY(s.omemoEnabled(dave, true));
            QVERIFY(s.omemoEnabled(dave, false));
            QVERIFY(!s.omemoEnabled(carol, true));
            QVERIFY(s.omemoEnabled("unlisted", true));
            QVERIFY(!s.omemoEnabled("unlisted", false));
            s.rosterRemoved(bob);
            s.reconcileRoster({});
            QVERIFY(!s.alwaysVisible(bob));
            QVERIFY(!s.alwaysVisible(carol));
            QVERIFY(s.encryptionMethod(bob).has_value());
            QVERIFY(s.historyEnabled(room));
            s.setHistoryEnabled(room, false);
            QVERIFY(s.setEncryptionMethod(room, QString()));
            QVERIFY(!s.setEncryptionMethod(room, QString()));
            QVERIFY(s.flush());
        }
        // Crash after SQLite commit but before accounts.xml was rewritten.
        ContactSettings s(dir.path(), "alice");
        QVERIFY(migrate(s));
        QVERIFY(!s.alwaysVisible(bob));
        QVERIFY(!s.alwaysVisible(carol));
        QVERIFY(!s.historyEnabled(room));
        QVERIFY(s.encryptionMethod(room).value().isEmpty());
        ContactSettings other(dir.path(), "other");
        QVERIFY(!other.encryptionMethod(room));
        QVERIFY(!other.pgpEnabled(bob, false));
    }

    void unreadableDatabaseRejectsStaleXml()
    {
        QTemporaryDir dir;
        QFile db(dir.filePath("contacts-61.sqlite")); // hex ID of "a"
        QVERIFY(db.open(QIODevice::WriteOnly));
        QVERIFY(db.write("broken database") > 0);
        db.close();
        ContactSettings s(dir.path(), "a");
        QVERIFY(s.readFailed());
        QVERIFY(!s.migrateBookmarks({ { room, "nick" } }, {}));
        QVERIFY(!s.migrateAccount({ { room, QString() } }, {}, {}, {}, {}));
        QVERIFY(!s.encryptionMethod(room));
        QVERIFY(s.setEncryptionMethod(room, "omemo"));
        QCOMPARE(s.encryptionMethod(room).value(), QString("omemo"));
    }

    void failedImportDoesNotCommitMarker()
    {
        QTemporaryDir dir;
        const QString peer = "user@example.org";
        const auto migrate = [&](ContactSettings &s) {
            return s.migrateAccount({ { peer, "omemo" } }, { peer }, {}, {}, {});
        };
        {
            ContactSettings seed(dir.path(), "account");
            seed.setRoomProfile(room, Profile::Modern);
            QVERIFY(seed.flush());
        }
        const auto path = dir.filePath(QDir(dir.path()).entryList({ "*.sqlite" }, QDir::Files).first());
        const auto connection = QStringLiteral("reject-contact-migration");
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", connection);
            db.setDatabaseName(path);
            QVERIFY(db.open());
            QSqlQuery q(db);
            QVERIFY(q.exec("CREATE TRIGGER reject_visible BEFORE INSERT ON prefs WHEN NEW.name='roster.always-visible' "
                           "BEGIN SELECT RAISE(ABORT,'simulate full disk'); END"));
            {
                ContactSettings s(dir.path(), "account");
                QVERIFY(!migrate(s)); // The caller must retain XML.
                QVERIFY(s.alwaysVisible(peer));
                QCOMPARE(s.encryptionMethod(peer).value(), QString("omemo"));
            }
            QVERIFY(q.exec("SELECT COUNT(*) FROM prefs"));
            QVERIFY(q.next());
            QCOMPARE(q.value(0).toInt(), 1);
            q.finish();
            QVERIFY(q.exec("DROP TRIGGER reject_visible"));
        }
        QSqlDatabase::removeDatabase(connection);
        ContactSettings retry(dir.path(), "account");
        QVERIFY(migrate(retry));
        ContactSettings reopened(dir.path(), "account");
        QVERIFY(reopened.alwaysVisible(peer));
        QCOMPARE(reopened.encryptionMethod(peer).value(), QString("omemo"));
        QCOMPARE(reopened.roomProfile(room), Profile::Modern);
    }

    void accountAndRoomIsolation()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        {
            ContactSettings alice(dir.path(), "alice");
            ContactSettings bob(dir.path(), "bob");
            QCOMPARE(alice.roomProfile(room), Profile::Default);
            QVERIFY(QDir(dir.path()).entryList(QDir::Files).isEmpty());
            alice.setRoomProfile(room, Profile::Legacy);
            bob.setRoomProfile(room, Profile::Modern);
            alice.setRoomProfile("second@example.org", Profile::Modern);
            alice.rosterRemoved(room);
            QCOMPARE(alice.roomProfile(room), Profile::Legacy);
            QVERIFY(alice.flush());
        }
        {
            ContactSettings alice(dir.path(), "alice");
            ContactSettings bob(dir.path(), "bob");
            QCOMPARE(alice.roomProfile(room), Profile::Legacy);
            QCOMPARE(alice.roomProfile("second@example.org"), Profile::Modern);
            QCOMPARE(bob.roomProfile(room), Profile::Modern);
            alice.setRoomProfile(room, Profile::Default);
            bob.discardAccount();
        }
        ContactSettings alice(dir.path(), "alice");
        ContactSettings bob(dir.path(), "bob");
        QCOMPARE(alice.roomProfile(room), Profile::Default);
        QCOMPARE(bob.roomProfile(room), Profile::Default);
    }

    void rttRosterReconciliation()
    {
        using Sharing = ContactSettings::RttSharing;
        QTemporaryDir dir;
        {
            ContactSettings s(dir.path(), "alice");
            s.setRttSharing("bob@example.org", Sharing::Enabled);
            s.setRttSharing("carol@example.org", Sharing::EncryptedOnly);
            s.setRoomProfile(room, Profile::Legacy);
        }
        ContactSettings s(dir.path(), "alice");
        ContactSettings other(dir.path(), "other");
        QCOMPARE(other.rttSharing("bob@example.org"), Sharing::Off);
        QVERIFY(s.hasRosterSettings());
        QSignalSpy changes(&s, &ContactSettings::rttSharingChanged);
        s.reconcileRoster({ "carol@example.org" });
        QCOMPARE(changes.size(), 1);
        QCOMPARE(s.rttSharing("bob@example.org"), Sharing::Off);
        QCOMPARE(s.rttSharing("carol@example.org"), Sharing::EncryptedOnly);
        QCOMPARE(s.roomProfile(room), Profile::Legacy);
        QVERIFY(s.flush());
        ContactSettings reopened(dir.path(), "alice");
        QCOMPARE(reopened.rttSharing("bob@example.org"), Sharing::Off);
        QCOMPARE(reopened.rttSharing("carol@example.org"), Sharing::EncryptedOnly);
    }

    void lifetimes()
    {
        QTemporaryDir dir;
        {
            ContactSettings s(dir.path(), "account");
            QVERIFY(s.set("a", "key", room, false));
            QVERIFY(s.set("b", "key", room, 42, Life::Persistent));
            QVERIFY(s.set("a", "session", room, true, Life::Session));
            QVERIFY(s.set("a", "expired", room, true, Life::Expiring, QDateTime::currentMSecsSinceEpoch() + 25));
            QVERIFY(s.set("a", "key", "other", true));
            QVERIFY(s.flush());
            QTest::qWait(30);
            QVERIFY(!s.value("a", "expired", room).isValid());
        }
        ContactSettings s(dir.path(), "account");
        QVERIFY(!s.value("a", "session", room).isValid());
        QVERIFY(!s.value("a", "expired", room).isValid());
        QCOMPARE(s.value("a", "key", room), QVariant(false));
        s.reconcileRoster({ room });
        QVERIFY(!s.value("a", "key", "other").isValid());
        QVERIFY(s.hasRosterSettings());
        s.rosterRemoved(room);
        QVERIFY(!s.hasRosterSettings());
        QVERIFY(!s.value("a", "key", room).isValid());
        QCOMPARE(s.value("b", "key", room).toInt(), 42);
    }

    void overridesAndNotifications()
    {
        QTemporaryDir dir;
        ContactSettings s(dir.path(), "account");
        QSignalSpy changes(&s, &ContactSettings::changed);
        QVERIFY(s.set("a", "test", room, 42, Life::Session));
        QVERIFY(s.set("a", "test", room, 42, Life::Session));
        QCOMPARE(changes.size(), 1);
        QVERIFY(s.set("a", "test", room, {}));
        QVERIFY(s.flush());
        QVERIFY(QDir(dir.path()).entryList(QDir::Files).isEmpty());
        QVERIFY(s.set("a", "test", room, 42, Life::Persistent));
        QVERIFY(s.flush());
        QVERIFY(s.set("a", "test", room, 43, Life::Session));
        QVERIFY(s.flush());
        ContactSettings copy(dir.path(), "account");
        QVERIFY(!copy.value("a", "test", room).isValid());
        QCOMPARE(s.value("a", "test", room).toInt(), 43);
    }

    void retryAndCoalesce()
    {
        QTemporaryDir dir;
        const QString path = dir.filePath("missing");
        ContactSettings s(path, "account");
        QSignalSpy failures(&s, &ContactSettings::writeFailed);
        s.setRoomProfile(room, Profile::Legacy);
        QTRY_VERIFY(!failures.isEmpty());
        QVERIFY(QDir().mkpath(path));
        s.setRoomProfile(room, Profile::Modern);
        QVERIFY(s.flush());
        ContactSettings read(path, "account");
        QCOMPARE(read.roomProfile(room), Profile::Modern);
    }
};
QTEST_GUILESS_MAIN(ContactSettingsTest)
#include "ContactSettingsTest.moc"
