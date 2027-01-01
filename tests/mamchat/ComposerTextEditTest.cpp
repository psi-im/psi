// SPDX-License-Identifier: GPL-2.0-or-later
#include "widgets/ComposerTextEdit.h"

#include <QScrollBar>
#include <QVBoxLayout>
#include <QtTest>

class TestEditor : public ComposerTextEdit {
public:
    using ComposerTextEdit::setRecordButton;
    using ComposerTextEdit::setSendButton;

    int scrollBarShows = 0;

    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (object == verticalScrollBar() && event->type() == QEvent::Show)
            ++scrollBarShows;
        return ComposerTextEdit::eventFilter(object, event);
    }
};

class ComposerTextEditTest : public QObject {
    Q_OBJECT

    static bool centered(const QRect &rect, int height)
    {
        // An odd number of remaining pixels cannot be split evenly.
        return qAbs(2 * rect.top() + rect.height() - height) <= 1;
    }

private slots:
    void singleLine()
    {
        QWidget     window;
        QVBoxLayout layout(&window);
        TestEditor  edit;
        layout.addWidget(&edit);
        edit.setStyleSheet(edit.defaultStyleSheet());
        edit.setAutoResizeEnabled(true);
        QToolButton mic(&edit);
        edit.setRecordButton(&mic);
        window.resize(400, 200);
        window.show();
        edit.setFocus();

        for (int size : { 12, 15, 24, 17 }) {
            QFont font;
            font.setPixelSize(size);
            edit.setFont(font);
            QTRY_COMPARE(edit.height(), edit.sizeHint().height());
            const auto caret = edit.cursorRect().translated(edit.viewport()->pos());
            QVERIFY(centered(caret, edit.height()));
            QVERIFY(centered(mic.geometry(), edit.height()));
            QCOMPARE(edit.verticalScrollBar()->maximum(), 0);
            const int side = qRound(size * EmojiSupport::InlineScale);
            QCOMPARE(mic.iconSize(), QSize(side, side));
            QVERIFY(edit.rect().contains(mic.geometry()));
            QVERIFY(!edit.viewport()->geometry().intersects(mic.geometry()));
        }

        edit.setLayoutDirection(Qt::RightToLeft);
        QTRY_VERIFY(mic.geometry().right() < edit.viewport()->geometry().left());
        QVERIFY(edit.rect().contains(mic.geometry()));
    }

    void switchBetweenRecordingAndSending()
    {
        TestEditor edit;
        edit.setStyleSheet(edit.defaultStyleSheet());
        edit.setAutoResizeEnabled(true);
        QToolButton send(&edit);
        edit.setSendButton(&send);
        edit.resize(360, edit.sizeHint().height());
        edit.show();
        QTRY_VERIFY(send.isVisible());
        const int width = edit.viewport()->width();

        QToolButton mic(&edit);
        edit.setRecordButton(&mic);
        QVERIFY(mic.isVisible() && send.isHidden());
        QCOMPARE(edit.viewport()->width(), width);
        edit.insertPlainText(QStringLiteral(" "));
        QVERIFY(mic.isHidden() && send.isVisible());
        QCOMPARE(send.geometry(), mic.geometry());
        edit.undo();
        QVERIFY(mic.isVisible() && send.isHidden());
        edit.redo();
        QVERIFY(mic.isHidden() && send.isVisible());
        edit.clear();
        QVERIFY(mic.isVisible() && send.isHidden());
        edit.replaceDraft(QStringLiteral("prefilled"));
        QVERIFY(mic.isHidden() && send.isVisible());
        edit.undo();
        QVERIFY(mic.isVisible() && send.isHidden());

        // Typing while holding the microphone must not lose the release or send the draft.
        int sends = 0;
        connect(&send, &QToolButton::clicked, &edit, [&sends] { ++sends; });
        connect(&mic, &QToolButton::pressed, &edit, [&edit, &mic] {
            edit.insertPlainText(QStringLiteral("draft"));
            QVERIFY(mic.isVisible());
        });
        mic.click();
        QCOMPARE(sends, 0);
        QVERIFY(mic.isHidden() && send.isVisible());
        QCOMPARE(edit.viewport()->width(), width);
        send.click();
        QCOMPARE(sends, 1);
        edit.setRecordButton(nullptr);
        edit.clear();
        QVERIFY(send.isVisible());
        QCOMPARE(edit.viewport()->width(), width);
    }

