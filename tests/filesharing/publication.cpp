/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "filesharingpublication.h"
#include "aesgcmurl.h"
#include "forwardselection.h"
#include <QFile>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QtCrypto>
#include <iris/jingle-pub.h>
#include <iris/xmpp.h>
#include <iris/xmpp_client.h>
#include <iris/xmpp_clientstream.h>
#include <iris/xmpp_message.h>
#include <iris/xmpp_task.h>

Q_DECLARE_METATYPE(XMPP::Message::Type)

using namespace XMPP;
class NoNetworkConnector final : public Connector {
public:
    void        setOptHostPort(const QString &, quint16) override { }
    void        connectToServer(const QString &) override { }
    ByteStream *stream() const override { return nullptr; }
    void        done() override { }
};
class RecordingStream final : public ClientStream {
public:
    explicit RecordingStream(Connector *connector) : ClientStream(connector) { }
    void write(const Stanza &stanza) override { written.append(stanza.element().cloneNode(true).toElement()); }
    QList<QDomElement> written;
};

class ControlledReply final : public QNetworkReply {
public:
    ControlledReply(QNetworkAccessManager::Operation op, const QNetworkRequest &request, QObject *parent) :
        QNetworkReply(parent)
    {
        setOperation(op);
        setRequest(request);
        setUrl(request.url());
        open(QIODevice::ReadOnly);
    }
    void complete(int status, NetworkError error = NoError, const QVariant &length = {})
    {
        if (isFinished())
            return;
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, status);
        if (length.isValid())
            setHeader(QNetworkRequest::ContentLengthHeader, length);
        if (error != NoError)
            setError(error, QStringLiteral("Controlled HTTP failure"));
        if (operation() == QNetworkAccessManager::PutOperation)
            emit uploadProgress(7, 7);
        setFinished(true);
        emit finished();
    }
    void   abort() override { complete(0, OperationCanceledError); }
    qint64 readData(char *, qint64) override { return -1; }
};

class ControlledNAM final : public QNetworkAccessManager {
public:
    QList<QPointer<ControlledReply>> requests;
    QByteArray                       uploaded;

protected:
    QNetworkReply *createRequest(Operation op, const QNetworkRequest &request, QIODevice *body) override
    {
        auto *reply = new ControlledReply(op, request, this);
        requests.append(reply);
        if (body)
            uploaded = body->readAll();
        return reply;
    }
};

struct PublicationFixture {
    NoNetworkConnector         connector;
    RecordingStream            stream { &connector };
    ControlledNAM              nam;
    Client                     client;
    const Jid                  jid { "alice@example.test/device" };
    QTemporaryDir              dir;
    Jingle::FileTransfer::File file;

    bool init()
    {
        client.start("example.test", "alice", {}, "device");
        client.connectToServer(&stream, jid);
        client.setNetworkAccessManager(&nam);
        QFile source(path());
        if (!source.open(QIODevice::WriteOnly) || source.write("payload") != 7)
            return false;
        file.setName("file.txt");
        file.setMediaType("text/plain");
        file.setSize(7);
        file.addHash(Hash::from(Hash::Sha256, QByteArray("payload")));
        return true;
    }
    QString     path() const { return dir.filePath("file.txt"); }
    FileSharingResponder::Lookup lookup() const
    {
        return [path = path(), hashes = file.computedHashes()](const Jid &, const QList<Hash> &requested)
                   -> std::optional<FileSharingResponder::ServedFile> {
            if (hashes != requested)
                return {};
            return FileSharingResponder::ServedFile { path, hashes };
        };
    }
    QDomElement request(const QString &child, const QString &ns = {}) const
    {
        for (const auto &iq : stream.written) {
            const auto element = iq.firstChildElement(child);
            if (!element.isNull() && (ns.isEmpty() || element.namespaceURI() == ns))
                return iq;
        }
        return {};
    }
    bool answer(const QDomElement &request, const QString &payload = {}, bool error = false)
    {
        if (request.isNull())
            return false;
        QDomDocument doc;
        auto         iq = doc.createElement("iq");
        iq.setAttribute("id", request.attribute("id"));
        iq.setAttribute("from", request.attribute("to", jid.bare()));
        iq.setAttribute("to", jid.full());
        iq.setAttribute("type", error ? "error" : "result");
        if (error) {
            auto e = doc.createElement("error");
            e.setAttribute("type", "cancel");
            e.appendChild(doc.createElementNS("urn:ietf:params:xml:ns:xmpp-stanzas", "service-unavailable"));
            iq.appendChild(e);
        } else if (!payload.isEmpty()) {
            QDomDocument data;
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
            if (!data.setContent(payload, QDomDocument::ParseOption::UseNamespaceProcessing))
#else
            if (!data.setContent(payload, true))
#endif
                return false;
            iq.appendChild(doc.importNode(data.documentElement(), true));
        }
        for (int i = 0; i < stream.written.size(); ++i) {
            if (stream.written[i].attribute("id") == request.attribute("id")) {
                stream.written.removeAt(i);
                break;
            }
        }
        return client.rootTask()->take(iq);
    }
};

