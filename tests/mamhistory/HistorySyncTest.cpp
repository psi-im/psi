/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "historysync.h"
#include "historymessageextras.h"
#include "messageforward.h"
#include "mucmessageauthor.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QTimer>
#include <QtCrypto>
#include <QtTest>
#include <iris/xmpp.h>
#include <iris/xmpp_client.h>
#include <iris/xmpp_clientstream.h>
#include <iris/xmpp_encryption.h>
#include <iris/xmpp_forwarding.h>
#include <iris/xmpp_tasks.h>
#ifdef PSI_TEST_REAL_OMEMO
#include "../../iris/tests/omemo/fixture.h"
#endif
using namespace XMPP;

class ConnectorStub final : public Connector {
public:
    void        setOptHostPort(const QString &, quint16) override { }
    void        connectToServer(const QString &) override { }
    ByteStream *stream() const override { return nullptr; }
    void        done() override { }
};
class Wire final : public ClientStream {
public:
    explicit Wire(Connector *c) : ClientStream(c) { }
    QList<QDomElement> sent;
    void write(const Stanza &stanza) override { sent.append(stanza.element().cloneNode(true).toElement()); }
};
struct Fixture {
    ConnectorStub       connector;
    Wire                wire { &connector };
    Client              client;
    QSqlDatabase        db;
    QList<QDomDocument> documents;
    bool                online = true;
    HistoryArchive::Key key { "account", "alice@example.test", "bob@example.test", false };
    explicit Fixture(const QString &path = QStringLiteral(":memory:"))
    {
        client.start("example.test", "alice", {}, "desktop");
        client.connectToServer(&wire, Jid("alice@example.test/desktop"));
        db = QSqlDatabase::addDatabase("QSQLITE", "sync-test");
        db.setDatabaseName(path);
        if (!db.open())
            qFatal("Cannot open test database");
        QSqlQuery q(db);
        if (!q.exec("PRAGMA foreign_keys=ON"))
            qFatal("Cannot enable database integrity checks");
        if (!db.tables().isEmpty())
            return;
        for (const auto &sql :
             { "PRAGMA foreign_keys=ON", "CREATE TABLE system(key TEXT,value TEXT)",
               "INSERT INTO system VALUES('version','0.1')",
               "CREATE TABLE contacts(id INTEGER PRIMARY KEY,acc_id TEXT,type INTEGER,jid TEXT,lifetime INTEGER)",
               "CREATE TABLE events(id INTEGER PRIMARY KEY,contact_id INTEGER REFERENCES contacts(id),resource "
               "TEXT,date TEXT,type INTEGER,direction INTEGER,subject TEXT,m_text TEXT,lang TEXT,extra_data TEXT)" })
            if (!q.exec(sql))
                qFatal("Cannot initialize test database");
        if (!HistoryArchive::migrate(db))
            qFatal("Cannot migrate test database");
    }
    ~Fixture()
    {
        db.close();
        db = {};
        QSqlDatabase::removeDatabase("sync-test");
    }
    QDomElement xml(const QString &text)
    {
        QDomDocument doc;
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
        if (!doc.setContent(text, QDomDocument::ParseOption::UseNamespaceProcessing))
            qFatal("Invalid test XML");
#else
        if (!doc.setContent(text, true))
            qFatal("Invalid test XML");
#endif
        documents.append(doc);
        return documents.last().documentElement();
    }
    QDomElement result(const QString &uid, int second, const QString &payload = "<body>hello</body>",
                       const QString &id = {})
    {
        const auto stamp
            = QDateTime::fromString("2026-10-18T10:00:00Z", Qt::ISODate).addSecs(second).toString(Qt::ISODate);
        return xml(QString("<result xmlns='urn:xmpp:mam:2' id='%1'><forwarded xmlns='urn:xmpp:forward:0'>"
                           "<delay xmlns='urn:xmpp:delay' stamp='%2'/><message xmlns='jabber:client' type='chat' "
                           "from='bob@example.test/phone' to='alice@example.test/desktop' "
                           "id='%3'>%4</message></forwarded></result>")
                       .arg(uid, stamp, id.isEmpty() ? uid : id, payload));
    }
    void seed(const QString &before = {})
    {
        HistoryArchive::Page  page;
        HistoryArchive::Entry entry;
        entry.uid       = "seed";
        entry.timestamp = QDateTime::fromString("2026-10-18T10:00:00Z", Qt::ISODate);
        entry.body      = "hello";
        entry.messageId = "seed";
        entry.sender    = "bob@example.test/phone";
        Message original;
        original.setId("seed");
        original.setFrom(Jid(entry.sender));
        original.setTo(Jid("alice@example.test/desktop"));
        original.setType(Message::Type::Chat);
        entry.extra      = HistoryMessageExtras::encode(original);
        const auto   raw = result("seed", 0);
        QDomDocument doc;
        doc.appendChild(doc.importNode(raw, true));
        entry.xml    = doc.toString(-1);
        page.entries = { entry };
        page.stable = page.complete = true;
        if (!HistoryArchive::storePage(db, key, before, 40, page))
            qFatal("Cannot seed archive");
    }
    HistorySync::Context context()
    {
        HistorySync::Context c;
        c.accountId = key.account;
        c.owner     = Jid(client.jid().bare()); // PsiAccount::jid() has no resource.
        c.client    = &client;
        c.connected = [this] { return online; };
        c.logging   = [] { return true; };
        c.read      = [this](const HistoryArchive::Key &k, const QString &before, int limit) {
            return HistoryArchive::readPage(db, k, before, limit);
        };
        c.merge = [this](const HistoryArchive::Key &k, const QString &before, int limit, HistoryArchive::Page &p) {
            return HistoryArchive::storePage(db, k, before, limit, p);
        };
        c.readIndex = [this](const HistoryArchive::Key &k, int index, int limit, int snapshot) {
            return HistoryArchive::readIndex(db, k, index, limit, snapshot);
        };
        c.readAfter = [this](const HistoryArchive::Key &k, const QString &after, int limit, int snapshot) {
            return HistoryArchive::readAfter(db, k, after, limit, snapshot);
        };
        c.lookup = [this](const HistoryArchive::Key &key, const QString &uid, const QDateTime &) {
            HistorySync::CachedMessage cached;
            QSqlQuery                  q(db);
            q.prepare("SELECT e.m_text,e.extra_data,e.date FROM archive_items i JOIN events e ON e.id=i.event_id WHERE "
                      "i.uid=:uid");
            q.bindValue(":uid", uid);
            if (q.exec() && q.next()) {
                const auto extra = QJsonDocument::fromJson(q.value(1).toString().toUtf8()).object();
                if (extra.contains("psi:decoded") && !extra.value("psi:decoded").toBool())
                    return cached;
                cached.message.setBody(q.value(0).toString());
                cached.message.setType(key.room ? Message::Type::Groupchat : Message::Type::Chat);
                cached.mucAuthor = MucMessageAuthor::fromExtra(q.value(1).toString());
                HistoryMessageExtras::restore(q.value(1).toString(), cached.message);
                cached.message.setTimeStamp(q.value(2).toDateTime());
                cached.protocolOnly = QJsonDocument::fromJson(q.value(1).toString().toUtf8())
                                          .object()
                                          .value("psi:protocol-only")
                                          .toBool();
            }
            return cached;
        };
        c.localPlaintext = [this](const HistoryArchive::Key &k, const HistoryArchive::Entry &identity) {
            HistorySync::CachedMessage cached;
            const auto                 eventId = HistoryArchive::matchingLocalPlaintext(db, k, identity);
            QSqlQuery                  q(db);
            q.prepare("SELECT m_text,extra_data,date FROM events WHERE id=:id");
            q.bindValue(":id", eventId);
            if (eventId && q.exec() && q.next()) {
                cached.message.setType(Message::Type::Chat);
                cached.message.setBody(q.value(0).toString());
                HistoryMessageExtras::restore(q.value(1).toString(), cached.message);
                cached.message.setTimeStamp(q.value(2).toDateTime());
                cached.protocolOnly = !cached.message.displayedMarkerId().isEmpty();
            }
            return cached;
        };
        c.suppressionAsync = [this](const HistoryArchive::Key &k, HistoryArchive::Entry entry, QObject *receiver,
                                    std::function<void(bool, bool)> finished) {
            const auto checked = HistoryArchive::checkLocalSuppression(db, k, std::move(entry));
            QTimer::singleShot(0, receiver, [checked, finished] { finished(checked.suppressed, checked.success); });
        };
        return c;
    }
    bool logOwnMessage(bool marker, const QString &target = QStringLiteral("previous-message"))
    {
        Message message;
        message.setId("own-id");
        message.setType(Message::Type::Chat);
        message.setFrom(Jid(client.jid().bare())); // Legacy outgoing logging.
        message.setTo(Jid(key.peer));
        message.setWasEncrypted(true);
        if (marker)
            message.setDisplayedMarkerId(target);
        else
            message.setBody("sent before restart");
        if (!marker)
            message.setTimeStamp(QDateTime::fromString("2026-10-18T10:00:01Z", Qt::ISODate));
        return logLiveMessage(message, true);
    }
    bool logLiveMessage(const Message &message, bool outgoing, const QString &ciphertextIdentity = {})
    {
        QSqlQuery q(db);
        if (!q.exec("INSERT OR IGNORE INTO contacts VALUES(1,'account',1,'bob@example.test',-1)"))
            return false;
        const auto time = message.timeStamp();
        q.prepare("INSERT INTO events(contact_id,date,history_date_ms,type,direction,m_text,extra_data) "
                  "VALUES(1,:date,:time,1,:direction,:body,:extra)");
        const int direction = outgoing ? 1 : 2;
        q.bindValue(":date", time);
        q.bindValue(":time", time.isValid() ? time.toMSecsSinceEpoch() : qint64(0));
        q.bindValue(":direction", direction);
        q.bindValue(":body", message.body().isNull() ? QStringLiteral("") : message.body());
        q.bindValue(":extra", HistoryMessageExtras::encode(message, ciphertextIdentity));
        if (!q.exec())
            return false;
        const auto id = q.lastInsertId().toLongLong();
        return HistoryArchive::recordRevision(db, id, 1, 1, direction, message.from().full(), message.id(), {})
            && HistoryArchive::recordMessageStates(db, { id });
    }
    bool reply(const QDomElement &request, const QList<QDomElement> &results, bool complete = true, int firstIndex = -1,
               int count = -1, Client *receiver = nullptr)
    {
        auto &target = receiver ? *receiver : client;
        QString    first, last;
        const auto qid = request.firstChildElement("query").attribute("queryid");
        for (const auto &raw : results) {
            if (first.isEmpty())
                first = raw.attribute("id");
            last = raw.attribute("id");
            QDomDocument doc;
            auto         message = doc.createElement("message");
            doc.appendChild(message);
            message.setAttribute("from", key.archive);
            auto result = doc.importNode(raw, true).toElement();
            result.setAttribute("queryid", qid);
            message.appendChild(result);
            documents.append(doc);
            if (!target.rootTask()->take(message))
                return false;
        }
        return target.rootTask()->take(xml(
            QString("<iq from='%1' type='result' id='%2'><fin xmlns='urn:xmpp:mam:2' complete='%3'>"
                    "<set xmlns='http://jabber.org/protocol/rsm'><first%6>%4</first><last>%5</last>%7</set></fin></iq>")
                .arg(key.archive, request.attribute("id"), complete ? "true" : "false", first, last,
                     firstIndex < 0 ? QString() : QString(" index='%1'").arg(firstIndex),
                     count < 0 ? QString() : QString("<count>%1</count>").arg(count))));
    }
};

