// SPDX-License-Identifier: GPL-2.0-or-later
#include "omemodevicedecision.h"
#include "omemodiagnostics.h"
#include "psiomemostorage.h"

#include <iris/xmpp_client.h>
#include <iris/xmpp_omemo.h>

#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QtCrypto>
#include <QtTest>

using namespace XMPP;

namespace {
const Jid          Peer(QStringLiteral("contact@example.test"));
const QString      Account(QStringLiteral("test-account"));
constexpr uint32_t DeviceId = 42;

// Montgomery basepoint, and its canonical Edwards encoding used for trust.
const QByteArray StoredKey = QByteArray::fromHex("0509") + QByteArray(31, '\0');
const QByteArray Identity  = QByteArray::fromHex("5866666666666666666666666666666666666666666666666666666666666666");

OmemoStorage::Device device()
{
    OmemoStorage::Device result;
    for (auto protocol : { OmemoProtocol::Legacy, OmemoProtocol::Omemo2 }) {
        auto &state   = result.protocols[protocol];
        state.keyId   = StoredKey;
        state.session = protocol == OmemoProtocol::Legacy ? QByteArray("legacy-session") : QByteArray("modern-session");
    }
    return result;
}

void checkDeviceTrust(PsiOmemoStorage &storage, EncryptionTrustLevel expected)
{
    Client          client;
    OmemoEncryption omemo(&client, &storage, &storage);
    const auto      devices = omemo.devices(Peer);
    QCOMPARE(devices.size(), 2);
    for (const auto &info : devices) {
        QCOMPARE(info.identityKey, Identity);
        QCOMPARE(info.trust, expected);
    }
}
}

class OmemoStorageTest : public QObject {
    Q_OBJECT
private slots:
    void legacyPolicyImport()
    {
        QTemporaryDir dir;
        PsiOmemoStorage storage(dir.path(), Account);
        QVERIFY(storage.isOpen());
        const auto connection = QStringLiteral("seed-legacy-omemo-policy");
        {
            auto db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
            db.setDatabaseName(dir.filePath(QStringLiteral("omemo-%1.sqlite").arg(Account)));
            QVERIFY(db.open());
            QSqlQuery query(db);
            QVERIFY(query.exec(QStringLiteral("INSERT INTO enabled_buddies VALUES ('on@example.org/desktop')")));
            QVERIFY(query.exec(QStringLiteral("INSERT INTO disabled_buddies VALUES ('off@example.org')")));
        }
        QSqlDatabase::removeDatabase(connection);
        QSet<QString> enabled, disabled;
        QVERIFY(storage.readLegacyPreferences(enabled, disabled));
        QCOMPARE(enabled, QSet<QString> { QStringLiteral("on@example.org") });
        QCOMPARE(disabled, QSet<QString> { QStringLiteral("off@example.org") });
    }

    void diagnosticsKeepOnlyRecentWarnings()
    {
        PsiOmemo::Diagnostics log;
        log.append(QStringLiteral("old warning"));
        for (int i = 0; i < PsiOmemo::Diagnostics::MaxEntries; ++i)
            log.append(QStringLiteral("device %1\nfailed").arg(i));
        QCOMPARE(log.entries().size(), PsiOmemo::Diagnostics::MaxEntries);
        QVERIFY(log.entries().first().endsWith(QStringLiteral("device 0 failed")));
        const auto line = log.append(QString(10000, QLatin1Char('x')));
        QCOMPARE(line.size(), PsiOmemo::Diagnostics::MaxLength);
        QCOMPARE(log.entries().last(), line);
        QVERIFY(log.entries().first().endsWith(QStringLiteral("device 1 failed")));
    }

#ifdef IRIS_OMEMO_BATCH_STORAGE
    void batchIsAtomicAcrossDevicesAndProfiles()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        PsiOmemoStorage storage(dir.path(), Account);
        QVERIFY(storage.addDevice(Peer.bare(), DeviceId, device()));
        auto updated = device();
        updated.protocols[OmemoProtocol::Omemo2].session = QByteArray("advanced");
        updated.protocols[OmemoProtocol::Legacy].session = QByteArray("legacy-advanced");
        const QList<OmemoBatchStorage::Update> updates {
            { Peer.bare(), DeviceId, updated }, { Peer.bare(), DeviceId + 1, updated }
        };
        const auto connection = QStringLiteral("reject-second-device");
        {
            auto db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
            db.setDatabaseName(dir.filePath(QStringLiteral("omemo-%1.sqlite").arg(Account)));
            QVERIFY(db.open());
            QSqlQuery query(db);
            QVERIFY(query.exec(QStringLiteral("CREATE TRIGGER reject_second BEFORE INSERT ON omemo_protocol_state "
                                              "WHEN NEW.device_id = 43 BEGIN SELECT RAISE(ABORT, 'test'); END")));
            QVERIFY(!storage.storeDevices(updates));
            const auto before = storage.allData().devices.value(Peer.bare());
            QCOMPARE(before.size(), 1);
            const auto profiles = before.value(DeviceId).protocols;
            QCOMPARE(profiles.value(OmemoProtocol::Omemo2).session, QByteArray("modern-session"));
            QCOMPARE(profiles.value(OmemoProtocol::Legacy).session, QByteArray("legacy-session"));
            QVERIFY(query.exec(QStringLiteral("DROP TRIGGER reject_second")));
        }
        QSqlDatabase::removeDatabase(connection);
        QVERIFY(storage.storeDevices(updates));
        const auto after = storage.allData().devices.value(Peer.bare());
        QCOMPARE(after.size(), 2);
        for (const auto &record : after) {
            QCOMPARE(record.protocols.value(OmemoProtocol::Omemo2).session, QByteArray("advanced"));
            QCOMPARE(record.protocols.value(OmemoProtocol::Legacy).session, QByteArray("legacy-advanced"));
        }
    }