    void scrollOnlyWhenConstrained()
    {
        QWidget     window;
        QVBoxLayout layout(&window);
        layout.addStretch();
        QWidget     proxy;
        QVBoxLayout inner(&proxy);
        layout.addWidget(&proxy);
        TestEditor edit;
        inner.addWidget(&edit);
        edit.setStyleSheet(edit.defaultStyleSheet());
        edit.setAutoResizeEnabled(true);
        QToolButton mic(&edit);
        edit.setRecordButton(&mic);
        edit.verticalScrollBar()->installEventFilter(&edit);
        window.resize(360, 480);
        window.show();
        edit.setFocus();
        QTRY_COMPARE(edit.height(), edit.sizeHint().height());
        const int oneLine = edit.height();
        const int micX    = mic.x();

        // Checking only the final visibility misses a show/hide during layout.
        for (int i = 0; i < 4; ++i) {
            const int previous = edit.height();
            edit.insertPlainText(QStringLiteral("Line\n"));
            QTRY_VERIFY(edit.height() > previous);
            QTRY_COMPARE(edit.height(), edit.sizeHint().height());
            QCOMPARE(edit.scrollBarShows, 0);
            QCOMPARE(mic.x(), micX);
        }

        const int fullHeight = window.height();
        window.resize(window.width(), window.minimumSizeHint().height());
        QTRY_VERIFY(edit.verticalScrollBar()->isVisible());
        QVERIFY(edit.verticalScrollBar()->maximum() > 0);
        QVERIFY(centered(mic.geometry(), edit.height()));
        window.resize(window.width(), fullHeight);
        QTRY_VERIFY(!edit.verticalScrollBar()->isVisible());
        QTRY_COMPARE(mic.x(), micX);
        const int shows = edit.scrollBarShows;
        edit.clear();
        QTRY_COMPARE(edit.height(), oneLine);
        edit.insertPlainText(QString(75, QLatin1Char('x')));
        QTRY_VERIFY(edit.height() > oneLine);
        QTRY_COMPARE(edit.height(), edit.sizeHint().height());
        QCOMPARE(edit.scrollBarShows, shows);

        edit.setAutoResizeEnabled(false);
        QCOMPARE(edit.verticalScrollBarPolicy(), Qt::ScrollBarAsNeeded);
    }

    void wrappingAndButtonToggle()
    {
        QWidget     window;
        QVBoxLayout layout(&window);
        TestEditor  edit;
        layout.addWidget(&edit);
        edit.setStyleSheet(edit.defaultStyleSheet());
        edit.setAutoResizeEnabled(true);
        window.resize(280, 400);
        window.show();
        QTRY_COMPARE(edit.height(), edit.sizeHint().height());
        const int oneLine   = edit.height();
        const int fullWidth = edit.viewport()->width();
        QVERIFY(centered(edit.cursorRect().translated(edit.viewport()->pos()), oneLine));

        edit.insertPlainText(QString(70, QLatin1Char('x')));
        QTRY_VERIFY(edit.height() > oneLine);
        QToolButton mic(&edit);
        edit.setRecordButton(&mic);
        mic.show();
        QTRY_COMPARE(edit.viewport()->width(), fullWidth - mic.width());
        QTRY_VERIFY(centered(mic.geometry(), edit.height()));
        mic.hide();
        edit.setRecordButton(nullptr);
        QTRY_COMPARE(edit.viewport()->width(), fullWidth);
        edit.undo();
        QVERIFY(edit.document()->isEmpty());
        QTRY_COMPARE(edit.height(), oneLine);
        edit.setAutoResizeEnabled(false);
        QCOMPARE(edit.maximumHeight(), QWIDGETSIZE_MAX);
    }
};

QTEST_MAIN(ComposerTextEditTest)
#include "ComposerTextEditTest.moc"
