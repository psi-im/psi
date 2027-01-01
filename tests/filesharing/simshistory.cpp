/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "historyarchive.h"
#include "historymessageextras.h"
#include "iris/jingle-pub.h"
#include "iris/xmpp_stanza.h"
#include "messagefileshares.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QDomDocument>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFile>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTest>

using namespace XMPP;
class SimsHistoryTest : public QObject {
    Q_OBJECT
    Reference sample(quint64 size = 2343036928ULL)
    {
        MediaSharing media;
        media.file.setName(QString::fromUtf8("Фильм.webm"));
        media.file.setMediaType("video/webm");
        media.file.setSize(size);
        media.file.addHash(Hash(Hash::Sha256, QCryptographicHash::hash("payload", QCryptographicHash::Sha256)));
        media.file.addHash(Hash(Hash::Sha1, QCryptographicHash::hash("payload", QCryptographicHash::Sha1)));
        media.sources << "xmpp:alice@example.org/desktop?jingle-ft";
        Reference reference(Reference::Data, media.sources.first());
        reference.setMediaSharing(media);
        reference.setRange(3, 17);
        reference.setAnchor("urn:example:anchor");
        return reference;
    }
private slots:
    void moderatedActionRoundTripsThroughLocalHistory()
    {
        QDomDocument doc;
        const QString xml = QStringLiteral(
            "<message xmlns='jabber:client' type='groupchat' from='room@example.org' id='action'>"
            "<retract xmlns='urn:xmpp:message-retract:1' id='room-id'>"
            "<moderated xmlns='urn:xmpp:message-moderate:1' by='room@example.org/mod'>"
            "<occupant-id xmlns='urn:xmpp:occupant-id:0' id='moderator-id'/></moderated>"
            "<reason>spam</reason></retract></message>");
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
        QVERIFY(bool(doc.setContent(xml, QDomDocument::ParseOption::UseNamespaceProcessing)));
#else
        QVERIFY(doc.setContent(xml, true));
#endif
        Message original;
        QVERIFY(original.fromStanza(Stanza::fromXml(doc.documentElement())));
        QCOMPARE(original.moderatedRetraction().kind, Message::ModeratedRetraction::Kind::Action);
        Message restored;
        restored.setType(Message::Type::Groupchat);
        restored.setTimeStamp(QDateTime::fromString("2026-11-30T10:00:00Z", Qt::ISODate));
        restored.setSpooled(true);
        const auto when = restored.timeStamp();
        HistoryMessageExtras::restore(HistoryMessageExtras::encode(original), restored);
        QCOMPARE(restored.retraction(), QString("room-id"));
        QCOMPARE(restored.from().full(), QString("room@example.org"));
        QCOMPARE(restored.moderatedRetraction().kind, Message::ModeratedRetraction::Kind::Action);
        QCOMPARE(restored.moderatedRetraction().by.full(), QString("room@example.org/mod"));
        QCOMPARE(restored.moderatedRetraction().moderatorOccupantId, QString("moderator-id"));
        QCOMPARE(restored.moderatedRetraction().reason, QString("spam"));
        QCOMPARE(restored.timeStamp(), when);
        QVERIFY(restored.spooled());
    }

    void moderatedTombstoneRequiresArchiveProvenance()
    {
        QDomDocument doc;
        const QString xml = QStringLiteral(
            "<message xmlns='jabber:client' type='groupchat' from='room@example.org/alice' id='original'>"
            "<retracted xmlns='urn:xmpp:message-retract:1' stamp='2026-11-30T11:00:00Z'>"
            "<moderated xmlns='urn:xmpp:message-moderate:1'/></retracted></message>");
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
        QVERIFY(bool(doc.setContent(xml, QDomDocument::ParseOption::UseNamespaceProcessing)));
#else
        QVERIFY(doc.setContent(xml, true));
#endif
        Message original;
        QVERIFY(original.fromStanza(Stanza::fromXml(doc.documentElement())));
        QCOMPARE(original.moderatedRetraction().kind, Message::ModeratedRetraction::Kind::Tombstone);
        Message restored;
        restored.setType(Message::Type::Groupchat);
        const auto encoded = HistoryMessageExtras::encode(original);
        HistoryMessageExtras::restore(encoded, restored);
        QCOMPARE(restored.moderatedRetraction().kind, Message::ModeratedRetraction::Kind::None);
        auto extra = QJsonDocument::fromJson(encoded.toUtf8()).object();
        extra.insert("psi:mam-tombstone", true);
        HistoryMessageExtras::restore(QString::fromUtf8(QJsonDocument(extra).toJson(QJsonDocument::Compact)), restored);
        QCOMPARE(restored.moderatedRetraction().kind, Message::ModeratedRetraction::Kind::Tombstone);
        QCOMPARE(restored.moderatedRetraction().stamp, QString("2026-11-30T11:00:00Z"));
        QVERIFY(restored.retraction().isEmpty());
    }