#endif
#ifdef IRIS_OMEMO_SIGNED_PREKEY_RETIREMENT
    void signedPreKeyRetirementSurvivesMigrationAndRestart()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto created = QDateTime::currentDateTimeUtc().addDays(-30);
        const auto retired = created.addDays(20);
        const auto connection = QStringLiteral("signed-prekey-retirement-migration");
        {
            auto db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
            db.setDatabaseName(dir.filePath(QStringLiteral("omemo-%1.sqlite").arg(Account)));
            QVERIFY(db.open());
            QSqlQuery query(db);
            QVERIFY(query.exec(QStringLiteral("CREATE TABLE omemo_signed_pre_key_store "
                                              "(id INTEGER NOT NULL PRIMARY KEY, created_at TEXT, data BLOB NOT NULL)")));
            query.prepare(QStringLiteral("INSERT INTO omemo_signed_pre_key_store VALUES (1, ?, ?)"));
            query.addBindValue(created.toString(Qt::ISODateWithMs));
            query.addBindValue(QByteArray("old-key"));
            QVERIFY(query.exec());
        }
        QSqlDatabase::removeDatabase(connection);
        {
            PsiOmemoStorage storage(dir.path(), Account);
            QVERIFY(storage.isOpen());
            auto pair = storage.allData().signedPreKeyPairs.value(1);
            QCOMPARE(pair.creationDate, created);
            QCOMPARE(pair.data, QByteArray("old-key"));
            QVERIFY(!pair.retiredAt.isValid());
            pair.retiredAt = retired;
            QVERIFY(storage.addSignedPreKeyPair(1, pair));
            QVERIFY(storage.addSignedPreKeyPair(2, { retired, QByteArray("active-key"), {} }));
        }
        {
            PsiOmemoStorage storage(dir.path(), Account);
            QVERIFY(storage.isOpen());
            const auto data = storage.allData();
            QCOMPARE(data.signedPreKeyPairs.value(1).retiredAt, retired);
            QCOMPARE(data.signedPreKeyPairs.value(1).creationDate, created);
            QCOMPARE(data.signedPreKeyPairs.value(1).data, QByteArray("old-key"));
            QVERIFY(!data.signedPreKeyPairs.value(2).retiredAt.isValid());
            QVERIFY(storage.removeSignedPreKeyPair(1));
        }
        PsiOmemoStorage storage(dir.path(), Account);
        QVERIFY(!storage.allData().signedPreKeyPairs.contains(1));
        QVERIFY(storage.allData().signedPreKeyPairs.contains(2));
    }
