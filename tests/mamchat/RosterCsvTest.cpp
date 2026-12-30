/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "contactmanager/rostercsv.h"
#include <QtTest>

class RosterCsvTest : public QObject {
    Q_OBJECT
private slots:
    void roundTrip()
    {
        const QList<RosterCsv::Contact> contacts {
            { "test@example.org", QStringLiteral("Иван, \"Ваня\"\r\nII"), { "a,b", "two\nlines" } },
            { "second@example.org", "=1+2", { "'quoted" } },
            { "third@example.org", " @formula", {} }
        };
        const auto csv = RosterCsv::encode(contacts);
        QVERIFY(csv.startsWith("\xef\xbb\xbf\"JID\",\"Name\",\"Group 1\",\"Group 2\"\r\n"));
        QVERIFY(csv.contains("\"'=1+2\",\"''quoted\",\"\""));
        QVERIFY(csv.contains("\"' @formula\""));
        const auto result = RosterCsv::decode(csv);
        QVERIFY(result);
        QCOMPARE(result->size(), contacts.size());
        for (int i = 0; i < contacts.size(); ++i) {
            QCOMPARE(result->at(i).jid, contacts.at(i).jid);
            QCOMPARE(result->at(i).name, contacts.at(i).name);
            QCOMPARE(result->at(i).groups, contacts.at(i).groups);
        }
    }

    void plainCsv()
    {
        auto result = RosterCsv::decode("group,Nick,jid\n\nFriends,Lee, test@example.org ");
        QVERIFY(result);
        QCOMPARE(result->size(), 1);
        QCOMPARE(result->first().jid, QString("test@example.org"));
        QCOMPARE(result->first().name, QString("Lee"));
        QCOMPARE(result->first().groups, QStringList { "Friends" });
        result = RosterCsv::decode("JID\r\na@example.org\r\n");
        QVERIFY(result);
        QCOMPARE(result->size(), 1);
        QVERIFY(result->first().name.isEmpty());
        QVERIFY(result->first().groups.isEmpty());
    }

    void invalidInput()
    {
        for (const auto *csv : { "", "Name\nA", "JID,JID", "JID,unknown", "JID,Name,Nick",
                                 "JID\n\xff", "JID,Name\n,x", "JID,Name\na,b\nc", "JID\na,b",
                                 "JID\na\"b", "JID\n\"abc", "JID\n\"ab\"c" })
            QVERIFY2(!RosterCsv::decode(csv), csv);
    }
};

QTEST_APPLESS_MAIN(RosterCsvTest)
#include "RosterCsvTest.moc"
