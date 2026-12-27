// SPDX-License-Identifier: GPL-2.0-or-later
#include "omemopepcleanup.h"
#include "recordingstream.h"

#include <QSignalSpy>
#include <QTest>
#include <QtCrypto>

class CleanupTest : public QObject {
    Q_OBJECT
private slots:
    void remove_data()
    {
        QTest::addColumn<bool>("forbidden");
        QTest::newRow("remove-listed-and-retired") << false;
        QTest::newRow("retain-list-for-retry") << true;
    }

    void remove()
    {
        QFETCH(bool, forbidden);
        using Omemo = XMPP::OmemoEncryption;
        NoNetworkConnector connector;
        RecordingStream stream(&connector);
        XMPP::Client client;
        client.start("example.test", "alice", {}, "desktop");
        client.connectToServer(&stream, XMPP::Jid("alice@example.test/desktop"));
        PsiOmemo::PepCleanup task(&client);
        QSignalSpy finished(&task, &XMPP::Task::finished);
        task.go();
        QStringList deleted;
        QSet<QString> ids;
        for (int i = 0; i < 7 && finished.isEmpty(); ++i) {
            QTRY_VERIFY(!stream.written.isEmpty());
            auto request = stream.written.takeFirst();
            QCOMPARE(request.attribute("to"), QString("alice@example.test"));
            auto id = request.attribute("id");
            QVERIFY(!id.isEmpty() && !ids.contains(id));
            ids.insert(id);
            QDomDocument doc;
            auto reply = doc.createElementNS("jabber:client", "iq");
            doc.appendChild(reply);
            reply.setAttribute("id", id);
            reply.setAttribute("type", "result");
            reply.setAttribute("from", "bob@example.test");
            QVERIFY(!task.take(reply));
            reply.setAttribute("from", "alice@example.test");
            if (i == 0) {
                QCOMPARE(request.firstChildElement().namespaceURI(), QString("http://jabber.org/protocol/disco#items"));
                auto query = doc.createElementNS("http://jabber.org/protocol/disco#items", "query");
                reply.appendChild(query);
                for (const auto &node : { Omemo::legacyBundleNode(7), QString("urn:xmpp:avatar:data"),
                                          Omemo::legacyBundleNode(8) + ":other" }) {
                    auto item = doc.createElement("item");
                    item.setAttribute("node", node);
                    query.appendChild(item);
                }
            } else if (i == 1) {
                auto pubsub = request.firstChildElement();
                QCOMPARE(pubsub.namespaceURI(), QString("http://jabber.org/protocol/pubsub"));
                auto payload = doc.importNode(pubsub, true).toElement();
                reply.appendChild(payload);
                auto items = payload.firstChildElement("items");
                QCOMPARE(items.attribute("node"), Omemo::legacyDevicesNode());
                auto item = doc.createElement("item");
                items.appendChild(item);
                auto list = doc.createElementNS(Omemo::legacyNamespaceUri(), "list");
                item.appendChild(list);
                auto device = doc.createElement("device");
                device.setAttribute("id", "42");
                list.appendChild(device);
            } else {
                QCOMPARE(request.attribute("type"), QString("set"));
                auto pubsub = request.firstChildElement();
                QCOMPARE(pubsub.namespaceURI(), QString("http://jabber.org/protocol/pubsub#owner"));
                const auto node = pubsub.firstChildElement("delete").attribute("node");
                deleted.append(node);
                if (node == Omemo::legacyBundleNode(7)) {
                    reply.setAttribute("type", "error");
                    auto error = doc.createElement("error");
                    error.setAttribute("type", "cancel");
                    error.appendChild(doc.createElementNS("urn:ietf:params:xml:ns:xmpp-stanzas",
                                                          forbidden ? "forbidden" : "item-not-found"));
                    reply.appendChild(error);
                }
            }
            stream.inject(reply);
            QTRY_VERIFY(!stream.written.isEmpty() || !finished.isEmpty());
        }
        QCOMPARE(finished.size(), 1);
        QCOMPARE(task.success(), !forbidden);
        QStringList expected { Omemo::legacyBundleNode(42), Omemo::legacyBundleNode(7),
                               Omemo::bundlesNode(), Omemo::devicesNode() };
        if (!forbidden)
            expected.append(Omemo::legacyDevicesNode());
        QCOMPARE(deleted, expected);
        QVERIFY(stream.written.isEmpty());
    }
};

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QCA::Initializer qca;
    CleanupTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "omemopepcleanup.moc"
