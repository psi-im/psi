// SPDX-License-Identifier: GPL-2.0-or-later
#include "contactsettings.h"
#include <QtTest>

using Profile = ContactSettings::RoomProfile;
using Life = ContactSettings::Lifetime;
class ContactSettingsTest : public QObject {
    Q_OBJECT
    const QString room = "room@conference.example.org";
private slots:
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