class ArchiveCipher final : public EncryptionMethod {
public:
    int          decryptions = 0;
    QDateTime    archiveTimestamp;
    bool         replay      = false;
    bool         fail        = false;
    bool         duplicate   = false;
    QDomElement  authenticatedQuote;
    QString      correctionTarget;
    QString      mucRealSender;
    QString      id() const override { return "test-archive"; }
    QString      name() const override { return id(); }
    Capabilities capabilities() const override { return XmppStanza; }
    Features     features() const override { return {}; }
    bool         canDecrypt(const QDomElement &element) const override
    {
        return !element.firstChildElement("encrypted").isNull();
    }
    bool isProtocolOnlyStanza(const QDomElement &stanza) const override
    {
        const auto encrypted = stanza.firstChildElement(QStringLiteral("encrypted"));
        return encrypted.namespaceURI() == QLatin1String("test:archive-control")
            && encrypted.attribute(QStringLiteral("kind")) == QLatin1String("control");
    }
    class Session final : public EncryptedSession {
    public:
        ArchiveCipher *method;
        Session(ArchiveCipher *m, const EncryptionContext &c) : EncryptedSession(m->id(), c), method(m) { }
        EncryptionJob *doDecrypt(const QDomElement &stanza, const EncryptionContext &operation) override
        {
            ++method->decryptions;
            method->replay = operation.isArchiveReplay();
            method->archiveTimestamp = operation.options.value(QStringLiteral("archiveTimestamp")).toDateTime();
            method->mucRealSender = operation.options.value(QStringLiteral("mucRealSender")).toString();
            auto *job      = new EncryptionJob(this);
            if (method->duplicate) {
                job->fail(EncryptionJob::Error::DuplicateMessage, "Controlled duplicate receive key");
                return job;
            }
            if (method->fail) {
                job->fail(EncryptionJob::Error::NoRecipients, "Controlled missing-key error");
                return job;
            }
            QDomDocument doc;
            auto         plain = doc.importNode(stanza, true).toElement();
            doc.appendChild(plain);
            plain.removeChild(plain.firstChildElement("encrypted"));
            EncryptionMetadata metadata;
            if (!method->authenticatedQuote.isNull()) {
                plain.appendChild(doc.importNode(method->authenticatedQuote, true));
                metadata.fullContentAuthenticated = true;
            } else {
                auto body = doc.createElementNS("jabber:client", "body");
                body.appendChild(doc.createTextNode("decrypted"));
                plain.appendChild(body);
            }
            if (!method->correctionTarget.isEmpty()) {
                auto replace = doc.createElementNS("urn:xmpp:message-correct:0", "replace");
                replace.setAttribute("id", method->correctionTarget);
                plain.appendChild(replace);
            }
            QTimer::singleShot(0, job, [job, plain, metadata] { job->complete(plain, metadata); });
            return job;
        }
    };
    EncryptedSession *startSession(Capabilities, const EncryptionContext &context) override
    {
        return new Session(this, context);
    }
};

class HistorySyncTest final : public QObject {
    Q_OBJECT
private slots:
    void roomDiscoveryAppliesOnlyToFreshArchiveResults_data()
    {
        QTest::addColumn<bool>("advertised");
        QTest::newRow("no-retroactive-trust") << false;
        QTest::newRow("verified-before-replay") << true;
    }

    void roomDiscoveryAppliesOnlyToFreshArchiveResults()
    {
        QFETCH(bool, advertised);
        Fixture f;
        f.key.room = true;
        f.key.peer = f.key.archive = QStringLiteral("room@conference.example.test");
        const auto feature = QStringLiteral("urn:xmpp:occupant-id:0");
        HistorySync::Query query;
        if (advertised)
            query.archiveFeatures.addFeature(feature);
        HistorySync sync(f.context(), query, f.key.peer, true);
        QSignalSpy done(&sync, &HistorySync::finished);
        sync.go();
        QTRY_COMPARE(f.wire.sent.size(), 1);
        auto raw = f.result("room-id", 1, "<body>hello</body><occupant-id xmlns='urn:xmpp:occupant-id:0' id='A'/>");
        auto stanza = raw.firstChildElement("forwarded").firstChildElement("message");
        stanza.setAttribute("type", "groupchat");
        stanza.setAttribute("from", f.key.peer + QStringLiteral("/Alice"));
        stanza.removeAttribute("to");
        QVERIFY(f.reply(f.wire.sent.last(), { raw }));
        QTRY_COMPARE(done.size(), 1);
        QVERIFY2(sync.success(), qPrintable(sync.statusString()));
        QCOMPARE(sync.entries().size(), 1);
        const auto expected = advertised ? QStringLiteral("o:A") : QString();
        QCOMPARE(MucMessageAuthor::fromExtra(sync.entries().first().extra), expected);

        f.online = false;
        HistorySync::Query later;
        if (!advertised)
            later.archiveFeatures.addFeature(feature);
        HistorySync replay(f.context(), later, f.key.peer, true);
        QSignalSpy restored(&replay, &HistorySync::finished);
        replay.go();
        QTRY_COMPARE(restored.size(), 1);
        QVERIFY2(replay.success(), qPrintable(replay.statusString()));
        QVERIFY(replay.fromCache());
        QCOMPARE(replay.entries().size(), 1);
        QCOMPARE(MucMessageAuthor::fromExtra(replay.entries().first().extra), expected);
        QCOMPARE(f.wire.sent.size(), 1);
    }

    void detachedSearchDoesNotCertifyTimelineOrConsumeEncryptedKeys()
    {
        Fixture f;
        f.seed();
        const auto original = HistoryArchive::readPage(f.db, f.key, {}, 40);
        QVERIFY(original.found && original.complete);
        auto *cipher = new ArchiveCipher;
        QVERIFY(f.client.encryptionManager()->registerMethod(cipher));
        HistorySync::Query query;
        query.mode = HistorySync::Query::Detached;
        query.fullText = QStringLiteral("needle");
        query.archiveFeatures.addFeature(QStringLiteral("urn:xmpp:fulltext:0"));
        query.limit = 2;
        HistorySync search(f.context(), query, f.key.peer, false);
        QSignalSpy finished(&search, &HistorySync::finished);
        search.go();
        QTRY_VERIFY(!f.wire.sent.isEmpty());
        const auto iq = f.wire.sent.last();
        const auto fields = iq.elementsByTagName(QStringLiteral("field"));
        bool hasText = false;
        for (int i = 0; i < fields.size(); ++i)
            hasText |= fields.at(i).toElement().attribute("var") == QStringLiteral("{urn:xmpp:fulltext:0}fulltext");
        QVERIFY(hasText);
        QVERIFY(f.reply(iq, { f.result("match", 1, "<body>needle</body>"),
                              f.result("encrypted-match", 2, "<encrypted xmlns='test:archive'/>") }, false));
        QTRY_COMPARE(finished.size(), 1);
        QVERIFY(search.success());
        QCOMPARE(search.nextCursor(), QString("match"));
        QVERIFY(search.hasUnavailablePlaintext());
        QCOMPARE(cipher->decryptions, 0);
        const auto cached = HistoryArchive::readPage(f.db, f.key, {}, 40);
        QVERIFY(cached.found && cached.complete);
        QCOMPARE(cached.entries.size(), original.entries.size());
        QCOMPARE(cached.entries.first().uid, QString("seed"));
        QSqlQuery count(f.db);
        QVERIFY(count.exec("SELECT count(*) FROM archive_items WHERE uid='encrypted-match'"));
        QVERIFY(count.next());
        QCOMPARE(count.value(0).toInt(), 0);
    }

    void fullySuppressedOfflinePageRetainsArchivePositions()
    {
        Fixture f;
        f.seed("edge");
        const auto stored = HistoryArchive::readPage(f.db, f.key, "edge", 40);
        QVERIFY(HistoryArchive::deleteLocalMessage(f.db, f.key, stored.entries[0].eventId).success);
        f.online = false;
        HistorySync sync(f.context(), f.key.peer, false, "edge");
        QSignalSpy  done(&sync, &HistorySync::finished);
        sync.go();
        QTRY_COMPARE(done.size(), 1);
        QVERIFY2(sync.success(), qPrintable(sync.statusString()));
        QVERIFY(sync.fromCache());
        QCOMPARE(sync.entries().size(), 1);
        QVERIFY(sync.entries()[0].suppressed);
        QVERIFY(sync.archive().isEmpty());
        QVERIFY(sync.message("seed").isNull());
        QVERIFY(f.wire.sent.isEmpty());
    }

    void encryptedCorrectionIsSuppressedAfterDecodeWithLoggingDisabled()
    {
        Fixture f;
        f.seed("edge");
        const auto stored = HistoryArchive::readPage(f.db, f.key, "edge", 40);
        QVERIFY(HistoryArchive::deleteLocalMessage(f.db, f.key, stored.entries[0].eventId).success);
        auto *cipher             = new ArchiveCipher;
        cipher->correctionTarget = "seed";
        cipher->setParent(&f.client);
        QVERIFY(f.client.encryptionManager()->registerMethod(cipher));
        auto context    = f.context();
        context.logging = [] { return false; };
        HistorySync sync(context, f.key.peer, false, {});
        QSignalSpy  done(&sync, &HistorySync::finished);
        sync.go();
        QTRY_COMPARE(f.wire.sent.size(), 1);
        QVERIFY(f.reply(f.wire.sent.last(),
                        { f.result("new-cipher-uid", 5, "<encrypted xmlns='test:cipher'/>", "new-id") }));
        QTRY_COMPARE(done.size(), 1);
        QVERIFY2(sync.success(), qPrintable(sync.statusString()));
        QCOMPARE(cipher->decryptions, 1); // The target was not available before decryption.
        QVERIFY(sync.entries()[0].suppressed);
        QVERIFY(sync.archive().isEmpty());
        QVERIFY(sync.message("new-cipher-uid").isNull());
    }

    void hiddenArchiveReplayDoesNotDecryptOrDependOnLogging()
    {
        Fixture f;
        f.seed("edge");
        const auto stored = HistoryArchive::readPage(f.db, f.key, "edge", 40);
        QVERIFY(HistoryArchive::deleteLocalMessage(f.db, f.key, stored.entries[0].eventId).success);
        auto *cipher = new ArchiveCipher;
        cipher->setParent(&f.client);
        QVERIFY(f.client.encryptionManager()->registerMethod(cipher));
        auto context    = f.context();
        context.logging = [] { return false; };
        HistorySync sync(context, f.key.peer, false, {});
        QSignalSpy  done(&sync, &HistorySync::finished);
        sync.go();
        QTRY_COMPARE(f.wire.sent.size(), 1);
        QVERIFY(f.reply(f.wire.sent.last(),
                        { f.result("replacement-uid", 5, "<encrypted xmlns='test:cipher'/>", "seed") }));
        QTRY_COMPARE(done.size(), 1);
        QVERIFY2(sync.success(), qPrintable(sync.statusString()));
        QCOMPARE(cipher->decryptions, 0);
        QCOMPARE(sync.entries().size(), 1);
        QVERIFY(sync.entries()[0].suppressed);
        QVERIFY(sync.archive().isEmpty());
        QVERIFY(sync.message("replacement-uid").isNull());
    }

