// SPDX-License-Identifier: GPL-2.0-or-later
#include <QCoreApplication>
#include <QCryptographicHash>
#include <iris/xmpp_features.h>
#include <QTimer>
#include <QtCrypto>
#include <iris/xmpp.h>
#include <iris/xmpp_client.h>
#include <iris/xmpp_clientstream.h>
#include <iris/xmpp_status.h>
#include <iris/xmpp_tasks.h>

bool setupOtrPeer(XMPP::Client &, QCoreApplication &);
bool setupLibotrPeer(XMPP::Client &, QCoreApplication &);

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc != 3)
        return 2;
    bool ok = false;
    const auto port = QString::fromLocal8Bit(argv[1]).toUShort(&ok);
    if (!ok || !port)
        return 2;
    const auto mode = QByteArray(argv[2]);
    QCA::Initializer qca;
    const XMPP::Jid jid(QStringLiteral("user02@localhost/otr-peer"));
    XMPP::AdvancedConnector connector;
    connector.setOptHostPort(QStringLiteral("127.0.0.1"), port);
    connector.setOptSSL(false);
    XMPP::ClientStream stream(&connector, nullptr);
    stream.setAllowPlain(XMPP::ClientStream::AllowPlain);
    stream.setRequireMutualAuth(false);
    stream.setCompress(false);
    stream.setNoopTime(0);
    XMPP::Client client;
    if (mode == "qca" ? !setupOtrPeer(client, app) :
        mode == "libotr" ? !setupLibotrPeer(client, app) : true)
        return 2;
    if (mode == "libotr")
        client.setFeatures(XMPP::Features({ QStringLiteral("urn:xmpp:rtt:0") }));
    QObject::connect(&stream, &XMPP::ClientStream::needAuthParams, &app, [&](bool user, bool pass, bool realm) {
        if (user)
            stream.setUsername(jid.node());
        if (pass)
            stream.setPassword(QStringLiteral("ci-pass-02"));
        if (realm)
            stream.setRealm(jid.domain());
        stream.continueAfterParams();
    });
    QObject::connect(&stream, &XMPP::ClientStream::warning, &app, [&](int) { stream.continueAfterWarning(); });
    QObject::connect(&stream, &XMPP::Stream::error, &app, [&](int error) {
        qCritical("PEER stream error %d", error);
        app.exit(2);
    });
    const auto roster = [&] { client.rosterRequest(false); };
    QObject::connect(&client, &XMPP::Client::rosterRequestFinished, &app, [&](bool success, int, const QString &error) {
        if (!success) {
            qCritical("PEER roster failed: %s", qPrintable(error));
            app.exit(2);
            return;
        }
        client.setPresence(XMPP::Status(XMPP::Status::Online));
        qInfo("PEER-READY");
    });
    QObject::connect(&stream, &XMPP::ClientStream::authenticated, &app, [&] {
        if (stream.jid().full() != jid.full()) {
            app.exit(2);
            return;
        }
        client.start(jid.domain(), jid.node(), QStringLiteral("ci-pass-02"), jid.resource());
        client.setCaps(XMPP::CapsSpec(QStringLiteral("https://psi-im.org/otr-test"), QCryptographicHash::Sha1));
        if (client.isSessionRequired()) {
            auto *task = new XMPP::JT_Session(client.rootTask());
            QObject::connect(task, &XMPP::Task::finished, &app, [&, task] {
                if (task->success())
                    roster();
                else
                    app.exit(2);
            });
            task->go(true);
        } else {
            roster();
        }
    });
    client.connectToServer(&stream, jid);
    QTimer::singleShot(85000, &app, [&] { app.exit(4); });
    const int result = app.exec();
    client.close();
    return result;
}
