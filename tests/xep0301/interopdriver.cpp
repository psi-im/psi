// SPDX-License-Identifier: GPL-2.0-or-later
// Line-delimited JSON test control; XML goes through the real Iris stream parser.
#include "../../iris/src/xmpp/xmpp-core/parser.h"
#include "rtt/rttchatwidget.h"
#include "rtt/rttxml.h"
#include <QApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <iostream>
using namespace PsiRtt;
int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    const auto local = QStringLiteral("alice@example.test/psi");
    const auto remote = QStringLiteral("bob@example.test/stanza");
    ChatContext context { remote, true, false, true, true };
    QString draft;
    QJsonArray outgoing;
    XMPP::Parser parser;
    parser.appendData("<stream:stream xmlns='jabber:client' xmlns:stream='http://etherx.jabber.org/streams'>");
    if (parser.readNext().type() != XMPP::Parser::Event::DocumentOpen) return 2;
    ChatWidget widget({ [&] { return context; }, [&] { return draft; },
        [&](const QString &peer, const Packet &packet) {
            QDomDocument doc;
            auto message = doc.createElementNS(QStringLiteral("jabber:client"), QStringLiteral("message"));
            message.setAttribute(QStringLiteral("from"), local); message.setAttribute(QStringLiteral("to"), peer);
            message.setAttribute(QStringLiteral("type"), QStringLiteral("chat"));
            message.appendChild(toXml(doc, packet)); doc.appendChild(message);
            outgoing.append(serialize(doc)); return true;
        } });
    std::string line;
    while (std::getline(std::cin, line)) {
        outgoing = QJsonArray();
        QJsonParseError error;
        const auto request = QJsonDocument::fromJson(QByteArray::fromStdString(line), &error).object();
        QString failure;
        const auto op = request.value(QStringLiteral("op")).toString();
        if (error.error != QJsonParseError::NoError) return 3;
        if (op == QLatin1String("enable")) widget.enableSharing(request.value("value").toBool());
        else if (op == QLatin1String("compose")) draft = request.value("text").toString();
        else if (op == QLatin1String("commit")) widget.committed();
        else if (op == QLatin1String("encrypted")) context.encrypted = request.value("value").toBool();
        else if (op == QLatin1String("receive")) {
            const auto xml = request.value(QStringLiteral("xml")).toString();
            parser.appendData(xml.toUtf8());
            const auto event = parser.readNext();
            if (event.isNull() || event.type() != XMPP::Parser::Event::Element) failure = QStringLiteral("Iris rejected stanza");
            else {
                const auto message = event.element();
                const auto from = message.attribute(QStringLiteral("from"));
                if (message.namespaceURI() == QLatin1String("jabber:client") && message.localName() == QLatin1String("message")
                    && message.attribute(QStringLiteral("type")) == QLatin1String("chat") && from == remote
                    && message.attribute(QStringLiteral("to")) == local) {
                    bool body = false; int count = 0;
                    QDomElement rtt;
                    for (auto e = message.firstChildElement(); !e.isNull(); e = e.nextSiblingElement()) {
                        if (e.namespaceURI() == xmlNamespace() && e.localName() == QLatin1String("rtt")) { rtt = e; ++count; }
                        if (e.namespaceURI() == QLatin1String("jabber:client") && e.localName() == QLatin1String("body")) body = true;
                    }
                    widget.receive(from, count == 1 ? fromXml(rtt) : std::optional<Packet>(), body);
                }
            }
        }
        widget.poll();
        const QJsonObject response { { QStringLiteral("outgoing"), outgoing },
            { QStringLiteral("preview"), widget.previewText() }, { QStringLiteral("sharing"), widget.sharing() },
            { QStringLiteral("error"), failure } };
        std::cout << QJsonDocument(response).toJson(QJsonDocument::Compact).toStdString() << std::endl;
    }
}
