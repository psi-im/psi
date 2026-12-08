// SPDX-License-Identifier: GPL-2.0-or-later
// The peer checks the actual wire body and replies with an encrypted message.
#include <QCoreApplication>
#include <QTemporaryDir>
#include <iris/xmpp_client.h>
#include <iris/xmpp_features.h>
#include <iris/xmpp_message.h>
#include <qca-otr/negotiation.h>
#include <qca-otr/profilestore.h>
#include <qca-otr/session.h>

bool setupOtrPeer(XMPP::Client &client, QCoreApplication &app)
{
    auto qca = std::make_shared<QCA::Initializer>();
    QTemporaryDir dir;
    if (!dir.isValid())
        return false;
    QcaOtr::ProfileStore store(dir.path(), QByteArrayLiteral("psi-test"));
    const auto account = QByteArrayLiteral("otr-fixture-peer");
    QString error;
    if (!store.load(&error) || !store.ensureIdentity(account, &error)) {
        qCritical("Could not create the OTR peer identity: %s", qPrintable(error));
        return false;
    }
    const auto instance = store.ensureInstanceTag(account, nullptr, &error);
    if (instance < 0x100)
        return false;
    auto session = std::make_shared<QcaOtr::OtrSession>(store.identity(account)->key, instance);
    client.setFeatures(XMPP::Features(QStringList { QStringLiteral("urn:xmpp:otr:0"), QStringLiteral("urn:xmpp:rtt:0") }));

    const bool incoming = qEnvironmentVariableIsSet("PSI_UI_OTR_INCOMING_TEST");
    QObject::connect(&client, &XMPP::Client::messageReceived, &app,
                     [&client, &app, qca, session, incoming, queries = 0, received = 0](const XMPP::Message &message) mutable {
        Q_UNUSED(qca); // The provider outlives the cryptographic session.
        if (message.rtt()) {
            qCritical("Unencrypted RTT reached the OTR peer");
            app.exit(3);
            return;
        }
        if (message.body().isEmpty())
            return;
        const auto body = message.body().toUtf8();
        const auto send = [&client, &message](const QVector<QByteArray> &packets, bool reply) {
            for (const auto &packet : packets) {
                XMPP::Message out(message.from());
                out.setType(XMPP::Message::Type::Chat);
                out.setId(client.genUniqueId());
                out.setBody(QString::fromUtf8(packet));
                auto stanza = out.toStanza(&client.stream());
                auto element = stanza.element();
                auto doc = element.ownerDocument();
                auto eme = doc.createElementNS(QStringLiteral("urn:xmpp:eme:0"), QStringLiteral("encryption"));
                eme.setAttribute(QStringLiteral("namespace"), QStringLiteral("urn:xmpp:otr:0"));
                element.appendChild(eme);
                // This outer XML is unrelated to the authenticated OTR text.
                if (reply) {
                    auto subject = doc.createElementNS(QStringLiteral("jabber:client"), QStringLiteral("subject"));
                    subject.appendChild(doc.createTextNode(QStringLiteral("Unverified OTR subject")));
                    element.appendChild(subject);
                }
                client.send(element);
            }
        };
        if (incoming) {
            auto greeting = body;
            QcaOtr::Negotiation::stripWhitespaceTag(&greeting);
            if (greeting == "serverless-otr-start") {
                qInfo("PEER-OTR-START: initiating after the plaintext greeting");
                send(session->startNegotiation().messages, false);
                return;
            }
        }
        bool query = false;
        QcaOtr::Negotiation::queryVersions(body, &query);
        if (query)
            ++queries;
        const auto result = session->processIncoming(body);
        send(result.outgoingMessages, false);
        const auto reply = [&](const QByteArray &text) {
            QVector<QByteArray> packets;
            if (!session->sendMessage(result.peerInstance, text, &packets)) {
                app.exit(3);
                return;
            }
            send(packets, true);
        };
        if (incoming && result.status == QcaOtr::SessionStatus::Authenticated) {
            qInfo("PEER-OTR-AUTHENTICATED: sending the first encrypted message");
            reply(QByteArrayLiteral("OTR response <b>literal</b>"));
            return;
        }
        if (result.status == QcaOtr::SessionStatus::Plaintext || result.status == QcaOtr::SessionStatus::Error
            || result.status == QcaOtr::SessionStatus::Unreadable) {
            qCritical("The peer received plaintext or invalid OTR data (status %d)", int(result.status));
            app.exit(3);
            return;
        }
        if (result.status != QcaOtr::SessionStatus::Message)
            return;
        using Hint = XMPP::Message;
        const auto hints = Hint::NoCopy | Hint::NoPermanentStore;
        const auto expected = received == 0 ? QByteArrayLiteral("serverless-ui-test")
                                            : QByteArrayLiteral("serverless-ui-test-queued");
        const int count = incoming ? 1 : 2;
        if (body.contains("serverless-ui-test") || result.plaintext != expected
            || (message.processingHints() & hints) != hints || queries != (incoming ? 0 : 1) || received >= count) {
            qCritical("OTR did not protect sends using one negotiation");
            app.exit(3);
            return;
        }
        if (++received != count)
            return;
        reply(incoming ? QByteArrayLiteral("OTR reply accepted") : QByteArrayLiteral("OTR response <b>literal</b>"));
        qInfo("PEER-OTR-MESSAGE-OK");
    });
    return true;
}