class PublicationTest : public QObject {
    Q_OBJECT

    void announce(PublicationFixture &f, bool denied = false)
    {
        QTRY_VERIFY(!f.request("pubsub").isNull());
        QVERIFY(f.answer(f.request("pubsub"), {}, denied));
        if (denied)
            return;
        QTRY_VERIFY(!f.request("pubsub").isNull());
        QVERIFY(f.answer(f.request("pubsub")));
    }
    void uploadSlot(PublicationFixture &f, bool available = true, bool encrypted = false,
                    bool legacyExtension = false)
    {
        const QString discoItems = "http://jabber.org/protocol/disco#items";
        QTRY_VERIFY(!f.request("query", discoItems).isNull());
        QVERIFY(f.answer(f.request("query", discoItems),
                         available ? "<query xmlns='http://jabber.org/protocol/disco#items'>"
                                     "<item jid='upload.example.test'/></query>"
                                   : "<query xmlns='http://jabber.org/protocol/disco#items'/>"));
        if (!available)
            return;
        const QString discoInfo = "http://jabber.org/protocol/disco#info";
        QTRY_VERIFY(!f.request("query", discoInfo).isNull());
        QVERIFY(f.answer(f.request("query", discoInfo),
                         "<query xmlns='http://jabber.org/protocol/disco#info'>"
                         "<identity category='store' type='file'/>"
                         "<feature var='urn:xmpp:http:upload:0'/></query>"));
        QTRY_VERIFY(!f.request("request").isNull());
        if (encrypted) {
            const auto request = f.request("request").firstChildElement("request");
            QVERIFY(request.attribute("filename") != f.file.name());
            QVERIFY(request.attribute("filename").endsWith(legacyExtension ? ".txt" : ".bin"));
            QCOMPARE(request.attribute("content-type"), QString("application/octet-stream"));
            QCOMPARE(request.attribute("size"), QString("23"));
        }
        QVERIFY(f.answer(f.request("request"),
                         "<slot xmlns='urn:xmpp:http:upload:0'>"
                         "<put url='https://upload.example.test/new/file.txt'/>"
                         "<get url='https://download.example.test/new/file.txt'/></slot>"));
        QTRY_VERIFY(!f.nam.requests.isEmpty() && f.nam.requests.last()
                    && f.nam.requests.last()->operation() == QNetworkAccessManager::PutOperation);
        if (encrypted) {
            QCOMPARE(f.nam.uploaded.size(), qsizetype(23));
            QVERIFY(f.nam.uploaded != QByteArray("payload"));
        } else {
            QCOMPARE(f.nam.uploaded, QByteArray("payload"));
        }
    }

private slots:
    void onlyWarnForKnownIncompatibleFullJidWithJingleOnly()
    {
        using namespace XMPP::Jingle;
        const QStringList jingle { QStringLiteral("xmpp:alice@example.test/pc?jingle-ft") };
        const auto ft = TransportFeature::Reliable | TransportFeature::Ordered | TransportFeature::DataOriented;
        const QString ice = QStringLiteral("urn:xmpp:jingle:transports:ice-udp:1");
        const QString data = QStringLiteral("urn:xmpp:jingle:transports:dtls-sctp:1");
        const QString dtls = QStringLiteral("urn:xmpp:jingle:apps:dtls:0");
        const QString ibb = QStringLiteral("urn:xmpp:jingle:transports:ibb:1");
        const QList<TransportProfile> profiles { { ice, ft, { dtls, data } }, { ibb, ft, {} } };
        const QStringList base { XMPP::Jingle::NS, XMPP::Jingle::FileTransfer::NS };
        const Features iceOnly(base + QStringList { ice, dtls });
        const Jid full(QStringLiteral("bob@example.test/phone"));
        const Jid bare(QStringLiteral("bob@example.test"));
        QVERIFY(!fileShareNeedsConfirmation({}, jingle, iceOnly, profiles)); // room
        QVERIFY(!fileShareNeedsConfirmation(bare, jingle, iceOnly, profiles));
        QVERIFY(!fileShareNeedsConfirmation(full, jingle, Features(), profiles));
        QVERIFY(fileShareNeedsConfirmation(full, jingle, iceOnly, profiles));
        const Features dataChannel(base + QStringList { ice, dtls, data });
        QVERIFY(!fileShareNeedsConfirmation(full, jingle, dataChannel, profiles));
        QVERIFY(!fileShareNeedsConfirmation(full, jingle, Features(base + QStringList { ibb }), profiles));
        const Features noFileTransfer(QStringList { XMPP::Jingle::NS, ibb });
        QVERIFY(fileShareNeedsConfirmation(full, jingle, noFileTransfer, profiles));
        const auto mixed = jingle + QStringList { QStringLiteral("https://example.test/file") };
        QVERIFY(!fileShareNeedsConfirmation(full, mixed, noFileTransfer, profiles));
    }