    void protocolEventsAndArchiveIdentitiesRoundTrip()
    {
        Message original;
        original.setId("receipt-id");
        original.setFrom(Jid("alice@example.org/phone"));
        original.setMessageReceipt(ReceiptReceived);
        original.setMessageReceiptId("delivered-message");
        original.setReactions({ "target", { QString::fromUtf8("👍") } });
        original.setRetraction("another-target");
        original.setReplaceId("original-id");
        original.setOriginId("origin-id");
        original.addStanzaId({ Jid("alice@example.org"), "server-id" });
        original.setWasEncrypted(true);
        Message restored;
        HistoryMessageExtras::restore(HistoryMessageExtras::encode(original), restored);
        QCOMPARE(restored.messageReceipt(), ReceiptReceived);
        QCOMPARE(restored.messageReceiptId(), QString("delivered-message"));
        QCOMPARE(restored.reactions().targetId, QString("target"));
        QCOMPARE(restored.reactions().reactions, original.reactions().reactions);
        QCOMPARE(restored.retraction(), QString("another-target"));
        QCOMPARE(restored.replaceId(), QString("original-id"));
        QCOMPARE(restored.originId(), QString("origin-id"));
        QCOMPARE(restored.stanzaId(Jid("alice@example.org")).id, QString("server-id"));
        QVERIFY(restored.wasEncrypted());
    }
    void roundTrip()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Message original;
        original.setId("message-id");
        original.setFrom(Jid("alice@example.org/desktop"));
        original.setTo(Jid("bob@example.org/laptop"));
        original.setReferences({ sample(9007199254740993ULL) });
        original.urlAdd(Url("https://example.org/movie", "movie"));
        const auto path = dir.filePath("history.db");
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", "history-test");
            db.setDatabaseName(path);
            QVERIFY(db.open());
            QSqlQuery query(db);
            QVERIFY(query.exec("CREATE TABLE events(extra_data TEXT)"));
            query.prepare("INSERT INTO events VALUES(?)");
            query.addBindValue(HistoryMessageExtras::encode(original));
            QVERIFY(query.exec());
        }
        QSqlDatabase::removeDatabase("history-test");
        Message restored;
        restored.setBody("unchanged body");
        restored.setSpooled(true);
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", "history-test");
            db.setDatabaseName(path);
            QVERIFY(db.open());
            QSqlQuery query(db);
            QVERIFY(query.exec("SELECT extra_data FROM events"));
            QVERIFY(query.next());
            HistoryMessageExtras::restore(query.value(0).toString(), restored);
        }
        QSqlDatabase::removeDatabase("history-test");
        QCOMPARE(restored.references().size(), 1);
        const auto reference = restored.references().first();
        QCOMPARE(reference.mediaSharing().file.size().value(), 9007199254740993ULL);
        QCOMPARE(reference.begin(), 3);
        QCOMPARE(reference.end(), 17);
        QCOMPARE(reference.anchor(), QString("urn:example:anchor"));
        QCOMPARE(reference.mediaSharing().file.name(), QString::fromUtf8("Фильм.webm"));
        QCOMPARE(restored.from().full(), original.from().full());
        QCOMPARE(restored.to().full(), original.to().full());
        QCOMPARE(restored.id(), original.id());
        QCOMPARE(restored.body(), QString("unchanged body"));
        QCOMPARE(restored.urlList().size(), 1);
        QCOMPARE(restored.urlList().first().url(), QString("https://example.org/movie"));
        QCOMPARE(restored.urlList().first().desc(), QString("movie"));
        QVERIFY(restored.spooled());
    }
    void edbMigrationPreservesSimsAndLegacyOob()
    {
        QTemporaryDir dir;
        const auto    name = QStringLiteral("sims-edb-migration");
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", name);
            db.setDatabaseName(dir.filePath("history.db"));
            QVERIFY(db.open());
            QSqlQuery query(db);
            QVERIFY(query.exec("PRAGMA foreign_keys=ON"));
            QVERIFY(query.exec("CREATE TABLE system(key TEXT,value TEXT)"));
            QVERIFY(query.exec("INSERT INTO system VALUES('version','0.1')"));
            QVERIFY(query.exec(
                "CREATE TABLE contacts(id INTEGER PRIMARY KEY,acc_id TEXT,type INTEGER,jid TEXT,lifetime INTEGER)"));
            QVERIFY(query.exec("INSERT INTO contacts VALUES(1,'account',1,'alice@example.org',-1)"));
            QVERIFY(query.exec("CREATE TABLE events(id INTEGER PRIMARY KEY,contact_id INTEGER REFERENCES contacts(id),"
                               "resource TEXT,date TEXT,type INTEGER,direction INTEGER,subject TEXT,m_text TEXT,lang "
                               "TEXT,extra_data TEXT)"));
            Message original;
            original.setId("sims-before-migration");
            original.setFrom(Jid("alice@example.org/desktop"));
            original.setTo(Jid("bob@example.org/laptop"));
            original.setReferences({ sample(9007199254740993ULL) });
            original.urlAdd(Url("https://example.org/movie", "movie"));
            const QString encoded = HistoryMessageExtras::encode(original);
            const QString legacy  = QStringLiteral("{\"jabber:x:oob\":[[\"https://example.org/old\",\"Old\"]]}");
            query.prepare("INSERT INTO events(id,contact_id,date,type,direction,m_text,extra_data) "
                          "VALUES(:id,1,'2026-10-16T13:00:00+03:00',1,2,'original body',:extra)");
            query.bindValue(":id", 42);
            query.bindValue(":extra", encoded);
            QVERIFY(query.exec());
            query.bindValue(":id", 43);
            query.bindValue(":extra", legacy);
            QVERIFY(query.exec());
            QVERIFY(HistoryArchive::migrate(db));
            QVERIFY(HistoryArchive::migrate(db));
            QVERIFY(query.exec("SELECT id,m_text,extra_data,history_state FROM events ORDER BY id"));
            QVERIFY(query.next());
            QCOMPARE(query.value(0).toInt(), 42);
            QCOMPARE(query.value(1).toString(), QString("original body"));
            QCOMPARE(query.value(2).toString(), encoded);
            QCOMPARE(query.value(3).toInt(), int(HistoryArchive::Unverified));
            Message restored;
            HistoryMessageExtras::restore(query.value(2).toString(), restored);
            QCOMPARE(restored.id(), original.id());
            QCOMPARE(restored.from().full(), original.from().full());
            QCOMPARE(restored.to().full(), original.to().full());
            QCOMPARE(restored.references().size(), 1);
            QCOMPARE(restored.references().first().mediaSharing().file.size().value(), quint64(9007199254740993ULL));
            QCOMPARE(restored.references().first().mediaSharing().sources,
                     original.references().first().mediaSharing().sources);
            QCOMPARE(restored.urlList().size(), 1);
            QCOMPARE(restored.urlList().first().url(), QString("https://example.org/movie"));
            QCOMPARE(restored.urlList().first().desc(), QString("movie"));
            QVERIFY(query.next());
            QCOMPARE(query.value(0).toInt(), 43);
            QCOMPARE(query.value(2).toString(), legacy);
            Message oldMessage;
            HistoryMessageExtras::restore(query.value(2).toString(), oldMessage);
            QCOMPARE(oldMessage.urlList().size(), 1);
            QVERIFY(!query.next());
        }
        QSqlDatabase::removeDatabase(name);
    }
    void oobRoundTripsThroughHistoryUnchanged()
    {
        Message       incoming;
        const QString url = QStringLiteral("https://example.org/photo.png?size=2");
        incoming.setBody(QStringLiteral("View: ") + url);
        incoming.urlAdd(Url(url + QStringLiteral("#fragment"), QStringLiteral("Original image")));
        incoming.urlAdd(Url(url, QStringLiteral("Duplicate")));
        incoming.urlAdd(Url(QStringLiteral("ftp://example.org/archive"), QStringLiteral("FTP description")));
        const QString encoded = HistoryMessageExtras::encode(incoming);

        Message restored;
        restored.setBody(incoming.body());
        HistoryMessageExtras::restore(encoded, restored);
        QVERIFY(restored.references().isEmpty());
        QCOMPARE(restored.urlList().size(), 3);
        QCOMPARE(restored.urlList().at(0).url(), url + QStringLiteral("#fragment"));
        QCOMPARE(restored.urlList().at(0).desc(), QStringLiteral("Original image"));
        QCOMPARE(restored.urlList().at(2).desc(), QStringLiteral("FTP description"));

        // Shown from history as when it arrived: the URL in the text stays a link.
        QCOMPARE(MessageFileShares::collect(restored).files.size(), 1);
        const auto shown = MessageFileShares::forDisplay(restored);
        QVERIFY(shown.files.isEmpty());
        QCOMPARE(shown.links.size(), 1);
        QCOMPARE(shown.links.first().url(), QStringLiteral("ftp://example.org/archive"));
    }

    void simsOobDescriptionSurvivesHistory()
    {
        auto reference = sample(7);
        auto media     = reference.mediaSharing();
        media.sources  = QStringList { QStringLiteral("https://example.org/image.png") };
        reference.setMediaSharing(media);
        reference.setAnchor(QString());
        Message incoming;
        incoming.setReferences({ reference });
        incoming.urlAdd(
            Url(QStringLiteral("https://example.org/image.png#fragment"), QStringLiteral("A useful description")));

        Message restored;
        HistoryMessageExtras::restore(HistoryMessageExtras::encode(incoming), restored);
        QCOMPARE(restored.references().size(), 1);
        QCOMPARE(restored.urlList().size(), 1);
        QVERIFY(restored.references().first().anchor().isEmpty());
        const auto shown = MessageFileShares::collect(restored);
        QCOMPARE(shown.files.size(), 1);
        QCOMPARE(shown.files.first().description, QStringLiteral("A useful description"));
    }

    void plainMessageIdentity()
    {
        Message original;
        original.setId(QStringLiteral("client-message-42"));
        original.setFrom(Jid(QStringLiteral("room@conference.example/alice")));
        original.setTo(Jid(QStringLiteral("juliet@example/desktop")));

        // Unlike media-bearing messages, ordinary chat messages previously
        // lost their stanza IDs and original full JIDs on SQLite round trips.
        const QString encoded = HistoryMessageExtras::encode(original);
        QVERIFY(!encoded.isEmpty());
        Message restored;
        restored.setBody(QStringLiteral("a plain message"));
        HistoryMessageExtras::restore(encoded, restored);
        QCOMPARE(restored.id(), original.id());
        QCOMPARE(restored.from().full(), original.from().full());
        QCOMPARE(restored.to().full(), original.to().full());
        QCOMPARE(restored.body(), QStringLiteral("a plain message"));
        QVERIFY(restored.references().isEmpty());

        Message empty;
        QVERIFY(HistoryMessageExtras::encode(empty).isEmpty());
    }
    void legacyAndMalformed()
    {
        Message message;
        message.setBody("old message");
        HistoryMessageExtras::restore("{\"jabber:x:oob\":[[\"https://example.org/a\",\"A\"]]}", message);
        QCOMPARE(message.urlList().size(), 1);
        QVERIFY(message.references().isEmpty());
        HistoryMessageExtras::restore("broken json", message);
        HistoryMessageExtras::restore("{\"urn:xmpp:reference:0\":[\"<reference/>\"]}", message);
        QCOMPARE(message.body(), QString("old message"));
        QVERIFY(message.references().isEmpty());

        // The v1 envelope from older media-bearing rows must still load,
        // regardless of which valid references survived parsing.
        HistoryMessageExtras::restore(QStringLiteral("{\"psi:message\":{\"version\":1,\"id\":\"old-id\","
                                                     "\"from\":\"old@example/phone\",\"to\":\"new@example/desktop\"}}"),
                                      message);
        QCOMPARE(message.id(), QStringLiteral("old-id"));
        QCOMPARE(message.from().full(), QStringLiteral("old@example/phone"));
        QCOMPARE(message.to().full(), QStringLiteral("new@example/desktop"));
    }
    void fileSharingSurvivesHistory()
    {
        Jingle::FileTransfer::File file;
        file.setName(QString::fromUtf8("Фильм.webm"));
        file.setMediaType("video/webm");
        file.setSize(9007199254740993ULL);
        file.setDescription("A film");
        file.setWidth(1920);
        file.addHash(Hash(Hash::Sha256, QCryptographicHash::hash("payload", QCryptographicHash::Sha256)));
        Jingle::JinglePub publication;
        publication.setFrom(Jid("alice@example.org/desktop"));
        publication.setId("published");
        publication.addDescription(Jingle::FileTransfer::NS);
        StatelessFileSharing::Sources sources;
        sources.add(StatelessFileSharing::Source::fromUrl(QUrl("https://example.org/film.webm")));
        sources.add(StatelessFileSharing::Source::fromJinglePub(publication));
        StatelessFileSharing::FileSharing sharing;
        sharing.setDisposition(StatelessFileSharing::Disposition::Attachment);
        sharing.setId("first");
        sharing.setFile(file);
        sharing.setSources(sources);
        Message original;
        original.addFileSharing(sharing);

        const auto encoded = HistoryMessageExtras::encode(original);
        const auto check   = [&](const Message &restored) {
            QCOMPARE(restored.fileSharings().size(), 1);
            const auto copy = restored.fileSharings().first();
            QCOMPARE(copy.disposition(), StatelessFileSharing::Disposition::Attachment);
            QCOMPARE(copy.id(), QString("first"));
            QCOMPARE(copy.file().name(), file.name());
            QCOMPARE(copy.file().size().value(), 9007199254740993ULL);
            QCOMPARE(copy.file().description(), QString("A film"));
            QCOMPARE(copy.file().width().value(), quint32(1920));
            QVERIFY(copy.file().computedHashes() == file.computedHashes());
            QCOMPARE(copy.sources().items().size(), 2);
            QCOMPARE(copy.sources().items().first().url(), QUrl("https://example.org/film.webm"));
            QCOMPARE(copy.sources().items().last().jinglePub().from().full(), QString("alice@example.org/desktop"));
        };
        Message full, attachmentsOnly;
        HistoryMessageExtras::restore(encoded, full);
        HistoryMessageExtras::restoreFileSharing(encoded, attachmentsOnly);
        check(full);
        check(attachmentsOnly);
        if (QTest::currentTestFailed())
            return;
        QCOMPARE(MessageFileShares::collect(full).files.size(), 1);
        QVERIFY(MessageFileShares::collect(full).files.first().manualFetch);
    }
    void inlinePositionsSurviveHistory()
    {
        const QString url   = "https://example.org/movie.webm";
        auto          media = sample(7).mediaSharing();
        media.sources       = QStringList { url };
        Reference ref(Reference::Data, url);
        ref.setMediaSharing(media);
        const auto sent = MessageFileShares::composePlain("ABC", { { 0, ref } }, { { 1, 0 }, { 2, 0 } }, false);
        Message    restored;
        restored.setBody(sent.body());
        HistoryMessageExtras::restore(HistoryMessageExtras::encode(sent), restored);
        QCOMPARE(MessageFileShares::collect(restored).files.size(), 1);
        const auto files = MessageFileShares::forDisplay(restored).files;
        QCOMPARE(files.size(), 1);
        QCOMPARE(files.first().reference.begin(), 1);
        QCOMPARE(files.first().repeats.size(), 1);
        QCOMPARE(files.first().repeats.first().first, 2 + url.size());
    }

    void uriLessShareAndFallbackSurviveHistory()
    {
        // XEP-0385 form: no outer reference URI; the body URL is located by
        // XEP-0428 fallbacks instead of reference begin/end.
        auto media = sample(7).mediaSharing();
        media.sources = QStringList { "https://example.org/whiteboard.png" };
        Reference share(Reference::Data, QString());
        share.setMediaSharing(media);
        Message original;
        original.setBody(QString::fromUtf8("Переслано:\n> https://example.org/whiteboard.png\n"));
        original.setReferences({ share });
        original.setFallbacks({ { "urn:xmpp:sims:1", { { 13, 47 } }, {} }, { "urn:xmpp:reply:0", { {} }, {} } });

        Message restored;
        HistoryMessageExtras::restore(HistoryMessageExtras::encode(original), restored);
        QCOMPARE(restored.references().size(), 1);
        QVERIFY(restored.references().first().uri().isEmpty());
        QCOMPARE(restored.references().first().mediaSharing().sources, media.sources);
        const auto sims = restored.bodyFallbacks("urn:xmpp:sims:1");
        QCOMPARE(sims.size(), 1);
        QCOMPARE(sims.first().start, 13);
        QCOMPARE(sims.first().end, 47);
        const auto reply = restored.bodyFallbacks("urn:xmpp:reply:0");
        QCOMPARE(reply.size(), 1);
        QVERIFY(reply.first().isWhole());
    }
};
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    SimsHistoryTest  test;
    return QTest::qExec(&test, argc, argv);
}
#include "simshistory.moc"
