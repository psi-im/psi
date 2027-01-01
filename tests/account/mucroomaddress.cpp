#include "mucroomaddress.h"
#include "mucuniqueroom.h"
#include "recordingstream.h"
#include "uriaccount.h"
#include <QtCrypto>
#include <QtTest>

class MucRoomAddressTest : public QObject {
    Q_OBJECT
private slots:
    void explicitAccount()
    {
        struct Account {
            XMPP::Jid address;
            XMPP::Jid jid() const { return address; }
        };
        Account home { XMPP::Jid("home@example.org/desktop") };
        Account work { XMPP::Jid("work@example.org/laptop") };
        Account duplicate { XMPP::Jid("work@example.org/phone") };
        QList<Account *> enabled { &home, &work };
        const XMPP::Jid requested("work@example.org");
        QCOMPARE(UriAccount::find(enabled, requested), &work);
        QVERIFY(!UriAccount::find(enabled, XMPP::Jid("work@example.org/phone")));
        QVERIFY(!UriAccount::find(enabled, XMPP::Jid("unknown@example.org")));
        QVERIFY(!UriAccount::find(enabled, XMPP::Jid()));
        enabled.append(&duplicate);
        QVERIFY(!UriAccount::find(enabled, requested));
        enabled = { &home };
        QVERIFY(!UriAccount::find(enabled, requested));
    }

    void addresses()
    {
        const auto plain = MucRoomAddress::parse("  lounge@conference.example.org/Nick  ");
        QCOMPARE(plain.jid.bare(), QString("lounge@conference.example.org"));
        QCOMPARE(plain.jid.resource(), QString("Nick"));
        QVERIFY(plain.password.isEmpty());
        const auto link = MucRoomAddress::parse("xmpp:lounge@conference.example.org?join;password=a%3Bb%2Bc%25");
        QCOMPARE(link.jid.bare(), plain.jid.bare());
        QCOMPARE(link.password, QString("a;b+c%"));
        const auto named = MucRoomAddress::parse("xmpp:lounge@conference.example.org/My%20Nick?join");
        QCOMPARE(named.jid.resource(), QString("My Nick"));
        QCOMPARE(MucRoomAddress::parse("XMPP:lounge@conference.example.org?join").jid.bare(), plain.jid.bare());
    }

    void uniqueRoom()
    {
        const auto service = MucUniqueRoom::serviceAddress(" conference.example.org ");
        QVERIFY(service.isValid());
        for (const auto *input :
             { "", "room@host", "host/nick", "xmpp:host", "host?join", "bad host", "host#fragment" })
            QVERIFY(!MucUniqueRoom::serviceAddress(input).isValid());

        QDomDocument doc;
        auto         iq = MucUniqueRoom::request(&doc, service, "req");
        QCOMPARE(iq.attribute("type"), QString("get"));
        QCOMPARE(iq.attribute("id"), QString("req"));
        QCOMPARE(iq.attribute("to"), service.domain());
        auto unique = iq.firstChildElement();
        QCOMPARE(unique.namespaceURI(), QString("http://jabber.org/protocol/muc#unique"));
        QCOMPARE(unique.tagName(), QString("unique"));
        QVERIFY(unique.text().isEmpty());

        iq.setAttribute("type", "result");
        const auto result = [&] { return MucUniqueRoom::parseResult(iq, service); };
        QVERIFY(!result().isValid());
        auto node = doc.createTextNode("new-room");
        unique.appendChild(node);
        QCOMPARE(result().full(), QString("new-room@conference.example.org"));
        for (const auto *bad : { " ", "room@other", "room/nick", "two words" }) {
            node.setData(bad);
            QVERIFY(!result().isValid());
        }
        node.setData("new-room");
        iq.setAttribute("type", "error");
        QVERIFY(!result().isValid());
        iq.setAttribute("type", "result");
        iq.appendChild(unique.cloneNode());
        QVERIFY(!result().isValid());
        iq.removeChild(unique);
        iq.replaceChild(doc.createElementNS("urn:other", "unique"), iq.firstChild());
        iq.firstChild().appendChild(node);
        QVERIFY(!result().isValid());
    }