    void allMethods_data()
    {
        QTest::addColumn<bool>("httpFirst");
        QTest::addColumn<bool>("httpFails");
        QTest::addColumn<bool>("catalogFails");
        QTest::newRow("jingle-first") << false << false << false;
        QTest::newRow("http-first") << true << false << false;
        QTest::newRow("jingle-first-http-fails") << false << true << false;
        QTest::newRow("http-fails-first") << true << true << false;
        QTest::newRow("catalog-fails-first") << false << false << true;
        QTest::newRow("http-first-catalog-fails") << true << false << true;
    }
    void allMethods()
    {
        QFETCH(bool, httpFirst);
        QFETCH(bool, httpFails);
        QFETCH(bool, catalogFails);
        PublicationFixture f;
        QVERIFY(f.init());
        FileSharingPublication publication(&f.client, f.file, f.path(), f.jid);
        QSignalSpy             finished(&publication, &FileSharingPublication::finished);
        QSignalSpy             progress(&publication, &FileSharingPublication::progress);
        publication.start({}, f.lookup());
        // Starting twice while publishing must not duplicate HTTP requests or completion.
        publication.start({}, f.lookup());
        QCOMPARE(finished.count(), 0);
        uploadSlot(f);
        QCOMPARE(finished.count(), 0);
        auto completeHttp = [&] {
            f.nam.requests.last()->complete(
                httpFails ? 503 : 201, httpFails ? QNetworkReply::ServiceUnavailableError : QNetworkReply::NoError);
        };
        if (httpFirst)
            completeHttp();
        else
            announce(f, catalogFails);
        QCOMPARE(finished.count(), 0);
        if (httpFirst)
            announce(f, catalogFails);
        else
            completeHttp();
        QTRY_COMPARE(finished.count(), 1);
        QCOMPARE(progress.count(), 1);
        QVERIFY(publication.sources().contains("xmpp:alice@example.test/device?jingle-ft"));
        QCOMPARE(publication.sources().contains("https://download.example.test/new/file.txt"), !httpFails);
        QCOMPARE(publication.sources().size(), httpFails ? 1 : 2);
        QCoreApplication::processEvents();
        QCOMPARE(finished.count(), 1);
    }
    void waitsForHttpResponse_data()
    {
        QTest::addColumn<bool>("httpFails");
        QTest::newRow("delayed-success") << false;
        QTest::newRow("delayed-failure") << true;
    }
    void waitsForHttpResponse()
    {
        QFETCH(bool, httpFails);
        PublicationFixture f;
        QVERIFY(f.init());
        FileSharingPublication publication(&f.client, f.file, f.path(), f.jid);
        QSignalSpy             finished(&publication, &FileSharingPublication::finished);
        publication.start({}, f.lookup());
        announce(f);
        uploadSlot(f);
        const auto reply = f.nam.requests.last();

        // Sending all bytes is not confirmation that the GET URL is ready.
        // Keep the HTTP response pending past the initial-progress watchdog.
        emit reply->uploadProgress(7, 7);
        // Exercise a late readiness callback independently of DNS timing.
        emit reply->encrypted();
        QTest::qWait(5500);
        QCOMPARE(finished.count(), 0);
        QVERIFY(reply && !reply->isFinished());

        reply->complete(httpFails ? 503 : 201,
                        httpFails ? QNetworkReply::ServiceUnavailableError : QNetworkReply::NoError);
        QTRY_COMPARE(finished.count(), 1);
        QCOMPARE(publication.sources().contains("https://download.example.test/new/file.txt"), !httpFails);
        QVERIFY(publication.sources().contains("xmpp:alice@example.test/device?jingle-ft"));
        QCOMPARE(publication.sources().size(), httpFails ? 1 : 2);
        QCoreApplication::processEvents();
        QCOMPARE(finished.count(), 1);
    }
    void cachedSources_data()
    {
        QTest::addColumn<int>("status");
        QTest::addColumn<QVariant>("length");
        QTest::addColumn<bool>("valid");
        QTest::newRow("exists") << 200 << QVariant(7) << true;
        QTest::newRow("no-content-length") << 200 << QVariant() << true;
        QTest::newRow("deleted") << 404 << QVariant() << false;
        QTest::newRow("expired") << 410 << QVariant() << false;
        QTest::newRow("head-unsupported") << 405 << QVariant() << false;
        QTest::newRow("server-error") << 503 << QVariant() << false;
        QTest::newRow("wrong-size") << 200 << QVariant(8) << false;
        QTest::newRow("cancelled") << 0 << QVariant() << false;
    }
    void cachedSources()
    {
        QFETCH(int, status);
        QFETCH(QVariant, length);
        QFETCH(bool, valid);
        PublicationFixture f;
        QVERIFY(f.init());
        FileSharingPublication publication(&f.client, f.file, f.path(), f.jid);
        QSignalSpy             finished(&publication, &FileSharingPublication::finished);
        const QString          old = "https://download.example.test/old/file.txt";
        publication.start({ old, old, "xmpp:alice@example.test/old-device?jingle-ft" }, f.lookup());
        QCOMPARE(f.nam.requests.size(), 1);
        auto reply = f.nam.requests.first();
        QCOMPARE(reply->operation(), QNetworkAccessManager::HeadOperation);
        QCOMPARE(reply->url(), QUrl(old));
        QCOMPARE(reply->request().attribute(QNetworkRequest::CacheLoadControlAttribute).toInt(),
                 int(QNetworkRequest::AlwaysNetwork));
        announce(f);
        QCOMPARE(finished.count(), 0);
        if (status)
            reply->complete(status, QNetworkReply::NoError, length);
        else
            reply->abort();
        if (!valid) {
            QCOMPARE(finished.count(), 0);
            uploadSlot(f);
            f.nam.requests.last()->complete(201);
        }
        QTRY_COMPARE(finished.count(), 1);
        QCOMPARE(publication.sources().contains(old), valid);
        QCOMPARE(publication.sources().contains("https://download.example.test/new/file.txt"), !valid);
        QVERIFY(!publication.sources().contains("xmpp:alice@example.test/old-device?jingle-ft"));
        QCOMPARE(publication.sources().size(), 2);
        QCOMPARE(f.nam.requests.size(), valid ? 1 : 2);
    }
    void mixedCachedSources()
    {
        PublicationFixture f;
        QVERIFY(f.init());
        FileSharingPublication publication(&f.client, f.file, f.path(), f.jid);
        QSignalSpy             finished(&publication, &FileSharingPublication::finished);
        const QString          good = "https://download.example.test/good";
        const QString          gone = "https://download.example.test/gone";
        publication.start({ good, gone }, f.lookup());
        QCOMPARE(f.nam.requests.size(), 2);
        announce(f);
        f.nam.requests[0]->complete(200);
        QCOMPARE(finished.count(), 0);
        f.nam.requests[1]->complete(404);
        QCOMPARE(finished.count(), 1);
        QVERIFY(publication.sources().contains(good));
        QVERIFY(!publication.sources().contains(gone));
        QCOMPARE(publication.sources().size(), 2);
        QCOMPARE(f.nam.requests.size(), 2); // No upload when a checked source remains available.
    }
    void httpOnly_data()
    {
        QTest::addColumn<bool>("httpFails");
        QTest::newRow("http-only") << false;
        QTest::newRow("all-failed") << true;
    }
    void httpOnly()
    {
        QFETCH(bool, httpFails);
        PublicationFixture f;
        QVERIFY(f.init());
        FileSharingPublication publication(&f.client, f.file, f.path(), f.jid);
        QSignalSpy             finished(&publication, &FileSharingPublication::finished);
        publication.start({ "xmpp:alice@example.test/stale?jingle-ft" });
        uploadSlot(f);
        QCOMPARE(finished.count(), 0);
        f.nam.requests.last()->complete(httpFails ? 500 : 201,
                                        httpFails ? QNetworkReply::InternalServerError : QNetworkReply::NoError);
        QCOMPARE(finished.count(), 1);
        QCOMPARE(publication.sources().size(), httpFails ? 0 : 1);
        for (const auto &source : publication.sources())
            QVERIFY(source.startsWith("https://"));
    }
    void cancellingCopyReleasesBudgetWithoutStartingUpload()
    {
        PublicationFixture f;
        QVERIFY(f.init());
        ForwardFile file;
        file.name = "approved.txt";
        file.size = 7;
        file.sha256 = f.file.hash(Hash::Sha256).data();
        auto dir = std::make_shared<QTemporaryDir>();
        const auto path = dir->path();
        MediaDownloadPolicy::DownloadBudget budget;
        {
            QObject owner;
            FileSharingPublication::publishCopy(&f.client, file, f.path(), dir, budget.reserve(&owner, 7, 0, path),
                &owner, [] { return true; }, [](const Reference &, const QString &) { QFAIL("Cancelled copy completed"); });
        }
        dir.reset();
        QTRY_VERIFY(!QFileInfo::exists(path));
        QVERIFY(budget.activeOutputs().isEmpty());
        QVERIFY(f.nam.requests.isEmpty());
        QVERIFY(f.request("request").isNull());
        QVERIFY(QFileInfo::exists(f.path()));
    }