    void cachedPageWithoutRsmMetadataDoesNotProbeArchive()
    {
        Fixture f;
        f.seed("edge");
        auto context = f.context();
        context.readSnapshot = [&f](const HistoryArchive::Key &key) { return HistoryArchive::readSnapshot(f.db, key); };
        HistorySync task(context, f.key.peer, false, "edge");
        QSignalSpy  done(&task, &HistorySync::finished);
        task.go();
        QTRY_COMPARE(done.size(), 1);
        QVERIFY(task.success());
        QVERIFY(task.fromCache());
        QCOMPARE(f.wire.sent.size(), 0); // No metadata-only MAM request on a cached page.
        QCOMPARE(task.resultCount(), -1);
        QCOMPARE(task.firstResultIndex(), -1);
        QCOMPARE(task.archiveSnapshot().lastUid, QString());
        QCOMPARE(task.archive().size(), 1);
        QCOMPARE(task.archive().first().attribute("id"), QString("seed"));
        HistorySync again(context, f.key.peer, false, "edge");
        QSignalSpy  againDone(&again, &HistorySync::finished);
        again.go();
        QTRY_COMPARE(againDone.size(), 1);
        QCOMPARE(f.wire.sent.size(), 0);
    }
    void ignoredIndexCannotPolluteCachedHistory()
    {
        Fixture f;
        f.seed();
        HistorySync::Query query { HistorySync::Query::Index, {}, 500, 12, 1000 };
        HistorySync        task(f.context(), query, f.key.peer, false);
        QSignalSpy         done(&task, &HistorySync::finished);
        task.go();
        QTRY_COMPARE(f.wire.sent.size(), 1);
        QVERIFY(f.reply(f.wire.sent.last(), { f.result("wrong-beginning", 1) }, false, -1, 1000));
        QTRY_COMPARE(done.size(), 1);
        QVERIFY(!task.success());
        QSqlQuery q(f.db);
        QVERIFY(q.exec("SELECT count(*) FROM events"));
        QVERIFY(q.next());
        QCOMPARE(q.value(0).toInt(), 1); // Only the original seed remains.
        QCOMPARE(HistoryArchive::readPage(f.db, f.key, "", 40).entries.last().uid, QString("seed"));
    }
    void omittedCountKeepsAnOlderActualSnapshotAsAnEstimate()
    {
        Fixture    f;
        const auto observed = QDateTime::currentDateTimeUtc().addSecs(-10);
        QVERIFY(HistoryArchive::storeSnapshot(f.db, f.key, { 900, "old-tail", observed, true }));
        auto context         = f.context();
        context.readSnapshot = [&f](const HistoryArchive::Key &key) { return HistoryArchive::readSnapshot(f.db, key); };
        HistorySync::Query query { HistorySync::Query::After, "old-tail", -1, 1 };
        HistorySync        task(context, query, f.key.peer, false);
        QSignalSpy         done(&task, &HistorySync::finished);
        task.go();
        QTRY_COMPARE(f.wire.sent.size(), 1);
        QVERIFY(f.reply(f.wire.sent.last(), { f.result("new-tail", 1) }, true));
        QTRY_COMPARE(done.size(), 1);
        QVERIFY(task.success());
        QCOMPARE(task.resultCount(), -1); // This response gave no count.
        QCOMPARE(task.archiveSnapshot().resultCount, 900);
        QCOMPARE(task.archiveSnapshot().lastUid, QString("old-tail"));
        QCOMPARE(task.archiveSnapshot().observedAt, observed);
    }
    void cachedSnapshotWithoutCountDoesNotTriggerMetadataRequests()
    {
        Fixture f;
        f.seed("edge");
        auto context = f.context();
        context.readSnapshot = [&f](const HistoryArchive::Key &key) { return HistoryArchive::readSnapshot(f.db, key); };
        HistorySync task(context, f.key.peer, false, "edge");
        QSignalSpy  done(&task, &HistorySync::finished);
        task.go();
        QTRY_COMPARE(done.size(), 1);
        QVERIFY(task.success());
        QVERIFY(task.fromCache());
        QCOMPARE(f.wire.sent.size(), 0);
        QVERIFY(!HistoryArchive::readSnapshot(f.db, f.key).observedAt.isValid());
        HistorySync again(context, f.key.peer, false, "edge");
        QSignalSpy  againDone(&again, &HistorySync::finished);
        again.go();
        QTRY_COMPARE(againDone.size(), 1);
        QCOMPARE(f.wire.sent.size(), 0);
    }

    void indexedQueryPersistsAnIslandWithoutReplacingTailCheckpoint()
    {
        Fixture f;
        f.seed();
        HistorySync::Query query { HistorySync::Query::Index, {}, 400, 9 };
        HistorySync        sync(f.context(), query, f.key.peer, false);
        QSignalSpy         done(&sync, &HistorySync::finished);
        sync.go();
        QTRY_COMPARE(f.wire.sent.size(), 1);
        const auto request = f.wire.sent.last();
        const auto rsm     = request.firstChildElement("query").firstChildElement("set");
        QCOMPARE(rsm.firstChildElement("index").text(), QString("400"));
        QCOMPARE(rsm.firstChildElement("max").text(), QString("9"));
        QVERIFY(f.reply(request, { f.result("middle", 400) }, false, 400, 1000));
        QTRY_COMPARE(done.size(), 1);
        QVERIFY(sync.success());
        QCOMPARE(sync.resultCount(), 1000);
        QCOMPARE(sync.firstResultIndex(), 400);
        QCOMPARE(sync.archive().size(), 1);
        QVERIFY(!sync.isComplete());
        QTest::qWait(10);
        QCOMPARE(f.wire.sent.size(), 1);
        const auto tail = HistoryArchive::readPage(f.db, f.key, "", 40);
        QVERIFY(tail.found && tail.complete);
        QCOMPARE(tail.entries.last().uid, QString("seed"));
        QVERIFY(sync.eventId("middle") > 0);
    }

    void verifiedIndexedPageCanBeReopenedAtAnotherSizeWithoutNetwork()
    {
        Fixture            f;
        HistorySync::Query query { HistorySync::Query::Index, {}, 400, 9, 1000 };
        HistorySync        first(f.context(), query, f.key.peer, false);
        QSignalSpy         done(&first, &HistorySync::finished);
        first.go();
        QTRY_COMPARE(f.wire.sent.size(), 1);
        QList<QDomElement> results;
        for (int i = 0; i < 9; ++i)
            results << f.result(QString("middle-%1").arg(i), 400 + i);
        QVERIFY(f.reply(f.wire.sent.last(), results, false, 400, 1000));
        QTRY_COMPARE(done.size(), 1);
        QVERIFY(first.success());
        query.index = 402;
        query.limit = 3;
        HistorySync cached(f.context(), query, f.key.peer, false);
        QSignalSpy  replayed(&cached, &HistorySync::finished);
        cached.go();
        QTRY_COMPARE(replayed.size(), 1);
        QVERIFY(cached.success() && cached.fromCache());
        QCOMPARE(f.wire.sent.size(), 1);
        QCOMPARE(cached.firstResultIndex(), 402);
        QCOMPARE(cached.archive().size(), 3);
        QCOMPARE(cached.archive().first().attribute("id"), QString("middle-2"));
        // The opposite edge also reuses certified UID adjacency.
        HistorySync::Query forward { HistorySync::Query::After, "middle-4", -1, 3, 1000 };
        HistorySync        next(f.context(), forward, f.key.peer, false);
        QSignalSpy         advanced(&next, &HistorySync::finished);
        next.go();
        QTRY_COMPARE(advanced.size(), 1);
        QVERIFY(next.success() && next.fromCache());
        QCOMPARE(f.wire.sent.size(), 1);
        QCOMPARE(next.archive().first().attribute("id"), QString("middle-5"));
        QVERIFY(!HistoryArchive::readIndex(f.db, f.key, 402, 3, 1001).found);
    }

    void explicitForwardPageIsBoundedAndDoesNotPretendToReachArchiveBeginning()
    {
        Fixture f;
        f.seed();
        HistorySync::Query query { HistorySync::Query::After, "seed", -1, 12 };
        HistorySync        sync(f.context(), query, f.key.peer, false);
        QSignalSpy         done(&sync, &HistorySync::finished);
        sync.go();
        QTRY_COMPARE(f.wire.sent.size(), 1);
        const auto request = f.wire.sent.last();
        QCOMPARE(request.firstChildElement("query").firstChildElement("set").firstChildElement("after").text(),
                 QString("seed"));
        QVERIFY(f.reply(request, { f.result("next", 1) }, true, 1, 2));
        QTRY_COMPARE(done.size(), 1);
        QVERIFY(sync.success() && sync.queryComplete() && !sync.isComplete());
        QCOMPARE(sync.archive().size(), 1);
        QCOMPARE(f.wire.sent.size(), 1);
        QCOMPARE(HistoryArchive::readPage(f.db, f.key, "", 40).entries.last().uid, QString("seed"));
    }

