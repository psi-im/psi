/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "chatmessagecontent.h"

#include <QDomDocument>
#include <QTest>

class ChatMessageContentTest : public QObject {
    Q_OBJECT

    static XMPP::HTMLElement formattedBody()
    {
        QDomDocument doc;
        auto body = doc.createElement(QStringLiteral("body"));
        doc.appendChild(body);
        auto bold = doc.createElement(QStringLiteral("b"));
        bold.appendChild(doc.createTextNode(QStringLiteral("hello")));
        body.appendChild(bold);
        return XMPP::HTMLElement(body);
    }

private slots:
    void plainText()
    {
        const auto content = prepareChatMessageContent(QStringLiteral("hello"), {}, true);
        QCOMPARE(content.body, QStringLiteral("hello"));
        QVERIFY(!content.renderHtml);
        QVERIFY(!content.changedByFilter);
    }

    void plainTextFilter()
    {
        int calls = 0;
        const auto unchanged = prepareChatMessageContent(QStringLiteral("hello"), {}, true,
            [&calls](QString &, QDomElement &) { ++calls; });
        QCOMPARE(calls, 1);
        QCOMPARE(unchanged.body, QStringLiteral("hello"));
        QVERIFY(!unchanged.renderHtml);
        QVERIFY(!unchanged.changedByFilter);

        const auto changed = prepareChatMessageContent(QStringLiteral("hello"), {}, true,
            [](QString &body, QDomElement &) { body = QStringLiteral("translated"); });
        QCOMPARE(changed.body, QStringLiteral("translated"));
        QVERIFY(!changed.renderHtml);
        QVERIFY(changed.changedByFilter);
    }

    void richText()
    {
        const auto html = formattedBody();
        const auto content = prepareChatMessageContent(QStringLiteral("hello"), html, true);
        QVERIFY(content.renderHtml);
        QVERIFY(content.html.contains(QStringLiteral("<b>hello</b>")));
        QVERIFY(!content.changedByFilter);
        const auto plain = prepareChatMessageContent(QStringLiteral("hello"), html, false);
        QVERIFY(!plain.renderHtml);
        QCOMPARE(plain.body, QStringLiteral("hello"));
    }

    void unchangedFormatting()
    {
        const auto html = formattedBody();
        int calls = 0;
        const auto content = prepareChatMessageContent(QStringLiteral("hello"), html, true,
            [&calls](QString &, QDomElement &) { ++calls; });
        QCOMPARE(calls, 1);
        QVERIFY(content.renderHtml);
        QVERIFY(!content.changedByFilter);
        QCOMPARE(content.html, html.toString(QStringLiteral("span")));
    }

    void changedText()
    {
        const auto content = prepareChatMessageContent(QStringLiteral("hello"), formattedBody(), false,
            [](QString &body, QDomElement &) { body = QStringLiteral("translated"); });
        QCOMPARE(content.body, QStringLiteral("translated"));
        QVERIFY(!content.renderHtml);
        QVERIFY(content.changedByFilter);
    }

    void changedFormatting()
    {
        const auto content = prepareChatMessageContent(QStringLiteral("hello"), formattedBody(), true,
            [](QString &, QDomElement &element) {
                element.firstChildElement().setTagName(QStringLiteral("i"));
            });
        QVERIFY(content.renderHtml);
        QVERIFY(content.changedByFilter);
        QVERIFY(content.html.contains(QStringLiteral("<i>hello</i>")));
        QCOMPARE(content.body, QStringLiteral("hello"));
    }
};

QTEST_GUILESS_MAIN(ChatMessageContentTest)
#include "chatmessagecontenttest.moc"
