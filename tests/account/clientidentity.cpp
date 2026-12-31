// SPDX-License-Identifier: GPL-2.0-or-later
#include "accountclientidentity.h"
#include "recordingstream.h"

#include <QTest>
#include <QtCrypto>
#include <iris/xmpp_status.h>

using namespace XMPP;

class ClientIdentityTest : public QObject {
    Q_OBJECT

private slots:
    void disclosure()
    {
        Client client;
        const AccountClientIdentity::Defaults defaults { "Psi", "2.1", "Linux", "6", "https://psi.test/caps" };
        const QVariantMap profile { { "client-version", "42" }, { "os-name", "Other" }, { "os-version", "7" } };
        for (bool version : { false, true }) {
            for (bool os : { false, true }) {
                AccountClientIdentity::apply(client, profile, defaults, { version, os });
                QCOMPARE(client.clientName(), defaults.name);
                QCOMPARE(client.clientVersion(), version ? QStringLiteral("42") : QString());
                QCOMPARE(client.OSName(), os ? QStringLiteral("Other") : QString());
                QCOMPARE(client.OSVersion(), os ? QStringLiteral("7") : QString());
            }
        }
    }

    void switchProfile_data()
    {
        QTest::addColumn<QString>("clientName");
        QTest::newRow("Psi") << QStringLiteral("Psi");
        QTest::newRow("Psi+") << QStringLiteral("Psi+");
    }