    void reopenFetchesOnlyNewCorrectionAndThenNothing()
    {
        Fixture f;
        f.seed();
        HistorySync sync(f.context(), f.key.peer, false, {});
        QSignalSpy  done(&sync, &HistorySync::finished);
        sync.go();
        QTRY_COMPARE(f.wire.sent.size(), 1);
        const auto request = f.wire.sent.last();
        QCOMPARE(request.firstChildElement("query").firstChildElement("set").firstChildElement("after").text(),
                 QString("seed"));
        QCOMPARE(request.firstChildElement("query").firstChildElement("set").firstChildElement("max").text(),
                 QString("40"));
        QVERIFY(f.reply(
            request,
            { f.result("edit-uid", 1, "<body>corrected</body><replace xmlns='urn:xmpp:message-correct:0' id='seed'/>",
                       "edit-id"),
              f.result("receipt-uid", 2, "<received xmlns='urn:xmpp:receipts' id='edit-id'/>") }));
        QTRY_COMPARE(done.size(), 1);
        QVERIFY(sync.success());
        QCOMPARE(sync.archive().size(), 3);
        const auto rows = HistoryArchive::localRecords(f.db, f.key.account, f.key.peer, 0, 40);
        QCOMPARE(rows.first().value("m_text").toString(), QString("corrected"));
        QCOMPARE(sync.message("receipt-uid").messageReceipt(), ReceiptReceived);
        HistorySync again(f.context(), f.key.peer, false, {});
        QSignalSpy  repeated(&again, &HistorySync::finished);
        again.go();
        QTRY_COMPARE(f.wire.sent.size(), 2);
        const auto second = f.wire.sent.last();
        QCOMPARE(second.firstChildElement("query").firstChildElement("set").firstChildElement("after").text(),
                 QString("receipt-uid"));
        QVERIFY(f.reply(second, {}));
        QTRY_COMPARE(repeated.size(), 1);
        QVERIFY(again.success());
        QCOMPARE(again.archive().size(), 3);
    }
    void largeCatchupFetchesOneDeltaThenLatestPagePreservingCoverage()
    {
        Fixture f;
        f.seed();
        HistorySync sync(f.context(), f.key.peer, false, {});
        QSignalSpy  done(&sync, &HistorySync::finished);
        sync.go();
        QTRY_COMPARE(f.wire.sent.size(), 1);
        QList<QDomElement> results;
        for (int i = 1; i <= 40; ++i)
            results.append(f.result(QString("u%1").arg(i), i));
        QVERIFY(f.reply(f.wire.sent.last(), results, false));
        QTRY_COMPARE(f.wire.sent.size(), 2);
        const auto set = f.wire.sent.last().firstChildElement("query").firstChildElement("set");
        QVERIFY(set.firstChildElement("after").isNull());
        QVERIFY(!set.firstChildElement("before").isNull());
        QList<QDomElement> latest;
        for (int i = 1001; i <= 1040; ++i)
            latest.append(f.result(QString("u%1").arg(i), i));
        QVERIFY(f.reply(f.wire.sent.last(), latest, false));
        QTRY_COMPARE(done.size(), 1);
        QVERIFY(sync.success());
        QCOMPARE(sync.archive().size(), 40);
        QCOMPARE(sync.archive().first().attribute("id"), QString("u1001"));
        QCOMPARE(f.wire.sent.size(), 2); // Never scan the intervening 960 events.
        const auto older = HistoryArchive::readPage(f.db, f.key, "u2", 40);
        QVERIFY(older.found);
        QVERIFY(older.complete);
        QCOMPARE(older.entries.size(), 2);
        QCOMPARE(older.entries.first().uid, QString("seed"));
    }
    void expiredCursorFallsBackToOneFreshTail()
    {
        Fixture f;
        f.seed();
        HistorySync sync(f.context(), f.key.peer, false, {});
        QSignalSpy  done(&sync, &HistorySync::finished);
        sync.go();
        QTRY_COMPARE(f.wire.sent.size(), 1);
        const auto request = f.wire.sent.last();
        QVERIFY(f.client.rootTask()->take(f.xml(
            QString("<iq from='alice@example.test' type='error' id='%1'>"
                    "<error type='cancel'><item-not-found xmlns='urn:ietf:params:xml:ns:xmpp-stanzas'/></error></iq>")
                .arg(request.attribute("id")))));
        QTRY_COMPARE(f.wire.sent.size(), 2);
        QVERIFY(!f.wire.sent.last()
                     .firstChildElement("query")
                     .firstChildElement("set")
                     .firstChildElement("before")
                     .isNull());
        QVERIFY(f.reply(f.wire.sent.last(), { f.result("new-tail", 10) }));
        QTRY_COMPARE(done.size(), 1);
        QVERIFY(sync.success());
        QCOMPARE(sync.archive().size(), 1);
    }
    void offlineCacheWithQueuedReadAndWrite()
    {
        Fixture f;
        f.seed();
        f.online = false;
        f.client.close();
        auto context = f.context();
        int  reads = 0, writes = 0, lookups = 0;
        context.lookupAsync = [lookup = context.lookup, &lookups](
                                  const HistoryArchive::Key &key, const QString &uid, const QDateTime &time,
                                  QObject *receiver, std::function<void(HistorySync::CachedMessage, bool)> done) {
            ++lookups;
            QTimer::singleShot(0, receiver, [lookup, key, uid, time, done] { done(lookup(key, uid, time), true); });
        };
        context.lookup    = {}; // This fixture must use the asynchronous lookup path.
        context.readAsync = [&f, &reads](const HistoryArchive::Key &key, HistorySync::Query query,
                                          QObject *receiver,
                                          std::function<void(HistoryArchive::Page, HistoryArchive::Snapshot, bool)> done) {
            ++reads;
            QTimer::singleShot(0, receiver, [&f, key, query, done] {
                done(HistoryArchive::readPage(f.db, key, query.cursor, query.limit),
                     HistoryArchive::readSnapshot(f.db, key), true);
            });
        };
        context.mergeAsync = [&f, &writes](const HistoryArchive::Key &key, const QString &before, int limit,
                                            HistoryArchive::Page page, QObject *receiver,
                                            std::function<void(HistoryArchive::Page, bool)> done) {
            ++writes;
            QTimer::singleShot(0, receiver, [&f, key, before, limit, page, done]() mutable {
                const bool ok = HistoryArchive::storePage(f.db, key, before, limit, page);
                done(std::move(page), ok);
            });
        };
        HistorySync sync(context, f.key.peer, false, {});
        QSignalSpy done(&sync, &HistorySync::finished);
        sync.go();
        // Completion must wait for asynchronous cache read and atomic repair.
        QCOMPARE(done.count(), 0);
        QTRY_COMPARE(done.count(), 1);
        QVERIFY(sync.success());
        QVERIFY(sync.fromCache());
        QCOMPARE(reads, 1);
        QCOMPARE(writes, 1);
        QCOMPARE(lookups, 1);
        QCOMPARE(sync.message("seed").body(), QString("hello"));
        QVERIFY(f.wire.sent.isEmpty());
    }

    void failedCachedMessageLookupFinishesOnce()
    {
        Fixture f;
        f.seed();
        f.online = false;
        // Reuse the same saved page with two pending lookups, to exercise a
        // late callback after the first lookup has failed.
        const auto   read    = f.context().read;
        auto         context = f.context();
        QDomDocument doc;
        doc.appendChild(doc.importNode(f.result("second", 1), true));
        const QString secondXml = doc.toString(-1);
        context.read            = [read, secondXml](const HistoryArchive::Key &key, const QString &before, int limit) {
            auto page   = read(key, before, limit);
            auto second = page.entries.first();
            second.uid  = QStringLiteral("second");
            second.xml  = secondXml;
            page.entries.append(second);
            return page;
        };
        int lookups = 0, writes = 0;
        context.lookupAsync
            = [&lookups](const HistoryArchive::Key &, const QString &, const QDateTime &, QObject *receiver,
                         std::function<void(HistorySync::CachedMessage, bool)> done) {
                  const bool ok = ++lookups > 1;
                  QTimer::singleShot(0, receiver, [done, ok] { done({}, ok); });
              };
        context.merge = [&writes](const HistoryArchive::Key &, const QString &, int, HistoryArchive::Page &) {
            ++writes;
            return true;
        };
        HistorySync sync(context, f.key.peer, false, {});
        QSignalSpy  done(&sync, &HistorySync::finished);
        sync.go();
        QTRY_COMPARE(done.count(), 1);
        QCoreApplication::processEvents();
        QCOMPARE(done.count(), 1);
        QVERIFY(!sync.success());
        QCOMPARE(lookups, 2);
        QCOMPARE(writes, 0);
        QVERIFY(f.wire.sent.isEmpty());
    }

    void encryptedLookupFailureDoesNotDecryptOrStore_data()
    {
        QTest::addColumn<bool>("own");
        QTest::newRow("archive-lookup") << false;
        QTest::newRow("own-plaintext") << true;
    }

    void encryptedLookupFailureDoesNotDecryptOrStore()
    {
        QFETCH(bool, own);
        Fixture f;
        auto   *cipher = new ArchiveCipher;
        cipher->setParent(&f.client);
        QVERIFY(f.client.encryptionManager()->registerMethod(cipher));
        auto context = f.context();
        int  lookups = 0;
        context.lookupAsync
            = [&lookups, own](const HistoryArchive::Key &, const QString &, const QDateTime &, QObject *receiver,
                              std::function<void(HistorySync::CachedMessage, bool)> done) {
                  ++lookups;
                  QTimer::singleShot(0, receiver, [done, own] { done({}, own); });
              };
        context.localPlaintextAsync
            = [&lookups](const HistoryArchive::Key &, const HistoryArchive::Entry &, QObject *receiver,
                         std::function<void(HistorySync::CachedMessage, bool)> done) {
                  ++lookups;
                  QTimer::singleShot(0, receiver, [done] { done({}, false); });
              };
        HistorySync sync(context, f.key.peer, false, {});
        QSignalSpy  done(&sync, &HistorySync::finished);
        sync.go();
        QTRY_COMPARE(f.wire.sent.size(), 1);
        auto raw = f.result("cipher", 1, "<encrypted xmlns='urn:psi:test:cipher'/>");
        if (own) {
            auto stanza = raw.firstChildElement("forwarded").firstChildElement("message");
            stanza.setAttribute("from", f.client.jid().full());
            stanza.setAttribute("to", f.key.peer);
        }
        QVERIFY(f.reply(f.wire.sent.last(), { raw }));
        QTRY_COMPARE(done.count(), 1);
        QVERIFY(!sync.success());
        QCOMPARE(lookups, own ? 2 : 1);
        QCOMPARE(cipher->decryptions, 0);
        QVERIFY(!HistoryArchive::readPage(f.db, f.key, {}, 40).found);
    }

    void failedQueuedArchiveStoreNeverCertifiesPage()
    {
        Fixture f;
        auto context = f.context();
        int writes = 0;
        context.mergeAsync = [&writes](const HistoryArchive::Key &, const QString &, int,
                                        HistoryArchive::Page page, QObject *receiver,
                                        std::function<void(HistoryArchive::Page, bool)> done) {
            ++writes;
            QTimer::singleShot(0, receiver, [page, done] { done(page, false); });
        };
        HistorySync sync(context, f.key.peer, false, {});
        QSignalSpy done(&sync, &HistorySync::finished);
        sync.go();
        QTRY_VERIFY(!f.wire.sent.isEmpty());
        QVERIFY(f.reply(f.wire.sent.last(), { f.result("new-uid", 1) }));
        QTRY_COMPARE(done.count(), 1);
        QVERIFY(!sync.success());
        QCOMPARE(writes, 1);
        QVERIFY(HistoryArchive::readPage(f.db, f.key, {}, 40).entries.isEmpty());
    }
    void offlineCacheNeedsNoQuery()
    {
        Fixture f;
        f.seed();
        f.online = false;
        f.client.close();
        HistorySync sync(f.context(), f.key.peer, false, {});
        QSignalSpy  done(&sync, &HistorySync::finished);
        sync.go();
        QTRY_COMPARE(done.size(), 1);
        QVERIFY(sync.success());
        QVERIFY(sync.fromCache());
        QVERIFY(f.wire.sent.isEmpty());
    }
    void ourOwnArchivedCiphertextUsesTheSendingDevicesPlaintext()
    {
        Fixture f;
        auto   *cipher = new ArchiveCipher;
        cipher->setParent(&f.client);
        QVERIFY(f.client.encryptionManager()->registerMethod(cipher));
        auto context = f.context();
        context.localPlaintext = [](const HistoryArchive::Key &, const HistoryArchive::Entry &identity) {
            HistorySync::CachedMessage cached;
            if (identity.messageId != "own-id")
                return cached;
            cached.message.setId(identity.messageId);
            cached.message.setFrom(Jid(identity.sender));
            cached.message.setTo(Jid("bob@example.test/phone"));
            cached.message.setType(Message::Type::Chat);
            cached.message.setBody("sent once");
            cached.message.setWasEncrypted(true);
            return cached;
        };
        HistorySync sync(context, f.key.peer, false, {});
        QSignalSpy  done(&sync, &HistorySync::finished);
        sync.go();
        QTRY_COMPARE(f.wire.sent.size(), 1);
        auto raw    = f.result("own-cipher", 1, "<encrypted xmlns='urn:psi:test:cipher'/>", "own-id");
        auto stanza = raw.firstChildElement("forwarded").firstChildElement("message");
        stanza.setAttribute("from", f.client.jid().full());
        stanza.setAttribute("to", "bob@example.test/phone");
        QVERIFY(f.reply(f.wire.sent.last(), { raw }));
        QTRY_COMPARE(done.size(), 1);
        QVERIFY(sync.success());
        QCOMPARE(cipher->decryptions, 0);
        QCOMPARE(sync.message("own-cipher").body(), QString("sent once"));
    }

