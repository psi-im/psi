/* SPDX-License-Identifier: GPL-2.0-or-later */
// Remote file requests over real Jingle sessions, against two accounts of one
// profile that hold the same bytes on disk.
#include "applicationinfo.h"
#include "filesharingcatalog.h"
#include "filesharingjinglesession.h"
#include "filesharingresponder.h"
#include "incomingfileoffer.h"
#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QHostAddress>
#include <QPointer>
#include <QTemporaryDir>
#include <QTextStream>
#include <QThread>
#include <QtCrypto>
#include <functional>
#include <iris/jingle-ft.h>
#include <iris/jingle-ice.h>
#include <iris/jingle-session.h>
#include <iris/tcpportreserver.h>
#include <iris/xmpp.h>
#include <iris/xmpp_caps.h>
#include <iris/xmpp_client.h>
#include <iris/xmpp_clientstream.h>
#include <iris/xmpp_hash.h>
#include <iris/xmpp_task.h>
#include <optional>

using namespace XMPP;
namespace J  = XMPP::Jingle;
namespace FT = J::FileTransfer;

// The file database needs only this much of a class that brings in the whole application.
static QString profileDirectory;
QString        ApplicationInfo::currentProfileDir(HomedirType) { return profileDirectory; }

namespace {
void check(bool ok, const char *message)
{
    if (!ok)
        qFatal("%s", message);
}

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

// A client whose stanzas are carried by pump(). ICE still runs on localhost.
struct Endpoint {
    NoNetworkConnector connector;
    RecordingStream    stream { &connector };
    Client             client;
    Jid                jid;