    void discoverBeforeRequesting()
    {
        enum Scenario { Supported, Unsupported, DiscoError, Rejected, Invalid, Timeout };
        QSet<QString> localNames;
        for (const auto scenario : { Supported, Unsupported, DiscoError, Rejected, Invalid, Timeout }) {
            const bool         supported = scenario != Unsupported && scenario != DiscoError;
            NoNetworkConnector connector;
            RecordingStream    stream(&connector);
            XMPP::Client       client;
            client.start("example.test", "alice", { }, "desktop");
            client.connectToServer(&stream, XMPP::Jid("alice@example.test/desktop"));
            const XMPP::Jid service("conference.example.test");
            MucUniqueRoom   task(client.rootTask(), service);
            QSignalSpy      finished(&task, &XMPP::Task::finished);
            if (scenario == Timeout)
                task.setTimeout(1);
            task.go();
            QTRY_COMPARE(stream.written.size(), 1);
            const auto disco = stream.written.takeFirst();
            QCOMPARE(disco.attribute("to"), service.domain());
            const auto discoNs = QStringLiteral("http://jabber.org/protocol/disco#info");
            QCOMPARE(disco.firstChildElement().namespaceURI(), discoNs);
            QDomDocument doc;
            auto         reply = doc.createElementNS("jabber:client", "iq");
            reply.setAttribute("type", "result");
            reply.setAttribute("from", service.domain());
            reply.setAttribute("id", disco.attribute("id"));
            auto query   = doc.createElementNS(discoNs, "query");
            auto feature = doc.createElementNS(discoNs, "feature");
            feature.setAttribute("var",
                                 supported ? MucUniqueRoom::ns : QStringLiteral("http://jabber.org/protocol/muc"));
            query.appendChild(feature);
            if (scenario == DiscoError) {
                reply.setAttribute("type", "error");
                reply.appendChild(doc.createElement("error"));
            } else {
                reply.appendChild(query);
            }
            QVERIFY(task.take(reply));
            if (supported) {
                QTRY_COMPARE(stream.written.size(), 1);
                const auto request = stream.written.takeFirst();
                QCOMPARE(request.attribute("to"), service.domain());
                QCOMPARE(request.firstChildElement().namespaceURI(), MucUniqueRoom::ns);
                auto unique = doc.createElementNS(MucUniqueRoom::ns, "unique");
                unique.appendChild(doc.createTextNode("new-room"));
                reply.replaceChild(unique, query);
                QVERIFY(!task.take(reply));
                reply.setAttribute("id", request.attribute("id"));
                reply.setAttribute("from", "another.example.test");
                QVERIFY(!task.take(reply));
                reply.setAttribute("from", service.domain());
                if (scenario == Timeout) {
                    QTRY_COMPARE(finished.size(), 1);
                    const auto before = task.room().full();
                    QVERIFY(!task.take(reply));
                    QCOMPARE(task.room().full(), before);
                } else {
                    if (scenario == Rejected)
                        reply.setAttribute("type", "error");
                    if (scenario == Invalid)
                        unique.firstChild().setNodeValue("wrong@other.test");
                    QVERIFY(task.take(reply));
                }
            }
            QCOMPARE(finished.size(), 1);
            QVERIFY(task.success());
            if (scenario == Supported) {
                QCOMPARE(task.room().bare(), QString("new-room@conference.example.test"));
            } else {
                QCOMPARE(task.room().domain(), service.domain());
                QVERIFY(task.room().resource().isEmpty());
                const auto  node = task.room().node();
                const QUuid uuid(node);
                QVERIFY(!uuid.isNull());
                QCOMPARE(uuid.toString(QUuid::WithoutBraces), node);
                QVERIFY(!localNames.contains(node));
                localNames.insert(node);
            }
            QVERIFY(stream.written.isEmpty());
        }
    }

    void rejectOtherTargets()
    {
        for (const auto *input : { "", "conference.example.org", "room@", "@host", "room@host@other", "room@bad host",
                                   "xmpp:room@host?message", "xmpp://me@host/room@other?join",
                                   "https://host/room@other", "xmpp:room@host?join#fragment" })
            QVERIFY2(!MucRoomAddress::parse(input).jid.isValid(), input);
    }
};

int main(int argc, char **argv)
{
    QCoreApplication   app(argc, argv);
    QCA::Initializer   qca;
    MucRoomAddressTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "mucroomaddress.moc"