    void sentForwardReusesLocalPlaintextWithoutDecryptingAgain()
    {
        Fixture f;
        auto   *cipher = new ArchiveCipher;
        cipher->setParent(&f.client);
        QVERIFY(f.client.encryptionManager()->registerMethod(cipher));
        auto sent = MessageForward::compose(Jid(f.key.peer), Jid("carol@example.test"), "inner", "quoted", {}, true);
        sent.setFrom(f.client.jid());
        sent.setId("outer");
        sent.setWasEncrypted(true);
        sent.setTimeStamp(QDateTime::fromString("2026-10-18T10:00:01Z", Qt::ISODate));
        QVERIFY(f.logLiveMessage(sent, true));
        auto raw    = f.result("uid", 1, "<encrypted xmlns='urn:psi:test:cipher'/>", "outer");
        auto stanza = raw.firstChildElement("forwarded").firstChildElement("message");
        stanza.setAttribute("from", sent.from().full());
        stanza.setAttribute("to", sent.to().full());
        HistorySync sync(f.context(), f.key.peer, false, {});
        QSignalSpy  done(&sync, &HistorySync::finished);
        sync.go();
        QTRY_COMPARE(f.wire.sent.size(), 1);
        QVERIFY(f.reply(f.wire.sent.last(), { raw }));
        QTRY_COMPARE(done.size(), 1);
        QVERIFY(sync.success());
        QCOMPARE(cipher->decryptions, 0);
        QVERIFY(!sync.protocolOnly("uid"));
        const auto message = sync.message("uid");
        QVERIFY(MessageForward::hasQuote(message));
        QCOMPARE(message.forwarded().message().body(), QStringLiteral("quoted"));
        QVERIFY(!message.forwarded().timeStamp().isValid());
    }

    void archivedForwardTrustsOnlyAuthenticatedContent_data()
    {
        QTest::addColumn<bool>("encrypted");
        QTest::addColumn<bool>("injected");
        QTest::newRow("plain-quote") << false << false;
        QTest::newRow("protected-quote") << true << false;
        QTest::newRow("outside-body-only-encryption") << true << true;
    }

    void archivedForwardTrustsOnlyAuthenticatedContent()
    {
        QFETCH(bool, encrypted);
        QFETCH(bool, injected);
        Fixture f;
        auto   *cipher = new ArchiveCipher;
        cipher->setParent(&f.client);
        QVERIFY(f.client.encryptionManager()->registerMethod(cipher));
        const auto quote = QStringLiteral(
            "<forwarded xmlns='urn:xmpp:forward:0'><delay xmlns='urn:xmpp:delay' stamp='2025-09-01T09:00:00Z'/>"
            "<message xmlns='jabber:client' id='inner' from='carol@example.test'><body>quoted</body>"
            "<body xml:lang='fr'>citation</body><subject xml:lang='fr'>Sujet</subject>"
            "<unstyled xmlns='urn:xmpp:styling:0'/>"
            "<retract xmlns='urn:xmpp:message-retract:1' id='other'/></message></forwarded>");
        QString payload;
        if (encrypted)
            payload = QStringLiteral("<encrypted xmlns='urn:psi:test:cipher'/>");
        if (encrypted && !injected)
            cipher->authenticatedQuote = f.xml(quote);
        else
            payload += quote;

        for (bool online : { true, false }) {
            f.online = online;
            if (!online)
                f.client.close();
            HistorySync sync(f.context(), f.key.peer, false, {});
            QSignalSpy  done(&sync, &HistorySync::finished);
            sync.go();
            if (online) {
                QTRY_COMPARE(f.wire.sent.size(), 1);
                QVERIFY(f.reply(f.wire.sent.last(), { f.result("uid", 1, payload, "outer") }));
            }
            QTRY_COMPARE(done.size(), 1);
            QVERIFY(sync.success());
            QCOMPARE(cipher->decryptions, encrypted ? 1 : 0);
            QVERIFY(!sync.protocolOnly("uid"));
            const auto message = sync.message("uid");
            QCOMPARE(message.id(), QStringLiteral("outer"));
            QCOMPARE(message.from().bare(), f.key.peer);
            QVERIFY(message.retraction().isEmpty());
            if (injected) {
                QCOMPARE(message.body(), QStringLiteral("decrypted"));
                QCOMPARE(message.forwarded().type(), Forwarding::ForwardedNone);
            } else {
                QVERIFY(message.body().isEmpty());
                QCOMPARE(message.forwarded().type(), Forwarding::ForwardedMessage);
                QCOMPARE(message.forwarded().message().body(), QStringLiteral("quoted"));
                QVERIFY(message.forwarded().message().retraction().isEmpty());
                QCOMPARE(MessageForward::quote(message, "fr-CA").text, QString("Sujet\ncitation"));
                QVERIFY(message.forwarded().message().stylingDisabled());
            }
            QCOMPARE(HistoryArchive::recentChats(f.db).value({ f.key.account, f.key.peer }),
                     QDateTime::fromString("2026-10-18T10:00:01Z", Qt::ISODate).toMSecsSinceEpoch());
        }
    }

    void protocolOnlyArchiveFailureIsNotAChatMessage()
    {
        Fixture f;
        auto *cipher = new ArchiveCipher;
        cipher->fail = true;
        cipher->setParent(&f.client);
        QVERIFY(f.client.encryptionManager()->registerMethod(cipher));
        const auto encrypted = QStringLiteral("<encrypted xmlns='test:archive-control' kind='control'/>");
        const auto withPayload = QStringLiteral("<encrypted xmlns='test:archive-control' kind='content'/>");
        auto control = f.result("key-only", 1, encrypted);
        auto text = f.result("user-content", 2, withPayload);
        for (const auto &result : { control, text }) {
            auto stanza = result.firstChildElement("forwarded").firstChildElement("message");
            stanza.setAttribute("from", f.client.jid().full());
            stanza.setAttribute("to", f.key.peer);
        }
        HistorySync sync(f.context(), f.key.peer, false, {});
        QSignalSpy done(&sync, &HistorySync::finished);
        sync.go();
        QTRY_COMPARE(f.wire.sent.size(), 1);
        QVERIFY(f.reply(f.wire.sent.last(), { control, text }));
        QTRY_COMPARE(done.size(), 1);
        QVERIFY(sync.success());
        QCOMPARE(cipher->decryptions, 2);
        QCOMPARE(sync.entries().size(), 2);
        QVERIFY(sync.protocolOnly("key-only"));
        QVERIFY(!sync.protocolOnly("user-content"));
        QCOMPARE(sync.message("user-content").decryptionFailure(), Message::DecryptionFailure::NotForThisDevice);
        QVERIFY(!sync.message("user-content").body().isEmpty());
        const auto page = HistoryArchive::readPage(f.db, f.key, "", 40);
        QVERIFY(page.found);
        QCOMPARE(page.entries.size(), 2);
        QCOMPARE(page.entries.first().uid, QString("key-only"));
        QCOMPARE(page.entries.last().uid, QString("user-content"));
        // readPage returns archive topology, not the stored plaintext projection.
        // Verify the flags on the persisted event instead of the empty Entry::extra.
        QSqlQuery q(f.db);
        QVERIFY(q.prepare("SELECT extra_data FROM events WHERE id=:id"));
        for (const auto &entry : page.entries) {
            QVERIFY(entry.eventId > 0);
            q.bindValue(":id", entry.eventId);
            QVERIFY(q.exec());
            QVERIFY(q.next());
            const auto extra = QJsonDocument::fromJson(q.value(0).toString().toUtf8()).object();
            QVERIFY(extra.contains("psi:decoded"));
            QCOMPARE(extra.value("psi:protocol-only").toBool(), entry.uid == QStringLiteral("key-only"));
            QVERIFY(extra.value("psi:decryption-error").toBool());
            QVERIFY(!extra.value("psi:decoded").toBool());
            q.finish();
        }
    }

    void undecodedCiphertextKeepsCoverageAndCanBeRetriedOffline()
    {
        Fixture f;
        auto   *cipher = new ArchiveCipher;
        cipher->setParent(&f.client);
        cipher->fail = true;
        QVERIFY(f.client.encryptionManager()->registerMethod(cipher));
        HistorySync sync(f.context(), f.key.peer, false, {});
        QSignalSpy  done(&sync, &HistorySync::finished);
        sync.go();
        QTRY_COMPARE(f.wire.sent.size(), 1);
        QVERIFY(f.reply(f.wire.sent.last(), { f.result("cipher", 1,
            "<encrypted xmlns='urn:psi:test:cipher'/><subject>Unverified subject</subject>"
            "<replace xmlns='urn:xmpp:message-correct:0' id='other-message'/>") }));
        QTRY_COMPARE(done.size(), 1);
        QVERIFY(sync.success());
        QCOMPARE(cipher->decryptions, 1);
        QVERIFY(sync.message("cipher").wasEncrypted());
        QVERIFY(sync.message("cipher").subject().isEmpty());
        QVERIFY(sync.message("cipher").replaceId().isEmpty());
        QVERIFY(HistoryArchive::readPage(f.db, f.key, "", 40).found);
        QSqlQuery q(f.db);
        QVERIFY(q.exec("SELECT m_text FROM events"));
        QVERIFY(q.next());
        QVERIFY(q.value(0).toString().isEmpty());
        q.finish();
        f.online = false;
        f.client.close();
        cipher->fail = false;
        HistorySync retry(f.context(), f.key.peer, false, {});
        QSignalSpy  loaded(&retry, &HistorySync::finished);
        retry.go();
        QTRY_COMPARE(loaded.size(), 1);
        QVERIFY(retry.success());
        QCOMPARE(cipher->decryptions, 2);
        QCOMPARE(retry.message("cipher").body(), QString("decrypted"));
        QCOMPARE(f.wire.sent.size(), 1);
    }