    void forwardCopy_data()
    {
        QTest::addColumn<bool>("change");
        QTest::addColumn<bool>("external");
        QTest::addColumn<bool>("remote");
        QTest::addColumn<bool>("collision");
        QTest::newRow("fresh") << false << false << false << false;
        QTest::newRow("edited-during-upload") << true << false << false << false;
        QTest::newRow("save-local") << false << true << false << false;
        QTest::newRow("save-downloaded") << false << true << true << false;
        QTest::newRow("edited-before-save") << true << true << true << false;
        QTest::newRow("destination-created-during-upload") << false << true << true << true;
    }

    void forwardCopy()
    {
        QFETCH(bool, change);
        QFETCH(bool, external);
        QFETCH(bool, remote);
        QFETCH(bool, collision);
        PublicationFixture f;
        QVERIFY(f.init());
        ForwardFile file;
        file.name = "approved.txt";
        file.mime = "text/plain";
        file.size = 7;
        file.sha256 = f.file.hash(Hash::Sha256).data();
        auto dir = std::make_shared<QTemporaryDir>(f.dir.filePath("stage-XXXXXX"));
        const auto output = external ? f.dir.filePath("local-only-name.txt") : QString();
        const auto input = remote ? dir->filePath("payload") : f.path();
        if (remote)
            QVERIFY(QFile::copy(f.path(), input));
        const auto path = dir->path();
        MediaDownloadPolicy::DownloadBudget budget;
        QObject owner;
        bool current = true;
        bool done = false;
        Reference sent;
        FileSharingPublication::publishCopy(&f.client, file, input, dir, external ? nullptr : budget.reserve(&owner, 7, 0, path),
            &owner, [&] { return current; }, [&](const Reference &ref, const QString &) {
                sent = ref;
                done = true;
            }, output);
        dir.reset();
        uploadSlot(f);
        QVERIFY(f.request("pubsub").isNull());
        QCOMPARE(f.nam.requests.size(), 1);
        QVERIFY(!done);
        if (external)
            QVERIFY(!QFileInfo::exists(output));
        if (collision) {
            QFile other(output);
            QVERIFY(other.open(QIODevice::WriteOnly));
            QCOMPARE(other.write("other"), qint64(5));
        }
        current = !change;
        f.nam.requests.last()->complete(201);
        QTRY_VERIFY(done);
        QCOMPARE(sent.isValid(), !change && !collision);
        if (external) {
            QFile copy(output);
            QCOMPARE(copy.exists(), !change);
            if (!change) {
                QVERIFY(copy.open(QIODevice::ReadOnly));
                QCOMPARE(copy.readAll(), collision ? QByteArray("other") : QByteArray("payload"));
            }
        }
        if (sent.isValid()) {
            QCOMPARE(sent.mediaSharing().file.name(), file.name);
            QCOMPARE(sent.mediaSharing().sources, QStringList { "https://download.example.test/new/file.txt" });
            QCOMPARE(sent.mediaSharing().file.hash(Hash::Sha256).data(), file.sha256);
        }
        QTRY_VERIFY(!QFileInfo::exists(path));
        QVERIFY(budget.activeOutputs().isEmpty());
        QVERIFY(QFileInfo::exists(f.path()));
    }