    explicit Endpoint(const QString &user)
    {
        jid = Jid(user + QStringLiteral("@example.test/device"));
        client.start(QStringLiteral("example.test"), user, QString(), QStringLiteral("device"));
        client.connectToServer(&stream, jid);
    }
};

std::function<void(const Endpoint &, QDomElement &)> onStanza;

void pump(Endpoint &a, Endpoint &b)
{
    for (int round = 0; round < 200; ++round) {
        bool moved = false;
        for (auto [from, to] : { std::pair<Endpoint *, Endpoint *> { &a, &b }, { &b, &a } }) {
            auto out = std::move(from->stream.written);
            from->stream.written.clear();
            for (auto stanza : out) {
                moved = true;
                stanza.setAttribute(QStringLiteral("from"), from->jid.full());
                stanza.setAttribute(QStringLiteral("to"), to->jid.full());
                if (onStanza)
                    onStanza(*from, stanza);
                to->client.rootTask()->take(stanza);
            }
        }
        for (int i = 0; i < 4; ++i)
            QCoreApplication::processEvents();
        if (!moved && a.stream.written.isEmpty() && b.stream.written.isEmpty())
            return;
    }
    qFatal("stanza exchange did not settle");
}

bool pumpUntil(Endpoint &a, Endpoint &b, const std::function<bool()> &done, int timeoutMs = 15000)
{
    QElapsedTimer timer;
    timer.start();
    while (!done() && timer.elapsed() < timeoutMs) {
        pump(a, b);
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        QThread::msleep(2);
    }
    pump(a, b);
    return done();
}

void setPeerFeatures(Client &client, const Jid &peer, QStringList features)
{
    features.removeDuplicates();
    DiscoItem disco;
    disco.setJid(peer);
    disco.setNode(QStringLiteral("urn:psi:test:file-request"));
    disco.setFeatures(Features(features));
    const CapsSpec caps(disco);
    CapsRegistry::instance()->registerCaps(caps, disco);
    client.capsManager()->updateCaps(peer, caps);
}

struct Answer {
    QByteArray received;
    QString    refusal;
};

// As in FileSharingManager: one copy for every account, and only the decision differs.
FileSharingResponder::Lookup lookupFor(const FileSharingCatalog &catalog, const QString &account, const QString &path,
                                       const Hash &hash)
{
    return [&catalog, account, path, hash](const Jid &, const QList<Hash> &hashes)
               -> std::optional<FileSharingResponder::ServedFile> {
        const auto grant = catalog.servedRecord(account, hashes);
        if (!grant)
            return {};
        return FileSharingResponder::ServedFile { path, { hash }, grant->policy.encryption };
    };
}

Answer request(Endpoint &peer, Endpoint &account, const FileSharingResponder::Lookup &lookup, const FT::File &file,
               qsizetype expected)
{
    Answer answer;
    onStanza = [&](const Endpoint &from, QDomElement &stanza) {
        const auto jingle = stanza.firstChildElement(QStringLiteral("jingle"));
        if (from.jid == account.jid
            && jingle.attribute(QStringLiteral("action")) == QLatin1String("session-terminate")) {
            const auto reason = jingle.firstChildElement(QStringLiteral("reason"));
            if (!reason.firstChildElement(QStringLiteral("success")).isNull())
                return; // A finished transfer also ends this way.
            QString     text;
            QTextStream out(&text);
            reason.save(out, 0);
            answer.refusal = text;
        }
    };
    const auto incoming = QObject::connect(
        account.client.jingleManager(), &J::Manager::incomingSession, &account.client, [&lookup](J::Session *session) {
            check(FileSharingResponder::answer(session, lookup), "a file request was not answered");
        });
    FileSharingJingleSession pool(peer.client.jingleManager());
    QObject                  consumer;
    auto                     release = pool.request(account.jid, file, &consumer, [&](FT::Application *app) {
        check(app, "request setup failed");
        QObject::connect(app, &FT::Application::connectionReady, &consumer, [&, app] {
            auto connection = app->connection();
            auto read       = [&answer, connection] { answer.received += connection->readAll(); };
            QObject::connect(connection.data(), &QIODevice::readyRead, &consumer, read);
            read();
        });
    });
    check(pumpUntil(peer, account, [&] { return answer.received.size() >= expected || !answer.refusal.isEmpty(); }),
          "the request got neither the file nor a refusal");
    release();
    pumpUntil(peer, account, [] { return false; }, 100);
    QObject::disconnect(incoming);
    onStanza = {};
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    return answer;
}

// A plain file offer stays for the user to decide on: it is not a request.
void offerIsLeftToTheUser(Endpoint &peer, Endpoint &account, const FileSharingResponder::Lookup &lookup,
                          const FT::File &file)
{
    QPointer<J::Session> received;
    const auto incoming = QObject::connect(account.client.jingleManager(), &J::Manager::incomingSession,
                                           &account.client, [&](J::Session *session) {
        check(!FileSharingResponder::answer(session, lookup), "a file offer was taken for a request");
        received = session;
    });
    QTemporaryDir dir;
    check(dir.isValid(), "no directory for the save picker");
    using Result = IncomingFileOffer::Result;
    for (int count : { 1, 2 }) {
        auto *session = peer.client.jingleManager()->newSession(account.jid);
        for (int i = 0; i < count; ++i) {
            auto *transfer = static_cast<FT::Application *>(session->newContent(FT::NS, session->role()));
            check(transfer, "offer setup failed");
            transfer->setFile(file);
            session->addContent(transfer);
        }
        session->initiate();
        check(pumpUntil(peer, account, [&] { return !received.isNull(); }), "the offer did not arrive");
        const IncomingFileOffer offer(received);
        check(offer.pending() && offer.files().size() == count, "incorrect pending offer");

        QWidget owner;
        QList<Result> results;
        auto choose = [&] {
            auto *picker = new QFileDialog(&owner);
            picker->setOption(QFileDialog::DontUseNativeDialog);
            picker->setDirectory(dir.path());
            if (count > 1) {
                picker->setFileMode(QFileDialog::Directory);
            } else {
                picker->setAcceptMode(QFileDialog::AcceptSave);
                picker->selectFile(file.name());
            }
            offer.open(picker, &owner, [&](Result result, const QString &path) {
                check((result == Result::Selected) == !path.isEmpty(), "unexpected destination");
                results.append(result);
            });
            check(picker->isVisible(), "save picker did not open");
            return picker;
        };
        choose()->reject();
        check(results == QList<Result>{ Result::Cancelled } && offer.pending(), "cancel consumed the offer");
        // Verify a real destination can be selected without writing to disk.
        static_cast<QDialog *>(choose())->accept();
        check(results.size() == 2 && results.last() == Result::Selected, "destination selection failed");

        QPointer<QFileDialog> openPicker = choose();
        session->terminate(J::Reason::Cancel);
        check(pumpUntil(peer, account, [&] { return results.size() == 3; }), "withdrawal left the picker open");
        check(results.last() == Result::Withdrawn && !offer.pending(), "withdrawn offer still available");
        check(!openPicker || !openPicker->isVisible(), "picker visible after withdrawal");
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        check(!received && !offer.pending() && results.size() == 3, "stale or duplicate completion");
    }
    QObject::disconnect(incoming);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}
}