    void peersClientIdCannotSelectOurOwnPlaintext()
    {
        Fixture f;
        auto   *cipher = new ArchiveCipher;
        cipher->fail   = true;
        cipher->setParent(&f.client);
        QVERIFY(f.client.encryptionManager()->registerMethod(cipher));
        auto context = f.context();
        int  lookups = 0;
        context.localPlaintext = [&lookups](const HistoryArchive::Key &, const HistoryArchive::Entry &) {
            ++lookups;
            return HistorySync::CachedMessage {};
        };
        HistorySync sync(context, f.key.peer, false, {});
        QSignalSpy  done(&sync, &HistorySync::finished);
        sync.go();
        QTRY_COMPARE(f.wire.sent.size(), 1);
        QVERIFY(f.reply(f.wire.sent.last(),
                        { f.result("peer-cipher", 1, "<encrypted xmlns='urn:psi:test:cipher'/>", "own-id") }));
        QTRY_COMPARE(done.size(), 1);
        QVERIFY(sync.success());
        QCOMPARE(lookups, 0);
        QCOMPARE(cipher->decryptions, 1);
    }

    void outgoingPlaintextCannotBeAppliedToAnotherConversation()
    {
        Fixture f;
        QVERIFY(f.logOwnMessage(false));
        auto *cipher = new ArchiveCipher;
        cipher->fail = true;
        cipher->setParent(&f.client);
        QVERIFY(f.client.encryptionManager()->registerMethod(cipher));
        HistorySync sync(f.context(), f.key.peer, false, {});
        QSignalSpy  done(&sync, &HistorySync::finished);
        sync.go();
        QTRY_COMPARE(f.wire.sent.size(), 1);
        auto raw    = f.result("wrong-peer", 1, "<encrypted xmlns='urn:psi:test:cipher'/>", "own-id");
        auto stanza = raw.firstChildElement("forwarded").firstChildElement("message");
        stanza.setAttribute("from", f.client.jid().full());
        stanza.setAttribute("to", "charlie@example.test");
        QVERIFY(f.reply(f.wire.sent.last(), { raw }));
        QTRY_COMPARE(done.size(), 1);
        QVERIFY(!sync.success());
        QVERIFY(sync.archive().isEmpty());
        QSqlQuery q(f.db);
        QVERIFY(q.exec("SELECT count(*) FROM archive_items"));
        QVERIFY(q.next());
        QCOMPARE(q.value(0).toInt(), 0);
    }

    void archivedMucUsesHistoricalSenderOrCachedPlaintext_data()
    {
        QTest::addColumn<bool>("cached");
        QTest::newRow("historical-sender") << false;
        QTest::newRow("own-echo-cache") << true;
    }

    void archivedMucUsesHistoricalSenderOrCachedPlaintext()
    {
        QFETCH(bool, cached);
        Fixture f;
        f.key.peer = f.key.archive = QStringLiteral("room@conference.example.test");
        f.key.room = true;
        auto *cipher = new ArchiveCipher;
        cipher->setParent(&f.client);
        QVERIFY(f.client.encryptionManager()->registerMethod(cipher));
        const QString uid = QStringLiteral("room-uid");
        const Jid occupant(f.key.peer + QStringLiteral("/old-nick"));
        const auto stamp = QDateTime::fromString("2026-10-18T10:00:01Z", Qt::ISODate);
        auto context = f.context();
        context.lookup = [=](const HistoryArchive::Key &key, const QString &id, const QDateTime &) {
            HistorySync::CachedMessage value;
            if (cached && key.room && key.peer == occupant.bare() && id == uid) {
                value.message.setType(Message::Type::Groupchat);
                value.message.setFrom(occupant);
                value.message.setId(QStringLiteral("client-id"));
                value.message.setBody(QStringLiteral("sent before rejoin"));
                value.message.setTimeStamp(stamp);
                value.message.setWasEncrypted(true);
                value.message.addStanzaId({Jid(key.peer), uid});
            }
            return value;
        };
        HistorySync sync(context, f.key.peer, true, {});
        QSignalSpy done(&sync, &HistorySync::finished);
        sync.go();
        QTRY_COMPARE(f.wire.sent.size(), 1);
        auto raw = f.result(uid, 1,
            "<encrypted xmlns='urn:psi:test:cipher'/>"
            "<x xmlns='http://jabber.org/protocol/muc#user'><item jid='bob@example.test/old-device'/></x>",
            QStringLiteral("client-id"));
        auto stanza = raw.firstChildElement("forwarded").firstChildElement("message");
        stanza.setAttribute("type", "groupchat");
        stanza.setAttribute("from", occupant.full());
        stanza.removeAttribute("to");
        QVERIFY(f.reply(f.wire.sent.last(), {raw}));
        QTRY_COMPARE(done.size(), 1);
        QVERIFY2(sync.success(), qPrintable(sync.statusString()));
        QCOMPARE(cipher->decryptions, cached ? 0 : 1);
        QCOMPARE(sync.message(uid).body(), cached ? QStringLiteral("sent before rejoin") : QStringLiteral("decrypted"));
        if (!cached) {
            QVERIFY(cipher->replay);
            QCOMPARE(cipher->mucRealSender, QStringLiteral("bob@example.test"));
        }
    }

    void duplicateReplayWithoutLoggingDoesNotWriteOrDecryptAgain()
    {
        Fixture f;
        auto *cipher = new ArchiveCipher;
        cipher->duplicate = true;
        cipher->setParent(&f.client);
        QVERIFY(f.client.encryptionManager()->registerMethod(cipher));
        auto context = f.context();
        context.logging = [] { return false; };
        int lookups = 0;
        context.lookup = [&lookups](const HistoryArchive::Key &, const QString &, const QDateTime &) {
            ++lookups;
            return HistorySync::CachedMessage {};
        };
        context.merge = [](const HistoryArchive::Key &, const QString &, int, HistoryArchive::Page &) {
            qFatal("History logging is disabled");
            return false;
        };
        HistorySync sync(context, f.key.peer, false, {});
        QSignalSpy done(&sync, &HistorySync::finished);
        sync.go();
        QTRY_COMPARE(f.wire.sent.size(), 1);
        QVERIFY(f.reply(f.wire.sent.last(), { f.result("replayed", 1, "<encrypted xmlns='test:cipher'/>") }));
        QTRY_COMPARE(done.size(), 1);
        QVERIFY(sync.success());
        QCOMPARE(cipher->decryptions, 1);
        QCOMPARE(lookups, 2);
        QCOMPARE(sync.entries().size(), 1);
        QVERIFY(sync.message("replayed").decryptionFailure() == Message::DecryptionFailure::Failed);
        QSqlQuery q(f.db);
        QVERIFY(q.exec("SELECT count(*) FROM events") && q.next());
        QCOMPARE(q.value(0).toInt(), 0);
    }

    void lockedPqArchiveDoesNotDisplayFallbackAsPlaintext()
    {
        Fixture f;
        HistorySync sync(f.context(), f.key.peer, false, {});
        QSignalSpy done(&sync, &HistorySync::finished);
        sync.go();
        QTRY_COMPARE(f.wire.sent.size(), 1);
        QVERIFY(f.reply(f.wire.sent.last(), { f.result("locked", 1,
            "<encrypted xmlns='urn:monocles:omemo-pq:1'/><body>fallback</body>") }));
        QTRY_COMPARE(done.size(), 1);
        QVERIFY(sync.success());
        QVERIFY(sync.message("locked").decryptionFailure() == Message::DecryptionFailure::Failed);
        QVERIFY(sync.message("locked").body() != QStringLiteral("fallback"));
    }

    void forwardDecryptedCorrectionFromExactOfflineRevision()
    {
        Fixture f;
        f.seed("edge");
        auto *cipher = new ArchiveCipher;
        cipher->correctionTarget = "seed";
        cipher->setParent(&f.client);
        QVERIFY(f.client.encryptionManager()->registerMethod(cipher));
        qint64 revision = 0;
        {
            HistorySync sync(f.context(), f.key.peer, false, {});
            QSignalSpy done(&sync, &HistorySync::finished);
            sync.go();
            QTRY_COMPARE(f.wire.sent.size(), 1);
            QVERIFY(f.reply(f.wire.sent.last(), { f.result("edit", 5, "<encrypted xmlns='test:cipher'/>") }));
            QTRY_COMPARE(done.size(), 1);
            QVERIFY(sync.success());
            QCOMPARE(sync.message("edit").replaceId(), QString("seed"));
            QCOMPARE(MessageForward::sourceText(sync.message("edit"), false, false), QString("decrypted"));
            revision = HistoryArchive::readPage(f.db, f.key, {}, 40).entries.last().eventId;
            QVERIFY(revision > 0);
        }
        f.online = false;
        f.client.close();
        const auto requests = f.wire.sent.size();
        const auto record = HistoryArchive::resolvedRecord(f.db, revision, nullptr, true);
        QVERIFY(!record.isEmpty());
        Message restored;
        restored.setBody(record.value("m_text").toString());
        HistoryMessageExtras::restore(record.value("extra_data").toString(), restored);
        QCOMPARE(MessageForward::sourceText(restored, false, false), QString("decrypted"));
        QCOMPARE(cipher->decryptions, 1);
        QCOMPARE(f.wire.sent.size(), requests);
    }

    void archiveDecryptionUsesReplayAndCachedPlaintext()
    {
        Fixture f;
        auto   *cipher = new ArchiveCipher;
        cipher->setParent(&f.client);
        QVERIFY(f.client.encryptionManager()->registerMethod(cipher));
        auto context = f.context();
        int observed = 0;
        context.observeDecryption = [&](const QString &id, EncryptionJob *job) {
            QCOMPARE(id, cipher->id());
            QVERIFY(job);
            ++observed;
        };
        HistorySync sync(context, f.key.peer, false, {});
        QSignalSpy  done(&sync, &HistorySync::finished);
        sync.go();
        QTRY_COMPARE(f.wire.sent.size(), 1);
        QVERIFY(f.reply(f.wire.sent.last(), { f.result("cipher", 1, "<encrypted xmlns='urn:psi:test:cipher'/>") }));
        QTRY_COMPARE(done.size(), 1);
        QVERIFY(sync.success());
        QCOMPARE(cipher->decryptions, 1);
        QVERIFY(cipher->replay);
        QCOMPARE(observed, 1);
        QCOMPARE(cipher->archiveTimestamp, QDateTime::fromString("2026-10-18T10:00:01Z", Qt::ISODate));
        QCOMPARE(sync.message("cipher").body(), QString("decrypted"));
        f.online = false;
        f.client.close();
        HistorySync cached(f.context(), f.key.peer, false, {});
        QSignalSpy  loaded(&cached, &HistorySync::finished);
        cached.go();
        QTRY_COMPARE(loaded.size(), 1);
        QVERIFY(cached.success());
        QCOMPARE(cipher->decryptions, 1);
        QCOMPARE(cached.message("cipher").body(), QString("decrypted"));
    }

