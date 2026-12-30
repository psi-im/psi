#include "psirichtext.h"
#include "EmojiSupport.h"

#include <QTextCursor>
#include <QTextDocument>
#include <QtTest/QtTest>

class TestRichText : public QObject {
    Q_OBJECT
private:
    int countText(QTextDocument *doc, QString text)
    {
        int         result = 0;
        QTextCursor cursor(doc);
        cursor.movePosition(QTextCursor::Start, QTextCursor::MoveAnchor);

        forever
        {
            cursor = doc->find(text, cursor);
            if (cursor.isNull())
                break;

            result++;
        }

        return result;
    }

private slots:
    void testSetText()
    {
        QTextDocument doc;
        PsiRichText::setText(&doc, "Test <icon name=\"foo\" text=\"bar\">");
        QCOMPARE(countText(&doc, QString(QChar::ObjectReplacementCharacter)), 1);
    }

    void testSmileyToolTips()
    {
        QTextDocument doc;
        PsiRichText::setText(&doc,
                             "A <icon name=\"psi/smile\" text=\":-)\" type=\"smiley\"> "
                             "<icon text=\"🙂\" type=\"smiley\"> "
                             "<icon name=\"psi/star\" text=\"*\" type=\"symbol\">");
        QList<QString> tips;
        QTextCursor cursor(&doc);
        while (!(cursor = doc.find(QString(QChar::ObjectReplacementCharacter), cursor)).isNull())
            tips.append(cursor.charFormat().toolTip());

        QCOMPARE(tips.size(), 2);
        QCOMPARE(tips.at(0), QStringLiteral(":-)"));
        QVERIFY(tips.at(1).isEmpty());
        const auto smile = doc.find(QStringLiteral("🙂"));
        QVERIFY(!smile.isNull());
        QCOMPARE(smile.charFormat().toolTip(), EmojiSupport::description(QStringLiteral("🙂")));
        QVERIFY(!smile.charFormat().toolTip().isEmpty());
    }

    void testEmojiUseTextBaseline()
    {
        QTextDocument doc;
        QFont         font = doc.defaultFont();
        font.setPixelSize(16);
        doc.setDefaultFont(font);
        QTextCursor cursor(&doc), inserted;
        PsiRichText::appendText(&doc, cursor,
                                "<icon text=\"📩\" type=\"smiley\"> -&gt; <icon text=\"🚤\" type=\"smiley\"> "
                                "-&gt; <icon text=\"🚢\" type=\"smiley\"> -&gt; <icon text=\"🚜\" type=\"smiley\">",
                                true, {}, &inserted);
        const auto expected = QStringLiteral("📩 -> 🚤 -> 🚢 -> 🚜");
        QCOMPARE(doc.toPlainText(), expected);
        QCOMPARE(inserted.selectedText(), expected);
        QCOMPARE(cursor.position(), 0);
        PsiRichText::applyBaseFont(&doc, font);
        QCOMPARE(doc.find("->").charFormat().font().pixelSize(), 16);
        for (const auto &emoji : expected.split(QStringLiteral(" -> "))) {
            const auto format = doc.find(emoji).charFormat();
            QCOMPARE(format.objectType(), int(QTextFormat::NoObject));
            QCOMPARE(format.verticalAlignment(), QTextCharFormat::AlignNormal);
            QCOMPARE(format.font().pixelSize(), 21);
            QCOMPARE(format.toolTip(), EmojiSupport::description(emoji));
        }
        font.setPixelSize(20);
        PsiRichText::applyBaseFont(&doc, font);
        PsiRichText::applyBaseFont(&doc, font);
        QCOMPARE(doc.find("->").charFormat().font().pixelSize(), 20);
        QCOMPARE(doc.find(QStringLiteral("🚢")).charFormat().font().pixelSize(), 26);
    }