    void noUploadService()
    {
        PublicationFixture f;
        QVERIFY(f.init());
        FileSharingPublication publication(&f.client, f.file, f.path(), f.jid);
        QSignalSpy             finished(&publication, &FileSharingPublication::finished);
        publication.start({}, f.lookup());
        uploadSlot(f, false);
        QCOMPARE(finished.count(), 0);
        announce(f);
        QTRY_COMPARE(finished.count(), 1);
        QCOMPARE(publication.sources(), QStringList { "xmpp:alice@example.test/device?jingle-ft" });
    }
    void omemoPublicationWithoutUpload()
    {
        PublicationFixture f;
        QVERIFY(f.init());
        if (!StatelessFileSharing::cipherSupported(StatelessFileSharing::Cipher::Aes256Gcm))
            QSKIP("AES-GCM unavailable");
        FileSharingPublication publication(&f.client, f.file, f.path(), f.jid, nullptr,
                                           FileSharingPublication::Mode::Aes256Gcm);
        QSignalSpy finished(&publication, &FileSharingPublication::finished);
        const QByteArray id(16, 'a');
        publication.start({ "https://example.test/old" }, f.lookup(), id);
        uploadSlot(f, false);
        QTRY_COMPARE(finished.count(), 1);
        QCOMPARE(publication.sources().size(), 1);
        Jid publisher;
        QString publicationId;
        QVERIFY(Jingle::JinglePub::parseStartUri(publication.sources().first(), &publisher, &publicationId));
        QCOMPARE(publisher.full(), f.jid.full());
        QCOMPARE(publicationId, QStringLiteral("psi-omemo-") + QString::fromLatin1(id.toHex()));
        QVERIFY(f.client.jingleManager()->publishedSession(publicationId).isValid());
        QVERIFY(f.request("pubsub").isNull());
        QVERIFY(f.nam.requests.isEmpty());
    }
    void encryptedHttp_data()
    {
        QTest::addColumn<bool>("httpAvailable");
        QTest::addColumn<bool>("httpFails");
        QTest::addColumn<bool>("legacyExtension");
        QTest::newRow("success") << true << false << false;
        QTest::newRow("legacy-extension") << true << false << true;
        QTest::newRow("upload-fails") << true << true << false;
        QTest::newRow("no-service") << false << false << false;
    }
    void encryptedHttp()
    {
        namespace S = XMPP::StatelessFileSharing;
        if (!S::cipherSupported(S::Cipher::Aes256Gcm))
            QSKIP("AES-256-GCM provider unavailable");
        QFETCH(bool, httpAvailable);
        QFETCH(bool, httpFails);
        QFETCH(bool, legacyExtension);
        PublicationFixture f;
        QVERIFY(f.init());
        FileSharingPublication publication(&f.client, f.file, f.path(), f.jid, nullptr,
                                           legacyExtension ? FileSharingPublication::Mode::Aes256GcmWithExtension
                                                           : FileSharingPublication::Mode::Aes256Gcm);
        QSignalSpy finished(&publication, &FileSharingPublication::finished);
        bool released = false;
        connect(&publication, &FileSharingPublication::finished, this, [&] {
            for (auto *file : publication.findChildren<QFile *>())
                if (file->isOpen())
                    return;
            released = QFile::rename(f.path(), f.path() + QStringLiteral(".cached"));
        });
        // Even if stale plaintext sources and a serving lookup are supplied,
        // an encrypted attempt must not announce or probe them.
        publication.start({ "https://download.example.test/old/file.txt" }, f.lookup());
        QVERIFY(f.nam.requests.isEmpty());
        QVERIFY(f.request("pubsub").isNull());
        uploadSlot(f, httpAvailable, true, legacyExtension);
        if (httpAvailable) {
            QCOMPARE(finished.count(), 0);
            f.nam.requests.last()->complete(httpFails ? 500 : 201,
                httpFails ? QNetworkReply::InternalServerError : QNetworkReply::NoError);
        }
        QTRY_COMPARE(finished.count(), 1);
        QVERIFY(released);
        QVERIFY(f.request("pubsub").isNull());
        if (!httpAvailable || httpFails) {
            QVERIFY(publication.sources().isEmpty());
            QVERIFY(!publication.reference().isValid());
            QVERIFY(!publication.errorString().isEmpty());
            return;
        }
        QCOMPARE(publication.sources().size(), 1);
        const auto reference = publication.reference();
        QVERIFY(reference.isValid());
        QCOMPARE(reference.mediaSharing().sources, publication.sources());
        QCOMPARE(reference.mediaSharing().file.computedHashes(), f.file.computedHashes());
        QCOMPARE(reference.mediaSharing().file.mediaType(), f.file.mediaType());
        QCOMPARE(reference.mediaSharing().file.name(), f.file.name());
        const auto encrypted = AesGcmUrl::parse(QUrl(reference.uri()));
        QVERIFY(encrypted);
        const auto plaintext = S::decrypt(S::Cipher::Aes256Gcm, f.nam.uploaded, encrypted->key, encrypted->iv);
        QVERIFY(plaintext);
        QCOMPARE(*plaintext, QByteArray("payload"));
        QVERIFY(fileSharingHttpUrls({ reference }).isEmpty());
    }
    void oob_data()
    {
        QTest::addColumn<Message::Type>("type");
        QTest::newRow("chat") << Message::Type::Chat;
        QTest::newRow("muc") << Message::Type::Groupchat;
    }
    void oob()
    {
        QFETCH(Message::Type, type);
        PublicationFixture f;
        QVERIFY(f.init());
        MediaSharing media;
        media.file    = f.file;
        media.sources = QStringList { "https://download.example.test/a?x=1&y=2", "http://download.example.test/b",
                                      "xmpp:alice@example.test/device?jingle-ft" };
        Reference reference(Reference::Data, media.sources.first());
        reference.setMediaSharing(media);
        Message message(Jid("bob@example.test"));
        message.setType(type);
        message.setReferences({ reference, reference });
        message.setBody(media.sources.first());
        message.setUrlList(fileSharingHttpUrls(message.references()));
        const auto  xml = message.toStanza(&f.stream).element();
        QStringList urls;
        for (auto x = xml.firstChildElement("x"); !x.isNull(); x = x.nextSiblingElement("x")) {
            if (x.namespaceURI() == "jabber:x:oob")
                urls.append(x.firstChildElement("url").text());
        }
        QCOMPARE(urls, media.sources.mid(0, 2));
        QCOMPARE(xml.firstChildElement("body").text(), media.sources.first());
        QCOMPARE(xml.elementsByTagName("media-sharing").size(), 2);
        media.sources = QStringList { "xmpp:alice@example.test/device?jingle-ft" };
        reference.setMediaSharing(media);
        QVERIFY(fileSharingHttpUrls({ reference }).isEmpty());
    }
    void publication_data()
    {
        QTest::addColumn<bool>("existing");
        QTest::addColumn<bool>("denied");
        QTest::newRow("new-private-node") << false << false;
        QTest::newRow("existing-private-node") << true << false;
        QTest::newRow("pubsub-unavailable") << false << true;
    }
    void publication()
    {
        QFETCH(bool, existing);
        QFETCH(bool, denied);
        NoNetworkConnector connector;
        RecordingStream    stream(&connector);
        Client             client;
        const Jid          jid("alice@example.test/device");
        client.start("example.test", "alice", {}, "device");
        client.connectToServer(&stream, jid);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QFile source(dir.filePath("file.txt"));
        QVERIFY(source.open(QIODevice::WriteOnly));
        QCOMPARE(source.write("payload"), qint64(7));
        source.close();
        Jingle::FileTransfer::File file;
        file.setName("file.txt");
        file.setSize(7);
        file.addHash(Hash::from(Hash::Sha256, QByteArray("payload")));
        bool completed = false, succeeded = false;
        bool allowed = true;
        const FileSharingResponder::Lookup lookup =
            [path = source.fileName(), hashes = file.computedHashes(), &allowed](const Jid &, const QList<Hash> &requested)
                -> std::optional<FileSharingResponder::ServedFile> {
                if (!allowed || hashes != requested)
                    return {};
                return FileSharingResponder::ServedFile { path, hashes };
            };
        QVERIFY(publishSharedFile(&client, file, lookup, this, [&](bool success, const QString &) {
            completed = true;
            succeeded = success;
        }));
        QCoreApplication::processEvents();
        QVERIFY(!stream.written.isEmpty());
        const auto create = stream.written.takeLast();
        const auto pubsub = create.firstChildElement("pubsub");
        QCOMPARE(pubsub.firstChildElement("create").attribute("node"), QString("urn:psi:shared-files:1"));
        const auto             form = pubsub.firstChildElement("configure").firstChildElement("x");
        QMap<QString, QString> fields;
        for (auto field = form.firstChildElement("field"); !field.isNull(); field = field.nextSiblingElement("field"))
            fields.insert(field.attribute("var"), field.firstChildElement("value").text());
        QCOMPARE(fields.value("pubsub#access_model"), QString("whitelist"));
        QCOMPARE(fields.value("pubsub#deliver_notifications"), QString("0"));
        QVERIFY(!fields.contains("pubsub#max_items"));
        QVERIFY(!completed);
        auto reply = [&](const QDomElement &request, const QString &condition) {
            QDomDocument doc;
            auto         iq = doc.createElement("iq");
            iq.setAttribute("id", request.attribute("id"));
            iq.setAttribute("from", jid.bare());
            iq.setAttribute("to", jid.full());
            iq.setAttribute("type", condition.isEmpty() ? "result" : "error");
            if (!condition.isEmpty()) {
                auto error = doc.createElement("error");
                error.setAttribute("type", "cancel");
                error.appendChild(doc.createElementNS("urn:ietf:params:xml:ns:xmpp-stanzas", condition));
                iq.appendChild(error);
            }
            QVERIFY(client.rootTask()->take(iq));
            QCoreApplication::processEvents();
        };
        reply(create, denied ? "service-unavailable" : existing ? "conflict" : "");
        if (denied) {
            QVERIFY(completed);
            QVERIFY(!succeeded);
            return;
        }
        QVERIFY(!completed);
        QVERIFY(!stream.written.isEmpty());
        const auto publish = stream.written.takeLast();
        const auto item    = publish.firstChildElement("pubsub").firstChildElement("publish").firstChildElement("item");
        Jingle::JinglePub publication(item.firstChildElement("jinglepub"));
        QVERIFY(publication.isValid());
        QVERIFY(publication.from().compare(jid));
        QCOMPARE(publication.descriptions().first().firstChildElement("file").firstChildElement("name").text(),
                 QString("file.txt"));
        reply(publish, {});
        QVERIFY(completed);
        QVERIFY(succeeded);
        // The factory belongs to the Jingle manager, not to the transient IQ task.
        QVERIFY(client.jingleManager()->publishedSession(publication.id()).isValid());

        // Exercise the registered production factory, not just the announcement XML.
        QDomDocument startDoc;
        auto         request = startDoc.createElement("iq");
        request.setAttribute("type", "get");
        request.setAttribute("id", "request-shared-file");
        request.setAttribute("from", "bob@example.test/device");
        request.setAttribute("to", jid.full());
        auto start = startDoc.createElementNS(Jingle::JINGLEPUB_NS, "start");
        start.setAttribute("id", publication.id());
        request.appendChild(start);
        QVERIFY(client.rootTask()->take(request));
        bool starting = false;
        for (const auto &stanza : std::as_const(stream.written)) {
            if (stanza.attribute("id") == QString("request-shared-file"))
                starting = !stanza.firstChildElement("starting").attribute("sid").isEmpty();
        }
        QVERIFY(starting);

        // Revoking the same catalog grant invalidates the existing factory.
        // No cached path or stale PubSub announcement can authorize another start.
        allowed = false;
        request.setAttribute("id", "revoked-shared-file");
        QVERIFY(client.rootTask()->take(request));
        bool refused = false;
        for (const auto &stanza : std::as_const(stream.written)) {
            if (stanza.attribute("id") == QString("revoked-shared-file"))
                refused = stanza.attribute("type") == QString("error");
        }
        QVERIFY(refused);
    }
};
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QCA::Initializer qca;
    PublicationTest  test;
    return QTest::qExec(&test, argc, argv);
}
#include "publication.moc"