    void sentDisplayedCursorSurvivesRestartOutsideThePreloadedPage()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("history.db");
        {
            Fixture f(path);
            f.seed();
            QVERIFY(f.logOwnMessage(true, "seed")); // Legacy marker has no timestamp.
            QVERIFY(f.db.transaction());
            QSqlQuery q(f.db);
            q.prepare("INSERT INTO events(contact_id,type,direction,date,history_date_ms,m_text,extra_data) "
                      "VALUES(1,1,2,:date,:time,'','{}')");
            for (int i = 0; i < 200; ++i) {
                const auto time = QDateTime::fromString("2026-10-18T10:00:00Z", Qt::ISODate).addSecs(100 + i);
                q.bindValue(":date", time);
                q.bindValue(":time", time.toMSecsSinceEpoch());
                QVERIFY(q.exec());
            }
            QVERIFY(f.db.commit());
        }
        {
            Fixture f(path);
            QCOMPARE(HistoryArchive::localRecords(f.db, f.key.account, f.key.peer, 0, 40).size(), 40);
            const auto cursor = HistoryArchive::sentDisplayedCursor(f.db, f.key.account, f.key.peer);
            QCOMPARE(cursor.messageId, QString("seed"));
            QCOMPARE(cursor.time, QDateTime::fromString("2026-10-18T10:00:00Z", Qt::ISODate));
            QVERIFY(cursor.eventId > 0);
        }
    }

    void indexedPageRetainsMessageStateAfterDatabaseAndClientRestart()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("history.db");
        HistorySync::Query seek { HistorySync::Query::Index, {}, 400, 1, 1000 };
        {
            Fixture f(path);
            HistorySync original(f.context(), seek, f.key.peer, false);
            QSignalSpy originalDone(&original, &HistorySync::finished);
            original.go();
            QTRY_COMPARE(f.wire.sent.size(), 1);
            QVERIFY(f.reply(f.wire.sent.last(), { f.result("original-uid", 400, "<body>old text</body>", "original") },
                            false, 400, 1000));
            QTRY_COMPARE(originalDone.size(), 1);
            QVERIFY(original.success());
            HistorySync tail(f.context(), f.key.peer, false, {}, nullptr, 2);
            QSignalSpy tailDone(&tail, &HistorySync::finished);
            tail.go();
            QTRY_COMPARE(f.wire.sent.size(), 2);
            QVERIFY(f.reply(f.wire.sent.last(), {
                f.result("edit-uid", 415, "<body>edited text</body><replace xmlns='urn:xmpp:message-correct:0' id='original'/>", "edit"),
                f.result("retraction-uid", 420, "<retract xmlns='urn:xmpp:message-retract:1' id='original'/>", "retraction")
            }, false));
            QTRY_COMPARE(tailDone.size(), 1);
            QVERIFY(tail.success());
            QVERIFY(f.logOwnMessage(true, "original"));
        }
        {
            Fixture f(path);
            HistorySync reopened(f.context(), seek, f.key.peer, false);
            QSignalSpy done(&reopened, &HistorySync::finished);
            reopened.go();
            QTRY_COMPARE(done.size(), 1);
            QVERIFY(reopened.success() && reopened.fromCache());
            QVERIFY(f.wire.sent.isEmpty());
            QCOMPARE(reopened.archive().size(), 1); // No correction/retraction/marker on this page.
            const auto row = HistoryArchive::resolvedRecord(f.db, reopened.eventId("original-uid"));
            QCOMPARE(row.value("m_text").toString(), QString("edited text"));
            QCOMPARE(row.value("message_flags").toInt(),
                     int(MessageState::Displayed | MessageState::Edited | MessageState::Retracted));
        }
    }

#ifdef PSI_TEST_REAL_OMEMO
    void realMucSelfEchoCanBeReadFromMamWithoutLocalLogging()
    {
        Fixture       f;
        const Jid     room(QStringLiteral("room@conference.example.test"));
        const QString nick     = QStringLiteral("Alice");
        const auto    occupant = room.withResource(nick);
        f.key.room             = true;
        f.key.archive = f.key.peer = room.bare();
        Endpoint alice(QStringLiteral("alice"));
        Endpoint bob(QStringLiteral("bob"));
        pep.clear();
        for (auto *endpoint : { &alice, &bob }) {
            if (!endpoint->omemo->supportedProtocols().testFlag(OmemoProtocol::Omemo2))
                QSKIP("OMEMO 2 unavailable");
            QVERIFY(wait(endpoint->omemo->setUp(), alice, bob)->success());
        }
        QVERIFY(alice.client.groupChatJoin(room.domain(), room.node(), nick));
        alice.stream.inject(f.xml(QStringLiteral("<presence xmlns='jabber:client' from='%1'/>").arg(occupant.full())));

        Message sent(room);
        sent.setId(QStringLiteral("sent-room-message"));
        sent.setType(Message::Type::Groupchat);
        sent.setBody(QStringLiteral("sent before rejoin"));
        EncryptionContext send;
        send.recipients = { bob.jid.bare() };
        QDomDocument wire;
        onStanza = [&](const Endpoint &source, QDomElement &stanza) {
            if (source.jid == alice.jid && stanza.attribute("type") == QLatin1String("groupchat"))
                wire.appendChild(wire.importNode(stanza, true));
        };
        auto *job = wait(alice.client.sendMessageEncrypted(sent, OmemoEncryption::methodId(), send), alice, bob);
        pump(alice, bob);
        onStanza = {};
        QVERIFY(job->success());
        auto echo = wire.documentElement();
        QVERIFY(!echo.isNull());
        echo.setAttribute("from", occupant.full());
        echo.setAttribute("to", alice.jid.full());
        alice.stream.inject(echo); // Confirmed by the room, with local logging disabled.
        alice.client.groupChatLeave(room.domain(), room.node());
        pump(alice, bob);

        auto context    = f.context();
        context.client  = &alice.client;
        context.owner   = Jid(alice.jid.bare());
        context.logging = [] { return false; };
        HistorySync sync(context, room.bare(), true, {});
        QSignalSpy  done(&sync, &HistorySync::finished);
        alice.stream.written.clear();
        sync.go();
        QTRY_VERIFY(!alice.stream.written.isEmpty());
        auto result    = f.result("room-uid", 1);
        auto forwarded = result.firstChildElement("forwarded");
        auto archived  = forwarded.ownerDocument().importNode(echo, true).toElement();
        archived.removeAttribute("to");
        forwarded.replaceChild(archived, forwarded.firstChildElement("message"));
        QVERIFY(f.reply(alice.stream.written.last(), { result }, true, -1, -1, &alice.client));
        QTRY_COMPARE(done.size(), 1);
        QVERIFY2(sync.success(), qPrintable(sync.statusString()));
        QCOMPARE(sync.message("room-uid").body(), sent.body());
        QVERIFY(sync.message("room-uid").wasEncrypted());
        QVERIFY(HistoryArchive::localRecords(f.db, f.key.account, f.key.peer, 0, 40).isEmpty());
        pep.clear();
    }

    void realOmemoHistorySurvivesDatabaseAndClientRestart_data()
    {
        QTest::addColumn<QString>("profile");
        QTest::addColumn<bool>("deliveredLive");
        QTest::addColumn<bool>("lateLookup");
        QTest::newRow("omemo2") << QStringLiteral("omemo2") << false << false;
        QTest::newRow("legacy") << QStringLiteral("legacy") << false << false;
        QTest::newRow("omemo2-live") << QStringLiteral("omemo2") << true << false;
        QTest::newRow("legacy-live") << QStringLiteral("legacy") << true << false;
        QTest::newRow("omemo2-live-after-first-lookup") << QStringLiteral("omemo2") << true << true;
        QTest::newRow("legacy-live-after-first-lookup") << QStringLiteral("legacy") << true << true;
    }

    void realOmemoHistorySurvivesDatabaseAndClientRestart()
    {
        QFETCH(QString, profile);
        QFETCH(bool, deliveredLive);
        QFETCH(bool, lateLookup);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("history.db");
        const QString incoming = QStringLiteral("real incoming OMEMO text");
        const QString outgoing = QStringLiteral("sent before restart");
        {
            Fixture f(path);
            Endpoint alice(QStringLiteral("alice"));
            Endpoint bob(QStringLiteral("bob"));
            const auto protocol = profile == QLatin1String("omemo2") ? OmemoProtocol::Omemo2
                                                                      : OmemoProtocol::Legacy;
            if (!alice.omemo->supportedProtocols().testFlag(protocol)
                || !bob.omemo->supportedProtocols().testFlag(protocol))
                QSKIP("OMEMO wire profile unavailable");
            pep.clear();
            for (auto *endpoint : { &alice, &bob })
                QVERIFY(wait(endpoint->omemo->setUp(), alice, bob)->success());

            QString    sentFingerprint;
            const auto encryptForArchive = [&](Endpoint &sender, Endpoint &recipient, const QString &uid,
                                                const QString &id, const QString &body, int second) {
                QDomDocument doc;
                auto stanza = doc.createElementNS(QStringLiteral("jabber:client"), QStringLiteral("message"));
                doc.appendChild(stanza);
                stanza.setAttribute(QStringLiteral("from"), sender.jid.full());
                stanza.setAttribute(QStringLiteral("to"), recipient.jid.full());
                stanza.setAttribute(QStringLiteral("type"), QStringLiteral("chat"));
                stanza.setAttribute(QStringLiteral("id"), id);
                auto text = doc.createElementNS(QStringLiteral("jabber:client"), QStringLiteral("body"));
                text.appendChild(doc.createTextNode(body));
                stanza.appendChild(text);
                EncryptionContext encryption;
                encryption.recipients = { recipient.jid.bare() };
                encryption.options.insert(QStringLiteral("omemoProtocol"), profile);
                auto *session = sender.client.encryptionManager()->startSession(
                    OmemoEncryption::methodId(), EncryptionMethod::XmppStanza, encryption);
                check(session != nullptr, "Cannot create real OMEMO session");
                auto *job = wait(session->encrypt(stanza), alice, bob);
                check(job->success(), "Cannot encrypt MAM test message");
                if (&sender == &alice)
                    sentFingerprint
                        = HistoryArchive::ciphertextIdentity(job->metadata().methodId, job->metadata().ciphertextFingerprint);
                auto raw = f.result(uid, second, QStringLiteral("<body/>"), id);
                auto forwarded = raw.firstChildElement(QStringLiteral("forwarded"));
                auto old = forwarded.firstChildElement(QStringLiteral("message"));
                auto cipher = forwarded.ownerDocument().importNode(job->stanza(), true).toElement();
                forwarded.replaceChild(cipher, old);
                check(!cipher.firstChildElement(QStringLiteral("encrypted")).isNull(),
                      "Test fixture lost OMEMO ciphertext");
                session->close();
                QDomDocument wire;
                wire.appendChild(wire.importNode(raw, true));
                return f.xml(wire.toString(-1));
            };

            const auto received = encryptForArchive(bob, alice, QStringLiteral("real-in"), QStringLiteral("remote-id"),
                                                    incoming, 0);
            const auto sent = encryptForArchive(alice, bob, QStringLiteral("real-out"), QStringLiteral("own-id"),
                                                outgoing, 1);
            if (deliveredLive) {
                // The server delivers the ciphertext live before the MAM query
                // and does not attach a live stanza-id. Signal consumes the key.
                Message    live;
                QString    fingerprint;
                const auto delivery
                    = connect(&alice.client, &Client::messageReceived, &alice.client, [&](const Message &message) {
                          live = message;
                          if (const auto *metadata = alice.client.currentEncryptionMetadata())
                              fingerprint
                                  = HistoryArchive::ciphertextIdentity(metadata->methodId, metadata->ciphertextFingerprint);
                      });
                auto delivered = received.firstChildElement("forwarded").firstChildElement("message");
                delivered.removeAttribute("id");
                alice.stream.inject(delivered);
                QTRY_COMPARE(live.body(), incoming);
                disconnect(delivery);
                QVERIFY(!fingerprint.isEmpty());
                live.setTimeStamp(QDateTime::fromString("2026-10-18T10:00:00Z", Qt::ISODate));
                QVERIFY(f.logLiveMessage(live, false, fingerprint));

                Message recorded(Jid(f.key.peer));
                recorded.setFrom(alice.jid);
                recorded.setType(Message::Type::Chat);
                recorded.setId(QStringLiteral("own-id"));
                recorded.setBody(outgoing);
                recorded.setWasEncrypted(true);
                recorded.setTimeStamp(QDateTime::fromString("2026-10-18T10:00:01Z", Qt::ISODate));
                QVERIFY(!sentFingerprint.isEmpty());
                QVERIFY(f.logLiveMessage(recorded, true, sentFingerprint));
                auto archived = sent.firstChildElement("forwarded").firstChildElement("message");
                archived.setAttribute("from", alice.jid.bare());
                archived.setAttribute("id", QStringLiteral("archived-own-id"));
                auto       payload = archived.firstChildElement("encrypted").firstChildElement("payload").firstChild();
                const auto base64  = payload.nodeValue();
                payload.setNodeValue(base64.left(12) + QStringLiteral("\n  ") + base64.mid(12));
            } else {
                // The outgoing stanza has no key for the sending device.
                QVERIFY(f.logOwnMessage(false));
            }
            pump(alice, bob);
            alice.stream.written.clear();

            auto context = f.context();
            context.client = &alice.client;
            context.owner = Jid(alice.jid.bare());
            int incomingLookups = 0;
            if (deliveredLive) {
                context.localPlaintextAsync = [read = std::move(context.localPlaintext), lateLookup, &incomingLookups](
                                                  const HistoryArchive::Key &key, const HistoryArchive::Entry &identity,
                                                  QObject                                              *receiver,
                                                  std::function<void(HistorySync::CachedMessage, bool)> done) {
                    const bool miss = identity.direction == 2 && ++incomingLookups == 1 && lateLookup;
                    QTimer::singleShot(0, receiver, [read, key, identity, done, miss] {
                        done(miss ? HistorySync::CachedMessage {} : read(key, identity), true);
                    });
                };
            }
            HistorySync sync(context, f.key.peer, false, {});
            QSignalSpy done(&sync, &HistorySync::finished);
            sync.go();
            QTRY_VERIFY(!alice.stream.written.isEmpty());
            const auto request = alice.stream.written.takeLast();
            QVERIFY(f.reply(request, { received, sent }, true, -1, -1, &alice.client));
            QTRY_COMPARE(done.size(), 1);
            QVERIFY2(sync.success(), qPrintable(sync.statusString()));
            QCOMPARE(sync.message(QStringLiteral("real-in")).body(), incoming);
            QCOMPARE(sync.message(QStringLiteral("real-out")).body(), outgoing);
            if (deliveredLive)
                QCOMPARE(incomingLookups, lateLookup ? 2 : 1);
            QVERIFY(sync.message(QStringLiteral("real-in")).wasEncrypted());
            QVERIFY(sync.message(QStringLiteral("real-out")).wasEncrypted());

            QSqlQuery q(f.db);
            QVERIFY(q.exec("SELECT i.uid,e.m_text,e.extra_data FROM archive_items i JOIN events e ON e.id=i.event_id "
                           "ORDER BY i.uid"));
            for (const auto &body : { incoming, outgoing }) {
                QVERIFY(q.next());
                QCOMPARE(q.value(1).toString(), body);
                const auto extra = QJsonDocument::fromJson(q.value(2).toString().toUtf8()).object();
                QVERIFY(extra.value("psi:decoded").toBool());
                QVERIFY(extra.value("psi:encrypted").toBool());
                QVERIFY(!extra.value("psi:decryption-error").toBool());
                if (body == incoming)
                    QVERIFY(!extra.value("psi:ciphertext-fingerprint").toString().isEmpty());
            }
            QVERIFY(!q.next());
            pep.clear();
        }
        {
            // Fresh Client and freshly opened on-disk SQLite, with no OMEMO
            // method or session at all. Recovery must use the saved plaintext,
            // not try to decrypt the old ciphertext or fetch it again.
            Fixture f(path);
            f.online = false;
            HistorySync sync(f.context(), f.key.peer, false, {});
            QSignalSpy done(&sync, &HistorySync::finished);
            sync.go();
            QTRY_COMPARE(done.size(), 1);
            QVERIFY2(sync.success(), qPrintable(sync.statusString()));
            QVERIFY(sync.fromCache());
            QVERIFY(f.wire.sent.isEmpty());
            QCOMPARE(sync.message(QStringLiteral("real-in")).body(), incoming);
            QCOMPARE(sync.message(QStringLiteral("real-out")).body(), outgoing);
            QVERIFY(sync.message(QStringLiteral("real-in")).wasEncrypted());
            QVERIFY(sync.message(QStringLiteral("real-out")).wasEncrypted());
            const auto rows = HistoryArchive::localRecords(f.db, f.key.account, f.key.peer, 0, 40);
            QCOMPARE(rows.size(), 2);
            QCOMPARE(rows.at(0).value("m_text").toString(), incoming);
            QCOMPARE(rows.at(1).value("m_text").toString(), outgoing);
        }
    }
