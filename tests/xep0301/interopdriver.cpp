// SPDX-License-Identifier: GPL-2.0-or-later
// Line-delimited JSON test control; XML goes through the real Iris stream parser.
#include "../../iris/src/xmpp/xmpp-core/parser.h"
#include "../../iris/tests/message/fixture.h"
#include "rtt/rttcontroller.h"
#include <QApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtCrypto>
#include <iostream>
#include <iris/xmpp_message.h>
using namespace PsiRtt;
using namespace XMPP::Rtt;
int main(int argc, char **argv)
{
    QApplication          app(argc, argv);
    QCA::Initializer      qca;
    MessageTest::Endpoint endpoint;
    const auto            local  = QStringLiteral("alice@example.test/psi");
    const auto            remote = QStringLiteral("bob@example.test/stanza");
    ChatContext           context { remote, true, false, true, true };
    QString               draft;
    QJsonArray            outgoing;
    XMPP::Parser          parser;
    parser.appendData("<stream:stream xmlns='jabber:client' xmlns:stream='http://etherx.jabber.org/streams'>");
    if (parser.readNext().type() != XMPP::Parser::Event::DocumentOpen)
        return 2;
    Controller  widget({ [&] { return context; }, [&] { return draft; },
                         [&](const QString &peer, const Packet &packet) {
                            XMPP::Message message { XMPP::Jid(peer) };
                            message.setFrom(XMPP::Jid(local));
                            message.setType(XMPP::Message::Type::Chat);
                            message.setRtt(packet.event, packet.sequence, packet.actions, packet.id);
                            outgoing.append(message.toStanza(&endpoint.stream).toString());
                            return true;
                        } });
    std::string line;
    while (std::getline(std::cin, line)) {
        outgoing = QJsonArray();
        QJsonParseError error;
        const auto      request = QJsonDocument::fromJson(QByteArray::fromStdString(line), &error).object();
        QString         failure;
        const auto      op = request.value(QStringLiteral("op")).toString();
        if (error.error != QJsonParseError::NoError)
            return 3;
        if (op == QLatin1String("enable"))
            widget.enableSharing(request.value("value").toBool());
        else if (op == QLatin1String("compose"))
            draft = request.value("text").toString();
        else if (op == QLatin1String("commit"))
            widget.committed();
        else if (op == QLatin1String("encrypted"))
            context.encrypted = request.value("value").toBool();
        else if (op == QLatin1String("receive")) {
            const auto xml = request.value(QStringLiteral("xml")).toString();
            parser.appendData(xml.toUtf8());
            const auto event = parser.readNext();
            if (event.isNull() || event.type() != XMPP::Parser::Event::Element)
                failure = QStringLiteral("Iris rejected stanza");
            else {
                XMPP::Message message;
                if (!message.fromStanza(endpoint.stream.createStanza(event.element())))
                    failure = QStringLiteral("Iris rejected message");
                else if (message.type() == XMPP::Message::Type::Chat && message.from().full() == remote
                         && message.to().full() == local)
                    widget.receive(remote, message.rtt(), !message.body().isNull());
            }
        }
        widget.poll();
        const QJsonObject response { { QStringLiteral("outgoing"), outgoing },
                                     { QStringLiteral("preview"), widget.previewText() },
                                     { QStringLiteral("sharing"), widget.sharing() },
                                     { QStringLiteral("error"), failure } };
        std::cout << QJsonDocument(response).toJson(QJsonDocument::Compact).toStdString() << std::endl;
    }
}
