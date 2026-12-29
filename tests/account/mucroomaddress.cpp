#include "mucroomaddress.h"
#include <QtTest>

class MucRoomAddressTest : public QObject {
    Q_OBJECT
private slots:
    void addresses()
    {
        const auto plain = MucRoomAddress::parse("  lounge@conference.example.org/Nick  ");
        QCOMPARE(plain.jid.bare(), QString("lounge@conference.example.org"));
        QCOMPARE(plain.jid.resource(), QString("Nick"));
        QVERIFY(plain.password.isEmpty());
        const auto link = MucRoomAddress::parse("xmpp:lounge@conference.example.org?join;password=a%3Bb%2Bc%25");
        QCOMPARE(link.jid.bare(), plain.jid.bare());
        QCOMPARE(link.password, QString("a;b+c%"));
        QCOMPARE(MucRoomAddress::parse("XMPP:lounge@conference.example.org?join").jid.bare(), plain.jid.bare());
    }

    void rejectOtherTargets()
    {
        for (const auto *input : { "", "conference.example.org", "room@", "@host", "room@host@other", "room@bad host",
                                   "xmpp:room@host?message", "xmpp://me@host/room@other?join",
                                   "https://host/room@other", "xmpp:room@host?join#fragment" })
            QVERIFY2(!MucRoomAddress::parse(input).jid.isValid(), input);
    }
};

QTEST_GUILESS_MAIN(MucRoomAddressTest)
#include "mucroomaddress.moc"