#endif

    void receivedPlaintextSurvivesDatabaseAndClientRestart()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("history.db");
        {
            Fixture f(path);
            auto   *cipher = new ArchiveCipher;
            cipher->setParent(&f.client);
            QVERIFY(f.client.encryptionManager()->registerMethod(cipher));
            HistorySync sync(f.context(), f.key.peer, false, {});
            QSignalSpy  done(&sync, &HistorySync::finished);
            sync.go();
            QTRY_COMPARE(f.wire.sent.size(), 1);
            QVERIFY(f.reply(f.wire.sent.last(), { f.result("cipher", 1, "<encrypted xmlns='urn:psi:test:cipher'/>") }));
            QTRY_COMPARE(done.size(), 1);
            QVERIFY(sync.success());
            QCOMPARE(cipher->decryptions, 1);
        }
        {
            Fixture f(path);
            auto   *cipher = new ArchiveCipher;
            cipher->fail   = true; // A consumed ratchet key is no longer usable.
            cipher->setParent(&f.client);
            QVERIFY(f.client.encryptionManager()->registerMethod(cipher));
            f.online = false;
            HistorySync sync(f.context(), f.key.peer, false, {});
            QSignalSpy  done(&sync, &HistorySync::finished);
            sync.go();
            QTRY_COMPARE(done.size(), 1);
            QVERIFY(sync.success() && sync.fromCache());
            QCOMPARE(sync.message("cipher").body(), QString("decrypted"));
            QCOMPARE(cipher->decryptions, 0);
            QVERIFY(f.wire.sent.isEmpty());
        }
    }

    void outgoingPlaintextAndMarkersSurviveDatabaseAndClientRestart_data()
    {
        QTest::addColumn<bool>("marker");
        QTest::addColumn<bool>("failedCache");
        QTest::newRow("outgoing-text") << false << false;
        QTest::newRow("outgoing-displayed") << true << false;
        QTest::newRow("repair-text") << false << true;
        QTest::newRow("repair-displayed") << true << true;
    }
    void outgoingPlaintextAndMarkersSurviveDatabaseAndClientRestart()
    {
        QFETCH(bool, marker);
        QFETCH(bool, failedCache);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath("history.db");
        {
            Fixture f(path);
            if (failedCache) {
                auto *cipher = new ArchiveCipher;
                cipher->fail = true;
                cipher->setParent(&f.client);
                QVERIFY(f.client.encryptionManager()->registerMethod(cipher));
                HistorySync sync(f.context(), f.key.peer, false, {});
                QSignalSpy  done(&sync, &HistorySync::finished);
                sync.go();
                QTRY_COMPARE(f.wire.sent.size(), 1);
                auto raw    = f.result("own-cipher", 1, "<encrypted xmlns='urn:psi:test:cipher'/>", "own-id");
                auto stanza = raw.firstChildElement("forwarded").firstChildElement("message");
                stanza.setAttribute("from", "alice@example.test/previous-resource");
                stanza.setAttribute("to", f.key.peer);
                QVERIFY(f.reply(f.wire.sent.last(), { raw }));
                QTRY_COMPARE(done.size(), 1);
                QVERIFY(sync.success());
            }
            // Reproduce a separately logged successful outgoing delivery,
            // alongside the existing failed archive projection when present.
            QVERIFY(f.logOwnMessage(marker));
        }
        {
            Fixture f(path);
            if (failedCache) {
                // Local preload runs before HistorySync. It must also find
                // the saved plaintext, rather than showing an error row for
                // a protocol event that the MAM replay will later recover.
                const auto records = HistoryArchive::localRecords(f.db, f.key.account, f.key.peer, 0, 40);
                QCOMPARE(records.size(), 2);
                for (const auto &record : records) {
                    const auto extra = QJsonDocument::fromJson(record.value("extra_data").toString().toUtf8()).object();
                    QVERIFY(!extra.value("psi:decryption-error").toBool());
                    if (marker)
                        QCOMPARE(extra.value("psi:events").toObject().value("displayed").toString(),
                                 QString("previous-message"));
                    else
                        QCOMPARE(record.value("m_text").toString(), QString("sent before restart"));
                }
            }
            auto *cipher = new ArchiveCipher;
            cipher->fail = true; // The sending device cannot decrypt its own ciphertext.
            cipher->setParent(&f.client);
            QVERIFY(f.client.encryptionManager()->registerMethod(cipher));
            f.online = !failedCache;
            HistorySync sync(f.context(), f.key.peer, false, {});
            QSignalSpy  done(&sync, &HistorySync::finished);
            sync.go();
            if (!failedCache) {
                QTRY_COMPARE(f.wire.sent.size(), 1);
                auto raw    = f.result("own-cipher", 1, "<encrypted xmlns='urn:psi:test:cipher'/>", "own-id");
                auto stanza = raw.firstChildElement("forwarded").firstChildElement("message");
                stanza.setAttribute("from", f.client.jid().full());
                stanza.setAttribute("to", f.key.peer);
                QVERIFY(f.reply(f.wire.sent.last(), { raw }));
            }
            QTRY_COMPARE(done.size(), 1);
            QVERIFY(sync.success());
            QCOMPARE(cipher->decryptions, 0);
            QCOMPARE(sync.protocolOnly("own-cipher"), marker);
            if (marker)
                QCOMPARE(sync.message("own-cipher").displayedMarkerId(), QString("previous-message"));
            else
                QCOMPARE(sync.message("own-cipher").body(), QString("sent before restart"));
            if (failedCache)
                QVERIFY(f.wire.sent.isEmpty());
            QSqlQuery q(f.db);
            QVERIFY(q.exec("SELECT e.extra_data FROM archive_items i JOIN events e ON e.id=i.event_id"));
            QVERIFY(q.next());
            const auto extra = QJsonDocument::fromJson(q.value(0).toString().toUtf8()).object();
            QVERIFY(extra.value("psi:decoded").toBool());
            QVERIFY(!extra.value("psi:decryption-error").toBool());
        }
    }
};
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QCA::Initializer qca;
    HistorySyncTest  tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "HistorySyncTest.moc"