int main(int argc, char **argv)
{
    QApplication     app(argc, argv);
    QCA::Initializer qca;
    Client           probe;
    // Advertised only when the DTLS and SCTP stack is available.
    if (!probe.jingleManager()->discoFeatures().contains(QStringLiteral("urn:xmpp:sxe:0#connections"))) {
        qInfo("File request test skipped: no DTLS/SCTP backend");
        return 77;
    }

    TcpPortReserver reserver;
    Endpoint peer(QStringLiteral("peer")), corporate(QStringLiteral("corporate")), personal(QStringLiteral("personal"));
    const auto features = peer.client.jingleManager()->discoFeatures();
    for (auto *endpoint : { &peer, &corporate, &personal }) {
        endpoint->client.setTcpPortReserver(&reserver);
        endpoint->client.jingleICEManager()->setSelfAddress(QHostAddress::LocalHost);
    }
    for (auto *endpoint : { &corporate, &personal }) {
        setPeerFeatures(peer.client, endpoint->jid, features);
        setPeerFeatures(endpoint->client, peer.jid, features);
    }

    QTemporaryDir dir;
    check(dir.isValid(), "no temporary directory");
    const QByteArray payload = QByteArray(16384, 'x') + QByteArray(16384, 'y');
    const auto       path    = dir.filePath(QStringLiteral("cached-copy"));
    QFile            copy(path);
    check(copy.open(QIODevice::WriteOnly) && copy.write(payload) == payload.size(), "cannot write the cached copy");
    copy.close();

    const auto hash = Hash::from(Hash::Sha256, payload);
    FT::File   file;
    file.setName(QStringLiteral("report.bin"));
    file.setSize(quint64(payload.size()));
    file.addHash(hash);
    FT::File unknown;
    unknown.setName(QStringLiteral("unknown.bin"));
    unknown.setSize(quint64(payload.size()));
    unknown.addHash(Hash::from(Hash::Sha256, QByteArray("some other file")));

    profileDirectory = dir.path();
    FileSharingCatalog catalog;
    check(catalog.serve(QStringLiteral("corporate"), Jid(), { file, {} }, path), "cannot publish the file");
    const auto corporateLookup = lookupFor(catalog, QStringLiteral("corporate"), path, hash);
    const auto personalLookup  = lookupFor(catalog, QStringLiteral("personal"), path, hash);

    const auto published = request(peer, corporate, corporateLookup, file, payload.size());
    check(published.refusal.isEmpty() && published.received == payload, "a published file was not served intact");

    const auto cached = request(peer, personal, personalLookup, file, payload.size());
    check(cached.received.isEmpty() && !cached.refusal.isEmpty(), "another account served a file it merely holds");

    const auto missing = request(peer, corporate, corporateLookup, unknown, payload.size());
    check(missing.received.isEmpty() && !missing.refusal.isEmpty(), "an unknown file was not refused");
    check(cached.refusal == missing.refusal, "a requester can tell a file not shared here from an unknown one");

    auto mixed = file;
    mixed.addHash(Hash::from(Hash::Sha1, QByteArray("a different private file")));
    const auto mixedRequest = request(peer, corporate, corporateLookup, mixed, payload.size());
    check(mixedRequest.received.isEmpty() && mixedRequest.refusal == missing.refusal,
          "a served hash authorized an unrelated hash in the same request");

    offerIsLeftToTheUser(peer, personal, personalLookup, file);

    // Joining the publication of a file already held is this account's own decision.
    check(catalog.serve(QStringLiteral("personal"), Jid(), { file, {} }, path), "cannot join the publication");
    const auto joined = request(peer, personal, personalLookup, file, payload.size());
    check(joined.refusal.isEmpty() && joined.received == payload, "a joined file was not served intact");

    qInfo("File requests are answered per account");
}