    void switchProfile()
    {
        QFETCH(QString, clientName);
        NoNetworkConnector connector;
        RecordingStream stream(&connector);
        Client client;
        client.start("example.test", "alice", {}, "desktop");
        client.connectToServer(&stream, Jid("alice@example.test/desktop"));
        client.capsManager()->setEnabled(true);
        DiscoItem::Identity identity;
        identity.category = "client";
        identity.type = "pc";
        client.setIdentity(identity);
        const AccountClientIdentity::Defaults defaults { clientName, "2.1", "Linux", "6", "https://psi.test/caps" };
        const auto presence = [&] {
            for (const auto &stanza : stream.written)
                if (stanza.tagName() == "presence")
                    return stanza.firstChildElement("c");
            return QDomElement();
        };
        int serial = 0;
        const auto verify = [&](const QDomElement &caps, const QString &name, const QString &node) {
            QCOMPARE(caps.attribute("node"), node);
            QCOMPARE(caps.attribute("hash"), QString("sha-1"));
            const auto ver = caps.attribute("ver");
            QVERIFY(!ver.isEmpty());
            const auto key = node + "#" + ver;
            const auto id = QString::number(++serial);
            QDomDocument doc;
            auto iq = doc.createElementNS("jabber:client", "iq");
            doc.appendChild(iq);
            iq.setAttribute("from", "bob@example.test/mobile");
            iq.setAttribute("type", "get");
            iq.setAttribute("id", id);
            auto query = doc.createElementNS("http://jabber.org/protocol/disco#info", "query");
            query.setAttribute("node", key);
            iq.appendChild(query);
            stream.inject(iq);
            const auto response = [&] {
                for (const auto &stanza : stream.written)
                    if (stanza.tagName() == "iq" && stanza.attribute("id") == id && stanza.attribute("type") == "result")
                        return stanza.firstChildElement("query");
                return QDomElement();
            };
            QTRY_VERIFY(!response().isNull());
            const auto answer = response();
            QCOMPARE(answer.attribute("node"), key);
            QCOMPARE(answer.firstChildElement("identity").attribute("name"), name);
            QString software;
            const auto fields = answer.elementsByTagName("field");
            for (int i = 0; i < fields.count(); ++i) {
                const auto field = fields.at(i).toElement();
                if (name == "XMPP") {
                    const auto key = field.attribute("var");
                    QVERIFY(key != "os" && key != "os_version" && key != "software_version");
                }
                if (field.attribute("var") == "software")
                    software = field.firstChildElement("value").text();
            }
            QCOMPARE(software, name);
            QCOMPARE(DiscoItem::fromDiscoInfoResult(answer).capsHash(QCryptographicHash::Sha1), ver);
            qInfo() << name << node << ver;
        };

        const auto verifyVersion = [&](const QString &name, const QString &version, const QString &os) {
            QDomDocument request;
            auto iq = request.createElementNS("jabber:client", "iq");
            request.appendChild(iq);
            iq.setAttribute("from", "bob@example.test/mobile");
            iq.setAttribute("type", "get");
            const auto id = QString::number(++serial);
            iq.setAttribute("id", id);
            iq.appendChild(request.createElementNS("jabber:iq:version", "query"));
            stream.inject(iq);
            const auto reply = [&] {
                for (const auto &stanza : stream.written)
                    if (stanza.attribute("id") == id && stanza.attribute("type") == "result")
                        return stanza.firstChildElement("query");
                return QDomElement();
            };
            QTRY_VERIFY(!reply().isNull());
            QCOMPARE(reply().firstChildElement("name").text(), name);
            const auto versionElement = reply().firstChildElement("version");
            const auto osElement = reply().firstChildElement("os");
            QVERIFY(!versionElement.isNull());
            QCOMPARE(versionElement.text(), version);
            QCOMPARE(osElement.isNull(), os.isEmpty());
            QCOMPARE(osElement.text(), os);
        };

        AccountClientIdentity::apply(client, {}, defaults);
        client.setPresence(Status());
        QTRY_VERIFY(!presence().isNull());
        const auto original = presence();
        verify(original, clientName, defaults.node);
        verifyVersion(clientName, defaults.version, "Linux 6");

        stream.written.clear();
        QVariantMap profile { { "client-name", "Other" }, { "caps-node", "" } };
        AccountClientIdentity::apply(client, profile, defaults);
        QTRY_VERIFY(!presence().isNull());
        const auto changed = presence();
        verify(changed, "Other", defaults.node);
        QVERIFY(changed.attribute("ver") != original.attribute("ver"));
        verify(original, defaults.name, defaults.node);

        stream.written.clear();
        profile["caps-node"] = "https://other.test/caps";
        AccountClientIdentity::apply(client, profile, defaults);
        QTRY_VERIFY(!presence().isNull());
        verify(presence(), "Other", profile.value("caps-node").toString());
        QCOMPARE(presence().attribute("ver"), changed.attribute("ver"));

        // An explicit privacy choice also wins over non-empty plugin overrides.
        stream.written.clear();
        AccountClientIdentity::apply(client, { { "client-name", "XMPP" }, { "client-version", "42" },
                                               { "os-name", "Other" }, { "os-version", "7" } },
                                     defaults, { false, false });
        QTRY_VERIFY(!presence().isNull());
        verify(presence(), "XMPP", defaults.node);

        verifyVersion("XMPP", {}, {});

        // Client Switcher deliberately supplies empty, non-null strings here.
        // Falling back to the account defaults would publish the original OS.
        stream.written.clear();
        const QVariantMap restricted { { "client-name", QStringLiteral("XMPP") },
                                       { "client-version", QStringLiteral("") },
                                       { "os-name", QStringLiteral("") },
                                       { "os-version", QStringLiteral("") },
                                       { "caps-node", QStringLiteral("https://xmpp.org/") } };
        AccountClientIdentity::apply(client, restricted, defaults);
        QTRY_VERIFY(!presence().isNull());
        verify(presence(), "XMPP", "https://xmpp.org/");
        verifyVersion("XMPP", {}, {});
        QVERIFY(presence().attribute("ver") != changed.attribute("ver"));
        QVERIFY(presence().attribute("ver") != original.attribute("ver"));

        stream.written.clear();
        AccountClientIdentity::apply(client, {}, defaults);
        QTRY_VERIFY(!presence().isNull());
        verify(presence(), defaults.name, defaults.node);
        verifyVersion(clientName, defaults.version, "Linux 6");
        QCOMPARE(presence().attribute("ver"), original.attribute("ver"));
    }
};

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QCA::Initializer qca;
    ClientIdentityTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "clientidentity.moc"