#endif
    void historicalIdentityRequiresOwnershipCheck()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        {
            PsiOmemoStorage         storage(dir.path(), Account);
            OmemoStorage::OwnDevice own;
            own.id                  = DeviceId;
            own.publicIdentityKey   = StoredKey;
            own.privateIdentityKey  = QByteArray(32, 's');
            own.registeredProtocols = OmemoProtocol::Legacy;
            QVERIFY(storage.setOwnDevice(own));
        }
        const auto connection = QStringLiteral("historical-omemo-storage-test");
        {
            auto db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
            db.setDatabaseName(dir.filePath(QStringLiteral("omemo-%1.sqlite").arg(Account)));
            QVERIFY(db.open());
            QSqlQuery query(db);
            QVERIFY(query.exec(QStringLiteral(
                "DELETE FROM simple_store WHERE key IN ('iris_registered_profiles', 'iris_registration_attempts')")));
        }
        QSqlDatabase::removeDatabase(connection);
        PsiOmemoStorage storage(dir.path(), Account);
        const auto      own = storage.allData().ownDevice;
        QVERIFY(own.has_value());
        QCOMPARE(own->id, DeviceId);
        QCOMPARE(own->publicIdentityKey, StoredKey);
        QVERIFY(!own->registeredProtocols);
        QCOMPARE(own->registrationAttempts, OmemoProtocol::Legacy | OmemoProtocol::Omemo2);
    }

    void verifiedIncomingSenderDoesNotPromptAboutOtherDevices()
    {
        OmemoDeviceInfo sender;
        sender.owner       = Peer;
        sender.id          = DeviceId;
        sender.protocol    = OmemoProtocol::Omemo2;
        sender.protocols   = sender.protocol;
        sender.active      = true;
        sender.identityKey = Identity;
        sender.trust       = EncryptionTrustLevel::ManuallyTrusted;
        auto legacy        = sender;
        legacy.protocol    = OmemoProtocol::Legacy;
        legacy.protocols   = legacy.protocol;
        legacy.identityKey = QByteArray(32, 'l');
        legacy.trust       = EncryptionTrustLevel::Undecided;
        auto other         = sender;
        other.id           = DeviceId + 1;
        other.identityKey  = QByteArray(32, 'm');
        other.trust        = EncryptionTrustLevel::AutomaticallyTrusted;
        const QList<OmemoDeviceInfo> known { sender, legacy, other };

        // Outgoing sends still ask about every pending recipient. Receiving
        // from this verified device must not reopen that unrelated decision.
        QCOMPARE(PsiOmemo::devicesForDecision(known, 0, {}, PsiOmemo::DeviceDecision::VerifyIdentity).size(), 2);
        QVERIFY(PsiOmemo::devicesForDecision(known, DeviceId, OmemoProtocol::Omemo2,
                                             PsiOmemo::DeviceDecision::VerifyIdentity)
                    .isEmpty());
        auto unknown        = sender;
        unknown.trust       = EncryptionTrustLevel::Undecided;
        const auto incoming = PsiOmemo::devicesForDecision({ unknown, legacy, other }, DeviceId, OmemoProtocol::Omemo2,
                                                           PsiOmemo::DeviceDecision::VerifyIdentity);
        QCOMPARE(incoming.size(), 1);
        QCOMPARE(incoming.first().identityKey, sender.identityKey);
        QCOMPARE(incoming.first().protocol, OmemoProtocol::Omemo2);
    }

    void localDeviceDoesNotRequireTrustReview()
    {
        const Jid own("alice@example.test/device");
        OmemoDeviceInfo local;
        local.owner = Jid(own.bare());
        local.id = DeviceId;
        local.protocol = OmemoProtocol::Omemo2;
        local.protocols = local.protocol;
        local.active = true;
        local.identityKey = Identity;
        local.trust = EncryptionTrustLevel::Undecided;
        auto otherOwn = local;
        otherOwn.id = DeviceId + 1;
        otherOwn.identityKey = QByteArray(32, 'o');
        auto remote = local;
        remote.owner = Jid("bob@example.test");
        remote.identityKey = QByteArray(32, 'r');
        auto legacy = local;
        legacy.protocol = OmemoProtocol::Legacy;
        legacy.protocols = legacy.protocol;
        const auto pending = PsiOmemo::devicesForDecision({ local, legacy, otherOwn, remote }, 0, {},
            PsiOmemo::DeviceDecision::VerifyIdentity, own, DeviceId);
        QCOMPARE(pending.size(), 2);
        QCOMPARE(pending.at(0).id, otherOwn.id);
        QCOMPARE(pending.at(1).owner.bare(), remote.owner.bare());
        QVERIFY(PsiOmemo::devicesForDecision({ local, legacy }, 0, {},
            PsiOmemo::DeviceDecision::RepairSession, own, DeviceId).isEmpty());
    }

    void sessionRepairIsIndependentOfIdentityVerification()
    {
        OmemoDeviceInfo sender;
        sender.owner       = Peer;
        sender.id          = DeviceId;
        sender.protocol    = OmemoProtocol::Omemo2;
        sender.protocols   = sender.protocol;
        sender.active      = true;
        sender.identityKey = Identity;
        sender.trust       = EncryptionTrustLevel::Authenticated;
        QVERIFY(PsiOmemo::devicesForDecision({ sender }, DeviceId, sender.protocol,
                                             PsiOmemo::DeviceDecision::VerifyIdentity)
                    .isEmpty());
        QCOMPARE(
            PsiOmemo::devicesForDecision({ sender }, DeviceId, sender.protocol, PsiOmemo::DeviceDecision::RepairSession)
                .size(),
            1);
        sender.trust = EncryptionTrustLevel::Distrusted;
        QVERIFY(
            PsiOmemo::devicesForDecision({ sender }, DeviceId, sender.protocol, PsiOmemo::DeviceDecision::RepairSession)
                .isEmpty());
        sender.trust  = EncryptionTrustLevel::Undecided;
        sender.active = false;
        QVERIFY(
            PsiOmemo::devicesForDecision({ sender }, DeviceId, sender.protocol, PsiOmemo::DeviceDecision::RepairSession)
                .isEmpty());
    }

    void trustSurvivesDeviceListUpdates_data()
    {
        QTest::addColumn<int>("trust");
        QTest::newRow("trusted") << int(EncryptionTrustLevel::ManuallyTrusted);
        QTest::newRow("authenticated") << int(EncryptionTrustLevel::Authenticated);
        QTest::newRow("distrusted") << int(EncryptionTrustLevel::Distrusted);
    }

    void trustSurvivesDeviceListUpdates()
    {
        QFETCH(int, trust);
        const auto    level = static_cast<EncryptionTrustLevel>(trust);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        {
            PsiOmemoStorage storage(dir.path(), Account);
            QVERIFY2(storage.isOpen(), qPrintable(storage.errorString()));
            auto state = device();
            QVERIFY(storage.addDevice(Peer.full(), DeviceId, state));
            QVERIFY(storage.setTrustLevel(OmemoEncryption::methodId(), Peer, Identity, level));

            // The same installation can disappear from PEP, return, and lose a
            // wire profile without losing the user's fingerprint decision.
            for (auto protocol : { OmemoProtocol::Legacy, OmemoProtocol::Omemo2 }) {
                state.protocols[protocol].removalFromDeviceListDate = QDateTime::currentDateTimeUtc();
                QVERIFY(storage.addDevice(Peer.full(), DeviceId, state));
                checkDeviceTrust(storage, level);
            }
            state.protocols.remove(OmemoProtocol::Legacy);
            QVERIFY(storage.addDevice(Peer.full(), DeviceId, state));
            QVERIFY(storage.addDevice(Peer.full(), DeviceId, device()));
            checkDeviceTrust(storage, level);
        }
        PsiOmemoStorage reopened(dir.path(), Account);
        QVERIFY2(reopened.isOpen(), qPrintable(reopened.errorString()));
        checkDeviceTrust(reopened, level);
    }

    void trustSurvivesLocalDeviceRemoval()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        {
            PsiOmemoStorage storage(dir.path(), Account);
            QVERIFY(storage.addDevice(Peer.full(), DeviceId, device()));
            QVERIFY(storage.setTrustLevel(OmemoEncryption::methodId(), Peer, Identity,
                                          EncryptionTrustLevel::ManuallyTrusted));
            QVERIFY(storage.removeDevice(Peer.full(), DeviceId));
            QVERIFY(storage.allData().devices.isEmpty());
            QCOMPARE(storage.trustLevel(OmemoEncryption::methodId(), Peer, Identity),
                     EncryptionTrustLevel::ManuallyTrusted);
        }
        PsiOmemoStorage reopened(dir.path(), Account);
        QVERIFY(reopened.addDevice(Peer.full(), DeviceId, device()));
        checkDeviceTrust(reopened, EncryptionTrustLevel::ManuallyTrusted);
        QVERIFY(reopened.removeDevices(Peer.full()));
        QCOMPARE(reopened.trustLevel(OmemoEncryption::methodId(), Peer, Identity),
                 EncryptionTrustLevel::ManuallyTrusted);
    }

    void decisionsAreBoundToAccountOwnerAndFingerprint()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        PsiOmemoStorage storage(dir.path(), Account);
        QVERIFY(storage.setTrustLevel(OmemoEncryption::methodId(), Peer, Identity, EncryptionTrustLevel::Distrusted));
        QCOMPARE(storage.trustLevel(OmemoEncryption::methodId(), Peer, Identity), EncryptionTrustLevel::Distrusted);
        const Jid resource(Peer.bare() + QStringLiteral("/another-resource"));
        QCOMPARE(storage.trustLevel(OmemoEncryption::methodId(), resource, Identity), EncryptionTrustLevel::Distrusted);
        QCOMPARE(storage.trustLevel(OmemoEncryption::methodId(), Jid(QStringLiteral("another@example.test")), Identity),
                 EncryptionTrustLevel::Undecided);
        QCOMPARE(storage.trustLevel(OmemoEncryption::methodId(), Peer, QByteArray(32, 'x')),
                 EncryptionTrustLevel::Undecided);
        PsiOmemoStorage other(dir.path(), QStringLiteral("another-account"));
        QCOMPARE(other.trustLevel(OmemoEncryption::methodId(), Peer, Identity), EncryptionTrustLevel::Undecided);
    }
};

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QCA::Initializer qca;
    OmemoStorageTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "omemostoragetest.moc"