    void testEmojiFragmentPreservesLinkAndFollowingIcon()
    {
        QTextDocument doc;
        QTextCursor cursor(&doc), inserted;
        cursor.insertText("AB");
        cursor.setPosition(1);
        PsiRichText::insertTextFragment(&doc, cursor,
                                        "<a href=\"https://example.org/\"><icon text=\"👩🏽‍💻🙂\" type=\"smiley\"></a>"
                                        "<icon name=\"psi/smile\" text=\":-)\" type=\"smiley\">", {}, &inserted);
        QCOMPARE(inserted.selectedText(), QStringLiteral("👩🏽‍💻🙂\uFFFC"));
        QCOMPARE(PsiRichText::convertToPlainText(&doc), QStringLiteral("A👩🏽‍💻🙂:-)B"));
        QCOMPARE(doc.find(QStringLiteral("👩🏽‍💻")).charFormat().anchorHref(), QStringLiteral("https://example.org/"));
        QCOMPARE(doc.find(QString(QChar::ObjectReplacementCharacter)).charFormat().toolTip(), QStringLiteral(":-)"));
    }

    void testInsertedRange()
    {
        QTextDocument doc;
        QTextCursor   cursor(&doc);
        QTextCursor   inserted;

        PsiRichText::appendText(&doc, cursor, "<b>first</b>", true, {}, &inserted);
        QCOMPARE(inserted.selectedText(), QString("first"));

        QTextCursor continuation(&doc);
        continuation.setPosition(inserted.selectionEnd());
        PsiRichText::insertTextFragment(&doc, continuation, " second", {}, &inserted);
        QCOMPARE(inserted.selectedText(), QString("second"));
        QCOMPARE(doc.toPlainText(), QString("firstsecond"));
    }

    void testAutoForeground()
    {
        QTextDocument doc;
        QTextCursor   cursor(&doc);
        QTextCursor   inserted;
        const QColor  initial(Qt::red);
        const QColor  updated(Qt::blue);

        PsiRichText::appendText(&doc, cursor, "<span style=\"color:#ff0000\">colored</span> plain", true, {},
                                &inserted);
        PsiRichText::markAutoForeground(inserted, initial, 42, QString("data"));
        PsiRichText::recolorAutoForegrounds(&doc, [updated](int kind, const QVariant &data) {
            return kind == 42 && data.toString() == "data" ? updated : QColor();
        });

        QTextCursor colored = doc.find("colored");
        QTextCursor plain   = doc.find("plain");
        QCOMPARE(colored.charFormat().foreground().color(), updated);
        QVERIFY(plain.charFormat().foreground().style() == Qt::NoBrush);
    }

    void testAutoForegroundDoesNotLeakIntoNextFragment()
    {
        QTextDocument doc;
        QTextCursor   cursor(&doc);
        QTextCursor   prefix;
        QTextCursor   body;

        PsiRichText::appendText(&doc, cursor, "<span style=\"color:#ff0000\">prefix</span>", true, {}, &prefix);
        PsiRichText::markAutoForeground(prefix, QColor(Qt::red), 42);

        cursor.setPosition(prefix.selectionEnd());
        cursor.insertText(" ");
        PsiRichText::insertTextFragment(&doc, cursor, "<span style=\"color:#0000ff\">body</span>", {}, &body);

        QTextCursor prefixText = doc.find("prefix");
        QTextCursor bodyText   = doc.find("body");
        QVERIFY(prefixText.charFormat().hasProperty(PsiRichText::AutoColorKind));
        QVERIFY(!bodyText.charFormat().hasProperty(PsiRichText::AutoColorKind));
    }

    void testParserFormatsAfterImage()
    {
        QTextDocument           doc;
        QTextCursor             cursor(&doc);
        PsiRichText::ParsersMap parsers { { "marker", [](const QStringView &, int) {
                                               return PsiRichText::ParserRet { PsiRichText::markerFormat("test"),
                                                                               QString() };
                                           } } };

        PsiRichText::appendText(&doc, cursor, "<img src=\"icon:test\" /><marker>", true, parsers);
        QTextCursor marker = PsiRichText::findMarker(QTextCursor(&doc), "test");
        QVERIFY(!marker.isNull());
    }
};

QTEST_MAIN(TestRichText)
#include "main.moc"
