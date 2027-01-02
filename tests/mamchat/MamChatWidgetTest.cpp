/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "widgets/MamChatWidget.h"
#include "applicationinfo.h"
#include "mucjoinhistory.h"
#include "widgets/KeyTreeWidget.h"
#include "desktopcolorpalette.h"
#include "filesharingmanager.h"
#include "mediadownloadpolicy.h"
#include "messagestyling.h"
#include "qiteaudio.h"
#include "qiteanimation.h"
#include <QImageReader>
#include "qitevideo.h"
#include "widgets/ChatMessageBody.h"
#include "widgets/ChatMessageText.h"
#include "widgets/ImageGridLayout.h"
#include "widgets/EmojiSupport.h"
#include "widgets/EditorSelectionCopy.h"
#include "widgets/CodeBlockWidget.h"
#include "widgets/LinkButton.h"
#include "widgets/MediaViewer.h"
#include "widgets/MessagePreview.h"
#include "widgets/NativeChatThemeRegistry.h"
#include "widgets/nativechat/themes/BuiltinThemes.h"
#include "widgets/OverlayScrollBarManager.h"
#include "widgets/psirichtext.h"
#include "widgets/ChatInteraction.h"
#include "widgets/urlobject.h"
#include <QContextMenuEvent>
#include <QHelpEvent>
#include <QCursor>
#include <QTextBrowser>
#include <QVBoxLayout>

#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QBuffer>
#include <QAction>
#include <QCheckBox>
#include <QClipboard>
#include <QFile>
#include <QFrame>
#include <QGraphicsOpacityEffect>
#include <QLabel>
#include <QLayout>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QCheckBox>
#include <QMouseEvent>
#include <QPushButton>
#include <QPlainTextEdit>
#include <QPointer>
#include <QToolButton>
#include <QScopeGuard>
#include <QScreen>
#include <QScrollBar>
#include <QSignalSpy>
#include <QTextBlock>
#include <QTextFragment>
#include <QTextOption>
#include <QTextObjectInterface>
#include <QDesktopServices>
#include <QScopedValueRollback>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrlQuery>
#include <QWheelEvent>
#include <QWindow>
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <QEnterEvent>
#endif
#include <QtTest/QtTest>
#include <QtMath>
#include <cmath>
#include <memory>
#include <tuple>

static QString sharingTempDir;
QString ApplicationInfo::fileSharingTempDir() { return sharingTempDir; }

namespace {
NativeChatTheme testRendererTheme(NativeChatTheme theme, const NativeChatMessageRenderer *renderer)
{
    // The fixture owns this stack renderer and outlives its MamChatWidget.
    theme.setRenderer(std::shared_ptr<const NativeChatMessageRenderer>(
        renderer, [](const NativeChatMessageRenderer *) {}));
    return theme;
}
void enterWidget(QWidget *widget)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    const QPointF local(1, 1);
    QEnterEvent enter(local, local, widget->mapToGlobal(QPoint(1, 1)));
#else
    QEvent enter(QEvent::Enter);
#endif
    QApplication::sendEvent(widget, &enter);
}

MessageView message(const QString &id, const QString &body, int seconds = 0, bool local = false)
{
    MessageView view(MessageView::Message);
    view.setMessageId(id);
    view.setPlainText(body);
    view.setNick(local ? QStringLiteral("Me") : QStringLiteral("Peer"));
    view.setLocal(local);
    view.setDateTime(QDateTime::fromString(QStringLiteral("2026-10-18T10:00:00Z"),
                                           Qt::ISODate).addSecs(seconds));
    return view;
}

// Whether a right click shows the message's own menu, rather than that of the view.
bool opensMessageMenu(MamChatWidget &chat, QWidget *over)
{
    // A view's own menu blocks in exec(): do not let a regression hang the test.
    QTimer::singleShot(100, &chat, [] {
        if (auto *popup = QApplication::activePopupWidget())
            popup->close();
    });
    QContextMenuEvent event(QContextMenuEvent::Mouse, QPoint(3, 3), over->mapToGlobal(QPoint(3, 3)));
    QApplication::sendEvent(over, &event);
    std::unique_ptr<QMenu> menu(chat.findChild<QMenu *>(QStringLiteral("mamMessageContextMenu")));
    return menu != nullptr;
}

// QTest::mouseMove() only moves the cursor on Qt 5, without the held button.
void dragWidget(QWidget *widget, const QPoint &from, const QPoint &to)
{
    QTest::mousePress(widget, Qt::LeftButton, Qt::NoModifier, from);
    QMouseEvent move(QEvent::MouseMove, QPointF(to), QPointF(widget->mapToGlobal(to)), Qt::NoButton, Qt::LeftButton,
                     Qt::NoModifier);
    QApplication::sendEvent(widget, &move);
    QTest::mouseRelease(widget, Qt::LeftButton, Qt::NoModifier, to);
}

QString proseAroundFencedCode(const QString &language, const QStringList &sourceLines)
{
    return MessageStyling::toHtml(
        QStringLiteral("Before the example<br>") + QString(3, QChar(0x60)) + language + QStringLiteral("<br>")
        + sourceLines.join(QStringLiteral("<br>")) + QStringLiteral("<br>") + QString(3, QChar(0x60))
        + QStringLiteral("<br>After the example"));
}
}

// A plugin-style renderer: its own frame, the body above the nickname, no
// timestamp and no avatar.
class FramedRenderer final : public NativeChatMessageRenderer {
public:
    mutable int restyled = 0;

    NativeChatPartOptions partOptions(const NativeChatMessageInfo &) const override
    {
        NativeChatPartOptions options;
        options.avatarSize   = 24;
        options.timeFormat   = QStringLiteral("HH:mm");
        options.authorSuffix = QStringLiteral(" says");
        options.boldAuthor   = false;
        return options;
    }

    void arrange(NativeChatMessageCanvas &canvas, const NativeChatMessageInfo &info) const override
    {
        auto *outer = new QVBoxLayout(canvas.row());
        outer->setContentsMargins(4, 4, 4, 4);
        if (auto *selection = canvas.take(NativeChatMessageCanvas::Selection))
            outer->addWidget(selection);
        auto *frame = new QFrame(canvas.row());
        frame->setObjectName(QStringLiteral("pluginFrame"));
        frame->setMaximumWidth(260);
        auto *column = new QVBoxLayout(frame);
        column->addWidget(canvas.take(NativeChatMessageCanvas::Body));
        if (auto *author = canvas.take(NativeChatMessageCanvas::Author))
            column->addWidget(author);
        outer->addWidget(frame, 0, Qt::AlignLeft);
        canvas.setActionAnchor(frame);
        if (info.local)
            canvas.setBodyTextColor(QColor(200, 0, 0));
    }

    void restyle(QWidget *row, const NativeChatMessageInfo &) const override
    {
        ++restyled;
        row->setProperty("restyled", restyled);
    }
};

class LocalFileReceiver final : public QObject {
    Q_OBJECT
public:
    QUrl opened;
    Q_INVOKABLE void record(const QUrl &url) { opened = url; }
};

class MamChatWidgetTest final : public QObject {
    Q_OBJECT
private slots:
    void deviceIdsSortNumericallyAfterRefresh()
    {
        KeyTreeWidget keys;
        keys.setHeaderLabels({ QStringLiteral("Device"), QStringLiteral("Device ID") });
        keys.setSortingEnabled(true);
        const auto populate = [&keys] {
            keys.clear();
            for (quint32 id : { 10u, 2147483647u, 2u, 100u })
                new DeviceKeyItem(&keys, id);
        };
        populate();
        keys.sortByColumn(1, Qt::AscendingOrder);
        QCOMPARE(keys.topLevelItem(0)->text(1), QStringLiteral("2"));
        QCOMPARE(keys.topLevelItem(1)->text(1), QStringLiteral("10"));
        keys.sortByColumn(1, Qt::DescendingOrder);
        populate();
        QTRY_COMPARE(keys.topLevelItem(0)->text(1), QStringLiteral("2147483647"));
        QCOMPARE(keys.topLevelItem(1)->text(1), QStringLiteral("100"));
    }

    void keyTableColumnsRemainResizableAfterRefresh()
    {
        KeyTreeWidget keys;
        keys.setHeaderLabels({ QStringLiteral("Device"), QStringLiteral("Fingerprint") });
        keys.resize(320, 200);
        keys.show();
        keys.fitInitialColumns(); // An empty initial snapshot must not consume the fit.
        const QString fingerprint = QStringLiteral("01234567 ").repeated(8);
        new QTreeWidgetItem(&keys, { QStringLiteral("Phone"), fingerprint });
        keys.fitInitialColumns();
        auto *header = keys.header();
        QTRY_VERIFY(keys.horizontalScrollBar()->maximum() > 0);
        QVERIFY(!header->stretchLastSection());
        for (int column = 0; column < keys.columnCount(); ++column)
            QCOMPARE(header->sectionResizeMode(column), QHeaderView::Interactive);
        QVERIFY(keys.columnWidth(1) >= keys.fontMetrics().horizontalAdvance(fingerprint));

        const int before = keys.columnWidth(0);
        const QPoint handle(header->sectionViewportPosition(0) + before - 1, header->height() / 2);
        dragWidget(header->viewport(), handle, handle + QPoint(30, 0));
        QTRY_VERIFY(keys.columnWidth(0) > before);
        const int manual = keys.columnWidth(0);
        const int last = keys.columnWidth(1);
        keys.clear();
        new QTreeWidgetItem(&keys, { QStringLiteral("Another longer device name"), fingerprint });
        keys.fitInitialColumns();
        QCOMPARE(keys.columnWidth(0), manual);
        QCOMPARE(keys.columnWidth(1), last);
        header->resizeSection(1, last + 40);
        QCOMPARE(keys.columnWidth(1), last + 40);
    }

    void rttDraftsFollowChronologicalHistory()
    {
        for (bool overflow : { false, true }) {
            MamChatWidget chat;
            chat.resize(800, 400);
            chat.setTheme(NativeChatThemes::instance()->theme(QStringLiteral("bubble")));
            chat.show();
            const int history = overflow ? 20 : 1;
            for (int i = 0; i < history; ++i)
                chat.appendMessage(message(QStringLiteral("old-%1").arg(i), QStringLiteral("Earlier message"), i));
            const MamChatWidget::LiveDraft remote { QStringLiteral("peer@example.test/client"), QStringLiteral("Peer"),
                                                   QStringLiteral("Remote draft"), false, true };
            const MamChatWidget::LiveDraft local { QStringLiteral("local"), QStringLiteral("Me"),
                                                  QStringLiteral("My draft"), true, true };
            chat.setLiveDrafts({ local });
            QTRY_VERIFY(chat.itemWidget(history));
            chat.setLiveDrafts({ remote, local });
            QTRY_VERIFY(chat.itemWidget(history) && chat.itemWidget(history + 1));
            QTRY_VERIFY(chat.isAtEnd());
            QCOMPARE(chat.itemWidget(history)->findChild<ChatMessageText *>(QStringLiteral("mamRttBody"))->toPlainText(),
                     remote.text);
            chat.appendMessage(message(QStringLiteral("own-final"), local.text, 30, true));
            chat.setLiveDrafts({ remote });
            QTRY_VERIFY(chat.itemWidget(history + 1) && chat.itemWidget(history + 1)->property("rttDraft").toBool());
            QTRY_VERIFY(chat.itemWidget(history) && !chat.itemWidget(history)->property("rttDraft").toBool());
            QCOMPARE(chat.itemCount(), history + 2);

            chat.appendMessage(message(QStringLiteral("peer-final"), remote.text, 31));
            chat.setLiveDrafts({});
            chat.appendMessage(message(QStringLiteral("next-final"), QStringLiteral("Next message"), 32));
            QTRY_VERIFY(chat.itemWidget(history + 1) && !chat.itemWidget(history + 1)->property("rttDraft").toBool());
            QCOMPARE(chat.itemCount(), history + 3);
            QCOMPARE(chat.historySource().rows().at(history).message.messageId(), QStringLiteral("own-final"));
            QCOMPARE(chat.historySource().rows().at(history + 1).message.messageId(), QStringLiteral("peer-final"));
            QCOMPARE(chat.historySource().rows().at(history + 2).message.messageId(), QStringLiteral("next-final"));
            QVERIFY(chat.findText(remote.text));
        }
    }

    void rttDraftBubblesStayTransientAndSurviveHistoryChanges()
    {
        MamChatWidget chat;
        chat.resize(800, 500);
        chat.setTheme(NativeChatThemes::instance()->theme(QStringLiteral("bubble")));
        chat.show();
        QList<MamChatWidget::LiveDraft> drafts {
            { QStringLiteral("remote"), QStringLiteral("Peer"), QStringLiteral("A😀B <>&"), false, true },
            { QStringLiteral("local"), QStringLiteral("Me"), QStringLiteral("My draft"), true, true }
        };
        chat.setLiveDrafts(drafts);
        QCOMPARE(chat.messageCount(), 0);
        QCOMPARE(chat.historySource().knownCount(), 0);
        QCOMPARE(chat.itemCount(), 2);
        QTRY_VERIFY(chat.itemWidget(0) && chat.itemWidget(1));
        QPointer<QWidget> incoming = chat.itemWidget(0);
        QPointer<QWidget> own = chat.itemWidget(1);
        QCOMPARE(incoming->findChild<QWidget *>(QStringLiteral("mamBubble"))->property("tailSide").toString(), QStringLiteral("left"));
        QCOMPARE(own->findChild<QWidget *>(QStringLiteral("mamBubble"))->property("tailSide").toString(), QStringLiteral("right"));
        QCOMPARE(incoming->findChild<ChatMessageText *>(QStringLiteral("mamRttBody"))->toPlainText(), drafts[0].text);
        QVERIFY(!chat.findText(QStringLiteral("My draft")));
        QCOMPARE(chat.unreadIncomingCount(), 0);
        drafts[0].text = QStringLiteral("AB"); drafts[0].synchronized = false;
        chat.setLiveDrafts(drafts);
        QCOMPARE(chat.itemWidget(0), incoming.data());
        QCOMPARE(chat.itemWidget(1), own.data());
        QCOMPARE(incoming->findChild<ChatMessageText *>(QStringLiteral("mamRttBody"))->toPlainText(), QStringLiteral("AB"));
        QVERIFY(incoming->findChild<QLabel *>(QStringLiteral("mamRttState"))->toolTip().contains(QStringLiteral("refresh")));
        chat.appendMessage(message(QStringLiteral("final-other"), QStringLiteral("An unrelated final message")));
        QCOMPARE(chat.messageCount(), 1);
        QCOMPARE(chat.itemCount(), 3);
        QTRY_COMPARE(chat.itemWidget(1), incoming.data());
        QTRY_COMPARE(chat.itemWidget(2), own.data());
        chat.prependArchivePage({ qMakePair(QStringLiteral("older"), message(QStringLiteral("older-id"), QStringLiteral("Older message"), -10)) });
        QCOMPARE(chat.messageCount(), 2);
        QCOMPARE(chat.itemCount(), 4);
        QTRY_COMPARE(chat.itemWidget(2), incoming.data());
        QTRY_COMPARE(chat.itemWidget(3), own.data());
        drafts.removeFirst(); chat.setLiveDrafts(drafts);
        chat.appendMessage(message(QStringLiteral("remote-final"), QStringLiteral("AB")));
        QCOMPARE(chat.messageCount(), 3);
        QCOMPARE(chat.itemCount(), 4); // Three final rows and one local draft.
        chat.setLiveDrafts({});
        QCOMPARE(chat.itemCount(), chat.messageCount());
        QCOMPARE(chat.historySource().knownCount(), 3);
        chat.clearMessages();
        QCOMPARE(chat.itemCount(), 0);
    }

    void xep0393StyledTextSurvivesBubbleFontAndQuotes()
    {
        ChatMessageText body;
        body.setFont(QFont(QStringLiteral("Sans Serif"), 12));
        body.setRichText(MessageStyling::toHtml(
            QStringLiteral("*strong* _emphasis_ ~deleted~ ") + QChar(0x60)
            + QStringLiteral("literal") + QChar(0x60)));
        auto *doc = body.document();
        QVERIFY(doc->find(QStringLiteral("strong")).charFormat().fontWeight() >= QFont::Bold);
        QVERIFY(doc->find(QStringLiteral("emphasis")).charFormat().fontItalic());
        QVERIFY(doc->find(QStringLiteral("deleted")).charFormat().fontStrikeOut());
        const auto codeFont = doc->find(QStringLiteral("literal")).charFormat().font();
        QVERIFY(codeFont.styleHint() == QFont::Monospace
                || codeFont.family().contains(QLatin1String("mono"), Qt::CaseInsensitive)
                || codeFont.fixedPitch());

        // Bubble themes (and theme switches) reapply their chat font. Code
        // remains monospace, while the rest inherits the new family and size.
        QFont bigger(QStringLiteral("Serif"));
        bigger.setPixelSize(22);
        body.setFont(bigger);
        const auto codeAfter = doc->find(QStringLiteral("literal")).charFormat().font();
        QVERIFY(codeAfter.styleHint() == QFont::Monospace
                || codeAfter.family().contains(QLatin1String("mono"), Qt::CaseInsensitive)
                || codeAfter.fixedPitch());
        QVERIFY(doc->find(QStringLiteral("strong")).charFormat().fontWeight() >= QFont::Bold);
        QVERIFY(doc->find(QStringLiteral("emphasis")).charFormat().fontItalic());

        ChatMessageText noStyling;
        noStyling.setQuoteStylingEnabled(false);
        noStyling.setRichText(QStringLiteral("&gt; literal quote"));
        QCOMPARE(noStyling.document()->toPlainText(), QStringLiteral("> literal quote"));
        ChatMessageText quoted;
        quoted.setRichText(QStringLiteral("&gt; actual quote"));
        QCOMPARE(quoted.document()->toPlainText(), QStringLiteral("actual quote"));
        QVERIFY(quoted.isQuotedBlock(quoted.document()->begin()));
    }

    void xep0393CodeHighlightKeepsContiguousDocumentSelection()
    {
        ChatMessageText body;
        const QString original = QStringLiteral("before\\n```cpp\\nint number = 42;\\n```\\nafter")
                                     .replace(QStringLiteral("\\n"), QStringLiteral("\n"));
        body.setRichText(MessageStyling::toHtml(
            original.toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>"))));
        QTextDocument *doc = body.document();
        QCOMPARE(body.toPlainText(), original);
        const auto code = doc->find(QStringLiteral("int number"));
        QVERIFY(!code.isNull());
        const auto format = code.charFormat();
        QVERIFY(format.fontFixedPitch() || PsiRichText::isMonospace(format));
        QCOMPARE(format.background().color(), QColor(39, 40, 34));
        // QSourceHighlite Monokai highlights C++ keywords but leaves the
        // content in the original document, not in a separate text widget.
        const auto keyword = doc->find(QStringLiteral("int"));
        QVERIFY(!keyword.isNull());
        QCOMPARE(keyword.charFormat().foreground().color(), QColor(102, 217, 239));
        QTextCursor selected(doc);
        selected.setPosition(0);
        selected.setPosition(doc->characterCount() - 1, QTextCursor::KeepAnchor);
        QString copied = selected.selectedText();
        copied.replace(QChar::ParagraphSeparator, QLatin1Char('\n'));
        copied.replace(QChar::LineSeparator, QLatin1Char('\n'));
        QCOMPARE(copied, original);
        body.setTextCursor(selected);
        QCOMPARE(body.textCursor().selectedText(), selected.selectedText());
    }

    void codeBlockWidgetBoundsScrollsCopiesAndAcceptsPluginActions()
    {
        CodeBlockWidget block;
        const QString longLine(280, QLatin1Char('x'));
        QStringList lines;
        for (int i = 0; i < 100; ++i)
            lines.append(i == 0 ? longLine : QStringLiteral("int value = %1;").arg(i));
        const QString code = lines.join(QLatin1Char('\n'));
        block.setCode(code, QStringLiteral("cpp"));
        QVERIFY(block.naturalWidth() >= 400);
        const QSize hint = block.sizeHint();
        // The editor is bounded to 25 lines, without truncating its contents.
        QVERIFY(hint.height() < block.editor()->fontMetrics().lineSpacing() * 30 + 100);
        QCOMPARE(block.editor()->document()->blockCount(), 100);
        block.resize(360, hint.height());
        block.show();
        QTRY_VERIFY(block.editor()->horizontalScrollBar()->maximum() > 0);
        QTRY_VERIFY(block.editor()->verticalScrollBar()->maximum() > 0);
        block.copyAction()->trigger();
        QCOMPARE(QApplication::clipboard()->text(), code);

        QAction formatAction(QStringLiteral("Format"), &block);
        int invoked = 0;
        connect(&formatAction, &QAction::triggered, &block, [&invoked] { ++invoked; });
        block.addCodeAction(&formatAction);
        formatAction.trigger();
        QCOMPARE(invoked, 1);
        block.removeCodeAction(&formatAction);
        block.setCode(QStringLiteral("x"), QStringLiteral("cpp"));
        QVERIFY(block.sizeHint().height() < hint.height());
    }

    void codeBlockWordWrapTogglesWithoutChangingSource_data()
    {
        QTest::addColumn<bool>("expanded");
        QTest::newRow("embedded") << false;
        QTest::newRow("expanded") << true;
    }

    void codeBlockWordWrapTogglesWithoutChangingSource()
    {
        QFETCH(bool, expanded);
        CodeBlockWidget embedded;
        const QString source = QString(800, QLatin1Char('x')) + QStringLiteral("\nint answer = 42;").repeated(50);
        embedded.setCode(source, QStringLiteral("cpp"));
        std::unique_ptr<CodeBlockWidget> viewer;
        if (expanded) {
            embedded.openWindowAction()->trigger();
            for (auto *window : QApplication::topLevelWidgets())
                if (window->objectName() == QLatin1String("mamCodeBlockViewer"))
                    viewer.reset(qobject_cast<CodeBlockWidget *>(window));
            QVERIFY(viewer);
        }
        CodeBlockWidget &block = expanded ? *viewer : embedded;
        block.resize(350, expanded ? 260 : block.sizeHint().height());
        block.show();
        auto *horizontal = block.editor()->horizontalScrollBar();
        auto *vertical = block.editor()->verticalScrollBar();
        auto *overlay = block.editor()->findChild<QScrollBar *>("mattermostOverlayHorizontalScrollBar");
        auto *verticalOverlay = block.editor()->findChild<QScrollBar *>("mattermostOverlayVerticalScrollBar");
        QVERIFY(overlay && verticalOverlay);
        QTRY_VERIFY(horizontal->maximum() > 0);
        QTRY_VERIFY(vertical->maximum() > 0);
        QVERIFY(!horizontal->isVisible());
        QVERIFY(!vertical->isVisible());
        QTRY_VERIFY(overlay->isVisible());
        QTRY_VERIFY(verticalOverlay->isVisible());
        QVERIFY(block.wrapAction()->isCheckable());
        QVERIFY(!block.wrapAction()->isChecked());

        for (int cycle = 0; cycle < 3; ++cycle) {
            block.wrapAction()->setChecked(true);
            QCOMPARE(block.editor()->wordWrapMode(), QTextOption::WrapAtWordBoundaryOrAnywhere);
            QCOMPARE(block.editor()->horizontalScrollBarPolicy(), Qt::ScrollBarAlwaysOff);
            QTRY_VERIFY(!overlay->isVisible());
            QVERIFY(!horizontal->isVisible());
            QVERIFY(!vertical->isVisible());
            QVERIFY(verticalOverlay->isVisible());
            QCOMPARE(block.code(), source);
            QCOMPARE(block.displayedCode(), source);
            // The embedded visual lines remain bounded by the same 25-line cap.
            if (!expanded)
                QVERIFY(block.sizeHint().height() <= block.editor()->fontMetrics().lineSpacing() * 25 + 80);

            block.resize(350 + 40 * cycle, block.height());
            block.wrapAction()->setChecked(false);
            QCOMPARE(block.editor()->wordWrapMode(), QTextOption::NoWrap);
            QCOMPARE(block.editor()->horizontalScrollBarPolicy(), Qt::ScrollBarAlwaysOff);
            QTRY_VERIFY(horizontal->maximum() > 0);
            QTRY_VERIFY(overlay->isVisible());
            // Only the overlay may be visible: the original bars remain the
            // hidden scroll model, including after wrapping is turned off.
            QVERIFY(!horizontal->isVisible());
            QVERIFY(!vertical->isVisible());
            QVERIFY(verticalOverlay->isVisible());
            QCOMPARE(block.editor()->horizontalScrollBar(), horizontal);
            QCOMPARE(block.editor()->verticalScrollBar(), vertical);
            overlay->triggerAction(QAbstractSlider::SliderToMaximum);
            QCOMPARE(horizontal->value(), horizontal->maximum());
            overlay->triggerAction(QAbstractSlider::SliderToMinimum);
            QCOMPARE(horizontal->value(), 0);
        }

        block.copyAction()->trigger();
        QCOMPARE(QApplication::clipboard()->text(), source);
    }

    void codeBlockScrollbarsContrastWithDarkSurface()
    {
        QWidget window;
        QPalette inherited = window.palette();
        inherited.setColor(QPalette::Window, Qt::white);
        inherited.setColor(QPalette::Base, Qt::white);
        window.setPalette(inherited);
        auto *column = new QVBoxLayout(&window);
        auto *block = new CodeBlockWidget(&window);
        column->addWidget(block);
        // Empty lines keep text out of the scrollbar strips so rendering a
        // dark thumb on the dark code surface cannot pass as highlighted text.
        block->setCode(QString(800, QLatin1Char('x')) + QString(70, QLatin1Char('\n')));
        window.resize(380, block->sizeHint().height() + 30);
        window.show();
        auto *horizontal = block->editor()->findChild<QScrollBar *>("mattermostOverlayHorizontalScrollBar");
        auto *vertical = block->editor()->findChild<QScrollBar *>("mattermostOverlayVerticalScrollBar");
        QVERIFY(horizontal && vertical);
        QTRY_VERIFY(horizontal->isVisible());
        QTRY_VERIFY(vertical->isVisible());

        const auto hasVisibleThumb = [&window](QScrollBar *bar) {
            const QImage rendered = window.grab().toImage();
            const qreal ratio = rendered.devicePixelRatio();
            const QPoint origin = bar->mapTo(&window, QPoint());
            int brightPixels = 0;
            for (int y = 0; y < bar->height(); ++y)
                for (int x = 0; x < bar->width(); ++x)
                    if (rendered.pixelColor(qRound((origin.x() + x) * ratio),
                                            qRound((origin.y() + y) * ratio)).lightnessF() > 0.5)
                        ++brightPixels;
            return brightPixels >= 20;
        };

        // The code surface stays dark across parent theme and focus changes.
        // Both overlay thumbs must already contrast on the initial show.
        for (const QColor surface : { QColor(Qt::white), QColor(24, 24, 24) }) {
            inherited.setColor(QPalette::Window, surface);
            inherited.setColor(QPalette::Base, surface);
            window.setPalette(inherited);
            for (bool active : { true, false }) {
                QApplication::setActiveWindow(active ? &window : nullptr);
                for (auto *bar : { horizontal, vertical }) {
                    auto *opacity = qobject_cast<QGraphicsOpacityEffect *>(bar->graphicsEffect());
                    QVERIFY(opacity);
                    bar->triggerAction(QAbstractSlider::SliderToMaximum);
                    bar->triggerAction(QAbstractSlider::SliderToMinimum);
                    QTRY_VERIFY(opacity->opacity() > 0.95);
                    QVERIFY2(hasVisibleThumb(bar), "Overlay thumb must contrast with the dark code surface");
                }
            }
        }
    }

    void codeBlockLanguageMenuRehighlightsWithoutChangingReceivedText()
    {
        CodeBlockWidget block;
        block.setCode(QStringLiteral("int answer = 42;"), QString());
        block.resize(320, block.sizeHint().height());
        block.show();
        QCOMPARE(block.sourceLanguage(), QString());
        QCOMPARE(block.language(), QString());
        QCOMPARE(block.editor()->toPlainText(), QStringLiteral("int answer = 42;"));
        QVERIFY(!block.languageSelector()->text().contains(QString(3, QChar(0x60))));
        const auto menu = block.languageSelector()->menu();
        QVERIFY(menu);
        QAction *cpp = nullptr;
        for (QAction *option : menu->actions()) {
            if (option->data().toString() == QLatin1String("cpp"))
                cpp = option;
        }
        QVERIFY(cpp);
        cpp->trigger();
        QCOMPARE(block.language(), QStringLiteral("cpp"));
        QCOMPARE(block.sourceLanguage(), QString());
        QCOMPARE(block.code(), QStringLiteral("int answer = 42;"));
        QVERIFY(block.languageSelector()->text().contains(QStringLiteral("C++")));
        const auto colored = block.editor()->document()->find(QStringLiteral("int"));
        QVERIFY(!colored.isNull());
        // Switching the language does not replace the received text.
        QCOMPARE(block.editor()->toPlainText(), block.code());
        QVERIFY(block.formatAction() && !block.formatAction()->isEnabled());
    }

    void codeBlockControlsOverlayFirstLine()
    {
        CodeBlockWidget block;
        block.setCode(QStringLiteral("x"));
        block.show();
        QToolButton *copy = nullptr;
        for (auto *button : block.findChildren<QToolButton *>())
            if (button->defaultAction() == block.copyAction())
                copy = button;
        QVERIFY(copy);
        auto *header = block.findChild<QWidget *>(QStringLiteral("mamCodeBlockHeader"));
        QVERIFY(header);
        QEvent leave(QEvent::Leave);
        for (int width : { 360, 120 }) {
            QApplication::sendEvent(header, &leave);
            block.resize(width, block.sizeHint().height());
            QCoreApplication::processEvents();
            QVERIFY(copy->isVisible());
            for (auto *button : block.findChildren<QToolButton *>(QStringLiteral("mamCodeBlockAction")))
                QCOMPARE(button->isVisible(), button == copy);
            QVERIFY(!block.languageSelector()->isVisible());
            const auto position = copy->mapTo(&block, QPoint());
            QCOMPARE(position.x() + copy->width(), width);
            const auto firstLine = block.editor()->mapTo(&block, QPoint());
            QVERIFY(firstLine.y() < position.y() + copy->height());
            const auto hint = block.sizeHint();

            enterWidget(&block);
            enterWidget(block.editor()->viewport());
            QVERIFY(!block.languageSelector()->isVisible());
            enterWidget(header);
            QVERIFY(!block.languageSelector()->isVisible());
            enterWidget(copy);
            QTRY_VERIFY(block.languageSelector()->isVisible());
            QCoreApplication::processEvents();
            QCOMPARE(block.width(), width);
            QCOMPARE(block.sizeHint(), hint);
            QCOMPARE(block.editor()->mapTo(&block, QPoint()), firstLine);
            QCOMPARE(copy->mapTo(&block, QPoint()), position);
            QVERIFY(block.languageSelector()->mapTo(&block, QPoint()).x() < position.x());

            QApplication::sendEvent(copy, &leave);
            enterWidget(block.languageSelector());
            QVERIFY(block.languageSelector()->isVisible());
            QApplication::sendEvent(header, &leave);
            QVERIFY(!block.languageSelector()->isVisible());
            QVERIFY(copy->isVisible());
        }
    }

    void codeBlockPrettyJsonAndXmlAreReversible()
    {
        CodeBlockWidget block;
        const QString json = QStringLiteral("{\"a\":1,\"b\":[1,2]}");
        block.setCode(json, QStringLiteral("json"));
        QVERIFY(block.formatAction()->isEnabled());
        block.formatAction()->trigger();
        QVERIFY(block.displayedCode().contains(QStringLiteral("\n  \"a\": 1")));
        QCOMPARE(block.code(), json);
        block.copyAction()->trigger();
        QCOMPARE(QApplication::clipboard()->text(), block.displayedCode());
        block.formatAction()->trigger();
        QCOMPARE(block.displayedCode(), json);

        const QString xml = QStringLiteral("<root><item id=\"x\">ok</item></root>");
        block.setCode(xml, QStringLiteral("xml"));
        QVERIFY(block.formatAction()->isEnabled());
        block.formatAction()->trigger();
        QVERIFY(block.displayedCode().contains(QStringLiteral("\n  <item")));
        QCOMPARE(block.code(), xml);
        block.setCode(QStringLiteral("<!DOCTYPE root><root/>"), QStringLiteral("xml"));
        QVERIFY(!block.formatAction()->isEnabled());
        block.setCode(QStringLiteral("{invalid"), QStringLiteral("json"));
        QVERIFY(!block.formatAction()->isEnabled());
        block.setCode(QStringLiteral("{}"), QString());
        QVERIFY(!block.formatAction()->isEnabled());
    }

    void codeBlockReindentsMultilineXml()
    {
        CodeBlockWidget block;
        const QString xml = QStringLiteral("<root>\n<group>\n <item>ok</item>\n</group>\n"
                                           "<text>  </text>\n<p><b>one</b> and two</p>\n"
                                           "<raw xml:space=\"preserve\">\n<x/>\n</raw>\n</root>");
        block.setCode(xml, QStringLiteral("xml"));
        block.formatAction()->trigger();
        QVERIFY(block.displayedCode().endsWith(QStringLiteral(
            "<root>\n  <group>\n    <item>ok</item>\n  </group>\n"
            "  <text>  </text>\n  <p><b>one</b> and two</p>\n"
            "  <raw xml:space=\"preserve\">\n<x/>\n</raw>\n</root>")));
        block.formatAction()->trigger();
        QCOMPARE(block.displayedCode(), xml);
    }

    void codeBlockRunRequiresConfirmationAndExplicitRiskAcceptance()
    {
        CodeBlockWidget block;
        QAction pluginRun(QStringLiteral("Execute"), &block);
        int executed = 0;
        connect(&pluginRun, &QAction::triggered, &block, [&executed] { ++executed; });
        block.setRunAction(&pluginRun);
        QVERIFY(block.runAction()->isEnabled());

        // No backend is invoked for Cancel.
        bool sawConfirmation = false;
        QTimer::singleShot(0, &block, [&] {
            if (auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                sawConfirmation = dialog->checkBox() != nullptr;
                dialog->button(QMessageBox::Cancel)->click();
            }
        });
        block.runAction()->trigger();
        QVERIFY(sawConfirmation);
        QCOMPARE(executed, 0);

        // Unencrypted and/or not explicitly OMEMO-verified requires a second
        // affirmative checkbox before the Run button can be enabled.
        bool riskWasRequired = false;
        QTimer::singleShot(0, &block, [&] {
            auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            if (!dialog)
                return;
            auto *checkbox = dialog->checkBox();
            QPushButton *run = nullptr;
            for (auto *button : dialog->buttons())
                if (dialog->buttonRole(button) == QMessageBox::AcceptRole)
                    run = qobject_cast<QPushButton *>(button);
            if (!checkbox || !run)
                return;
            riskWasRequired = !run->isEnabled();
            checkbox->setChecked(true);
            run->click();
        });
        block.runAction()->trigger();
        QVERIFY(riskWasRequired);
        QCOMPARE(executed, 1);

        // A trusted case still asks to run, but does not require the checkbox.
        block.setExecutionProvenance(true, true);
        bool trustedWasConfirmed = false;
        QTimer::singleShot(0, &block, [&] {
            auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            if (!dialog)
                return;
            trustedWasConfirmed = dialog->checkBox() == nullptr;
            for (auto *button : dialog->buttons())
                if (dialog->buttonRole(button) == QMessageBox::AcceptRole) {
                    button->click();
                    break;
                }
        });
        block.runAction()->trigger();
        QVERIFY(trustedWasConfirmed);
        QCOMPARE(executed, 2);
    }

    void codeBlockOpensIndependentSyntaxHighlightedWindow()
    {
        CodeBlockWidget source;
        const QString original = QStringLiteral("{\"a\":1,\"b\":[1,2]}");
        source.setCode(original, QStringLiteral("json"));
        source.formatAction()->trigger();
        const QString formatted = source.displayedCode();
        QVERIFY(formatted != original);

        source.openWindowAction()->trigger();
        CodeBlockWidget *viewer = nullptr;
        for (auto *window : QApplication::topLevelWidgets()) {
            if (window->objectName() == QLatin1String("mamCodeBlockViewer"))
                viewer = qobject_cast<CodeBlockWidget *>(window);
        }
        QVERIFY(viewer);
        QVERIFY(viewer->isWindow());
        QCOMPARE(viewer->parentWidget(), static_cast<QWidget *>(nullptr));
        QVERIFY(viewer->testAttribute(Qt::WA_DeleteOnClose));
        QVERIFY(viewer->isExpandedViewer());
        QVERIFY(viewer->isVisible());
        QVERIFY(viewer->editor()->isReadOnly());
        QCOMPARE(viewer->sourceLanguage(), QStringLiteral("json"));
        QCOMPARE(viewer->language(), QStringLiteral("json"));
        QCOMPARE(viewer->code(), original);
        QCOMPARE(viewer->displayedCode(), formatted);
        QCOMPARE(viewer->editor()->sizePolicy().verticalPolicy(), QSizePolicy::Expanding);
        QCOMPARE(viewer->editor()->maximumHeight(), QWIDGETSIZE_MAX);

        // The viewer has no recursive "open" button, and its language and
        // formatting changes must not affect the original chat row.
        QToolButton *viewerOpen = nullptr;
        for (auto *button : viewer->findChildren<QToolButton *>())
            if (button->defaultAction() == viewer->openWindowAction())
                viewerOpen = button;
        QVERIFY(viewerOpen);
        QVERIFY(!viewerOpen->isVisible());
        viewer->setHighlightLanguage(QStringLiteral("cpp"));
        QCOMPARE(viewer->language(), QStringLiteral("cpp"));
        QCOMPARE(viewer->displayedCode(), original);
        QCOMPARE(source.language(), QStringLiteral("json"));
        QCOMPARE(source.displayedCode(), formatted);

        QPointer<CodeBlockWidget> guard(viewer);
        viewer->close();
        QTRY_VERIFY(guard.isNull());
        QCOMPARE(source.code(), original);
    }

    void detachedCodeViewerIsNotLimitedTo25Lines()
    {
        QWidget row;
        auto *source = new CodeBlockWidget(&row);
        QStringList lines;
        for (int i = 0; i < 150; ++i)
            lines.append(QStringLiteral("int value%1 = %1;").arg(i));
        const QString content = lines.join(QLatin1Char('\n'));
        source->setCode(content, QStringLiteral("cpp"));
        source->openWindowAction()->trigger();
        CodeBlockWidget *viewer = nullptr;
        for (auto *window : QApplication::topLevelWidgets())
            if (window->objectName() == QLatin1String("mamCodeBlockViewer"))
                viewer = qobject_cast<CodeBlockWidget *>(window);
        QVERIFY(viewer);
        QCOMPARE(viewer->editor()->document()->blockCount(), 150);
        QCOMPARE(viewer->editor()->sizePolicy().verticalPolicy(), QSizePolicy::Expanding);
        QTRY_VERIFY(viewer->editor()->verticalScrollBar()->maximum() > 0);

        // Evict the source row while the viewer remains open. All text,
        // highlighting and actions must survive independently.
        delete source;
        QVERIFY(viewer->isVisible());
        QCOMPARE(viewer->code(), content);
        QCOMPARE(viewer->language(), QStringLiteral("cpp"));
        viewer->copyAction()->trigger();
        QCOMPARE(QApplication::clipboard()->text(), content);

        QPointer<CodeBlockWidget> guard(viewer);
        viewer->close();
        QTRY_VERIFY(guard.isNull());
    }

    void codeBlockDestructionDoesNotAccessDestroyedActionMap()
    {
        // The built-in Copy action is a child of CodeBlockWidget. Its
        // destroyed() signal occurs during QWidget::~QWidget(), after the
        // derived class fields have already been destroyed. Previously the
        // cleanup lambda called actionButtons_.take() at that point.
        for (int i = 0; i < 8; ++i) {
            QWidget row;
            auto *block = new CodeBlockWidget(&row);
            block->setCode(QStringLiteral("int value = 42;"), QStringLiteral("cpp"));
            QPointer<QAction> copy = block->copyAction();

            QAction external(QStringLiteral("Run"), &row);
            block->addCodeAction(&external);
            delete block; // Reproduces virtualization/row eviction.
            QVERIFY(copy.isNull());

            // External/plugin actions are not owned by the code widget.
            QSignalSpy externalDestroyed(&external, &QObject::destroyed);
            QVERIFY(externalDestroyed.isValid());
        }

        // Removing an action while it is still owned by the widget also
        // disconnects its destroyed() callback, even though the action
        // itself will be destroyed only after CodeBlockWidget's members.
        auto *withoutCopy = new CodeBlockWidget;
        QAction *copy = withoutCopy->copyAction();
        withoutCopy->removeCodeAction(copy);
        delete withoutCopy;

        // When a plugin action dies first, the registered button disappears
        // normally, and a later destruction of the code widget stays safe.
        auto *block = new CodeBlockWidget;
        auto *external = new QAction(QStringLiteral("Format"));
        block->addCodeAction(external);
        delete external;
        delete block;
    }

    void xep0393NativeFencesBecomeIndependentCodeBlocks()
    {
        MamChatWidget chat;
        chat.resize(520, 400);
        chat.setHistoryLoading(true);
        auto styled = message(QStringLiteral("fenced"), MessageStyling::toHtml(
            QStringLiteral("before<br>") + QString(3, QChar(0x60))
            + QStringLiteral("cpp<br>int number = 42;<br>")
            + QString(3, QChar(0x60)) + QStringLiteral("<br>after")));
        chat.appendMessage(styled);
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        auto *row = chat.itemWidget(0);
        const auto blocks = row->findChildren<CodeBlockWidget *>();
        QCOMPARE(blocks.size(), 1);
        QCOMPARE(blocks.first()->language(), QStringLiteral("cpp"));
        QCOMPARE(blocks.first()->code(), QStringLiteral("int number = 42;"));
        QVERIFY(blocks.first()->width() <= row->width());
        const auto parts = row->findChildren<ChatMessageText *>();
        QVERIFY(parts.size() >= 2);
        blocks.first()->copyAction()->trigger();
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("int number = 42;"));

        auto *editor = blocks.first()->editor();
        const auto word = editor->document()->find(QStringLiteral("number"));
        QVERIFY(!word.isNull());
        QTextCursor start = word;
        start.setPosition(word.selectionStart());
        QTextCursor end = word;
        end.setPosition(word.selectionEnd());
        const QPoint from = editor->cursorRect(start).center();
        const QPoint to = editor->cursorRect(end).center();
        chat.setAutoCopySelectedText(true);
        dragWidget(editor->viewport(), from, to);
        QCOMPARE(editor->textCursor().selectedText(), QStringLiteral("number"));
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("number"));
    }

    void replyPreviewUsesTheSameCodeWidgetsAsTheMessage()
    {
        MamChatWidget chat;
        chat.resize(550, 360);
        chat.setHistoryLoading(true);
        chat.setQuoteColor(QColor("#707070"));
        QStringList sourceLines;
        for (int i = 0; i < 55; ++i)
            sourceLines << QStringLiteral("int value_%1 = %1;").arg(i);
        const QString code = sourceLines.join(QLatin1Char('\n'));
        auto original = message(QStringLiteral("original"), proseAroundFencedCode(QStringLiteral("cpp"), sourceLines));
        original.setReactionTargetId(QStringLiteral("original-id"));
        chat.appendMessage(original);
        auto reply = message(QStringLiteral("reply"), QStringLiteral("That looks correct"), 1, true);
        reply.setReply({ QStringLiteral("original-id"), {}, QStringLiteral("Peer"), QStringLiteral("fallback") });
        chat.appendMessage(reply);
        chat.show();
        chat.scrollToEnd();
        QTRY_VERIFY(chat.itemWidget(1));
        auto *row = chat.itemWidget(1);
        auto *preview = row->findChild<MessagePreview *>(QStringLiteral("mamReplyPreview"));
        QVERIFY(preview);
        auto *codeBlock = preview->findChild<CodeBlockWidget *>();
        auto *clip = preview->findChild<QWidget *>(QStringLiteral("previewClip"));
        QVERIFY(codeBlock && clip);
        const int collapsedHeight = clip->height();
        QCOMPARE(codeBlock->code(), code);
        QCOMPARE(codeBlock->language(), QStringLiteral("cpp"));
        QVERIFY(clip->isVisible());
        QTRY_VERIFY(preview->findChild<LinkButton *>(QStringLiteral("previewShowMore"))->isVisible());

        // Controls of a real code widget retain their own actions, without
        // passing the click on to navigation on the reply preview.
        QSignalSpy navigated(preview, &MessagePreview::activated);
        auto *more = preview->findChild<LinkButton *>(QStringLiteral("previewShowMore"));
        QTest::mouseClick(more, Qt::LeftButton);
        QVERIFY(preview->isExpanded());
        QCOMPARE(navigated.size(), 0);
        QTRY_VERIFY(clip->height() > collapsedHeight);
        QVERIFY(clip->height() > chat.height() / 2);
        QTRY_VERIFY(codeBlock->editor()->verticalScrollBar()->maximum() > 0);
        QVERIFY(row->height() >= preview->height());

        // Test a *real mouse click* on the embedded Copy control, not just
        // QAction::trigger(): the parent preview must not navigate.
        QToolButton *copyButton = nullptr;
        for (auto *button : codeBlock->findChildren<QToolButton *>())
            if (button->defaultAction() == codeBlock->copyAction()) {
                copyButton = button;
                break;
            }
        QVERIFY(copyButton);
        QTRY_VERIFY(copyButton->isVisible());
        QTest::mouseClick(copyButton, Qt::LeftButton);
        QCOMPARE(QApplication::clipboard()->text(), code);
        QCOMPARE(navigated.size(), 0);
        QVERIFY(codeBlock->languageSelector()->menu());

        // Ordinary prose around the code is still the quote's activation surface.
        auto *before = preview->findChild<ChatMessageText *>(QStringLiteral("previewText"));
        const auto prose = preview->findChildren<ChatMessageText *>(QStringLiteral("previewText"));
        QCOMPARE(prose.size(), 2);
        auto *after = prose.last();
        QVERIFY(before == prose.first());
        QCOMPARE(before->toPlainText(), QStringLiteral("Before the example"));
        QCOMPARE(after->toPlainText(), QStringLiteral("After the example"));
        QCOMPARE(before->palette().color(QPalette::Text), QColor("#707070"));
        QCOMPARE(after->palette().color(QPalette::Text), QColor("#707070"));
        chat.setQuoteColor(QColor("#a0a4a8"));
        QCOMPARE(before->palette().color(QPalette::Text), QColor("#a0a4a8"));
        QCOMPARE(after->palette().color(QPalette::Text), QColor("#a0a4a8"));
        QTest::mouseClick(after->viewport(), Qt::LeftButton, Qt::NoModifier, QPoint(5, 5));
        QCOMPARE(navigated.size(), 1);
        QTest::mouseClick(more, Qt::LeftButton);
        QVERIFY(!preview->isExpanded());
        QTRY_COMPARE(clip->height(), collapsedHeight);

        QTest::mouseClick(before->viewport(), Qt::LeftButton, Qt::NoModifier, QPoint(5, 5));
        QCOMPARE(navigated.size(), 2);

        // A regular, unrelated preview stays text-only even with fenced text.
        MessagePreview plain(Qt::gray);
        plain.setContent(QStringLiteral("Other"), QStringLiteral("```cpp\nint a = 1;\n```"));
        QVERIFY(plain.findChildren<CodeBlockWidget *>().isEmpty());
    }

    void xep0393WideCodeUsesBubbleMaximumBeforeHorizontalScroll()
    {
        MamChatWidget chat;
        chat.resize(1300, 350);
        chat.setHistoryLoading(true);
        chat.setTheme(NativeChatThemes::instance()->theme(QStringLiteral("bubble")));
        const QString longLine(1200, QLatin1Char('x'));
        auto styled = message(QStringLiteral("wide-code"), MessageStyling::toHtml(
            QString(3, QChar(0x60)) + QStringLiteral("cpp<br>")
            + longLine + QStringLiteral("<br>") + QString(3, QChar(0x60))));
        chat.appendMessage(styled);
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        auto *row = chat.itemWidget(0);
        auto *bubble = row->findChild<QWidget *>(QStringLiteral("mamBubble"));
        auto *code = row->findChild<CodeBlockWidget *>();
        QVERIFY(bubble && code);
        QTRY_VERIFY(code->width() > 0);
        // The code is much wider than the theme's maximum. The bubble still
        // uses that maximum rather than shrinking to a narrow scroll viewport.
        QVERIFY(bubble->width() <= bubble->maximumWidth());
        QVERIFY(bubble->width() >= bubble->maximumWidth() - 12);
        QVERIFY(code->width() >= bubble->width() - 80);
        QTRY_VERIFY(code->editor()->horizontalScrollBar()->maximum() > 0);
    }

    void classicDirectionFollowsMessageInsteadOfNick()
    {
        MamChatWidget chat;
        chat.setHistoryLoading(true);
        chat.resize(540, 500);
        chat.setTheme(NativeChatThemes::instance()->theme(QStringLiteral("classic")));
        const QStringList texts { QStringLiteral("שלום!"), QStringLiteral("Hello!"), QStringLiteral("123 — مرحبا!") };
        for (int i = 0; i < 3; ++i) {
            auto view = message(QString::number(i), texts.at(i), i);
            view.setNick(i == 1 ? QStringLiteral("אליס") : QStringLiteral("Alice"));
            chat.appendMessage(view);
        }
        chat.show();
        for (int i = 0; i < 3; ++i) {
            QTRY_VERIFY(chat.itemWidget(i));
            auto *body = chat.itemWidget(i)->findChild<ChatMessageText *>(QStringLiteral("mamBody"));
            QVERIFY(body);
            QVERIFY(body->toPlainText().contains(texts.at(i)));
            QCOMPARE(body->document()->begin().textDirection(), i == 1 ? Qt::LeftToRight : Qt::RightToLeft);
        }
    }

    void xep0393CodeBlockWorksWithClassicInTextHeader()
    {
        MamChatWidget chat;
        chat.resize(600, 300);
        chat.setTheme(NativeChatThemes::instance()->theme(QStringLiteral("classic")));
        chat.setMessageIconsEnabled(true);
        chat.setHistoryLoading(true);
        auto styled = message(QStringLiteral("classic-code"), MessageStyling::toHtml(
            QString(3, QChar(0x60)) + QStringLiteral("python<br>print(42)<br>")
            + QString(3, QChar(0x60))));
        chat.appendMessage(styled);
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        auto *row = chat.itemWidget(0);
        auto *code = row->findChild<CodeBlockWidget *>();
        QVERIFY(code);
        QCOMPARE(code->code(), QStringLiteral("print(42)"));
        // The Classic timestamp, nickname and message-direction icon remain
        // in the prose view preceding the code block.
        auto *body = row->findChild<ChatMessageText *>(QStringLiteral("mamBody"));
        QVERIFY(body);
        QVERIFY(body->toPlainText().contains(QStringLiteral("Peer")));
        QVERIFY(!body->isHidden());
    }

    void xep0393UnstyledMessageRemainsLiteralInNativeTimeline()
    {
        MamChatWidget chat;
        chat.resize(500, 300);
        chat.setHistoryLoading(true);
        auto unstyled = message(QStringLiteral("unstyled"), QStringLiteral("&gt; _ &lt;"));
        unstyled.setStylingDisabled(true);
        chat.appendMessage(unstyled);
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        auto *body = chat.itemWidget(0)->findChild<ChatMessageText *>(QStringLiteral("mamBody"));
        QVERIFY(body);
        QCOMPARE(body->document()->toPlainText(), QStringLiteral("> _ <"));
        QVERIFY(!body->isQuotedBlock(body->document()->begin()));
    }

    void chatTimelineHasNoFrame()
    {
        MamChatWidget chat;
        QCOMPARE(chat.frameShape(), QFrame::NoFrame);
        QCOMPARE(chat.frameWidth(), 0);
    }

    void localDeletionWaitsForCommitAndDoesNotRequestRetraction()
    {
        MamChatWidget chat;
        chat.resize(550, 350);
        chat.setHistoryLoading(true);
        chat.setLocalDeletionEnabled(true);
        auto incoming = message("same-id", "incoming secret");
        incoming.setHistoryId(101);
        auto outgoing = message("same-id", "outgoing message", 1);
        outgoing.setLocal(true);
        outgoing.setHistoryId(102);
        chat.appendMessage(incoming);
        chat.appendMessage(outgoing);
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        auto             *row = chat.itemWidget(0);
        QContextMenuEvent event(QContextMenuEvent::Mouse, QPoint(3, 3), row->mapToGlobal(QPoint(3, 3)));
        QApplication::sendEvent(row, &event);
        auto *menu = chat.findChild<QMenu *>("mamMessageContextMenu");
        QVERIFY(menu);
        auto *action = menu->findChild<QAction *>("mamDeleteLocally");
        QVERIFY(action);
        QSignalSpy requested(&chat, &MamChatWidget::deleteMessageLocallyRequested);
        QSignalSpy retracted(&chat, &MamChatWidget::outgoingMessageRetraction);
        action->trigger();
        QCOMPARE(requested.size(), 1);
        QCOMPARE(requested[0][0].toLongLong(), qint64(101));
        QCOMPARE(chat.itemCount(), 2); // A failed/pending storage operation removes nothing.
        QCOMPARE(retracted.size(), 0);
        delete menu;
        chat.removeLocallyDeleted({ 101 }, { "same-id" }, {});
        QCOMPARE(chat.itemCount(), 1);
        QVERIFY(chat.itemWidget(0));
        QVERIFY(
            chat.itemWidget(0)->findChild<ChatMessageText *>()->document()->toPlainText().contains("outgoing message"));
        QCOMPARE(retracted.size(), 0);
    }

    void editorSelectionCopy()
    {
        bool enabled = false;
        auto *clipboard = QApplication::clipboard();
        QPlainTextEdit log;
        log.setReadOnly(true);
        PsiTextView message;
        message.setReadOnly(false);
        auto exercise = [&](auto *editor) {
            new EditorSelectionCopy(editor, [&enabled] { return enabled; });
            editor->document()->setPlainText(QStringLiteral("alpha beta\ngamma"));
            editor->show();
            QCoreApplication::processEvents();
            enabled = false;
            clipboard->setText(QStringLiteral("previous"));
            QTest::keySequence(editor, QKeySequence::SelectAll);
            QVERIFY(editor->textCursor().hasSelection());
            QCOMPARE(clipboard->text(), QStringLiteral("previous"));
            enabled = true;
            editor->selectAll();
            QCoreApplication::processEvents();
            QCOMPARE(clipboard->text(), QStringLiteral("previous"));
            QTest::keySequence(editor, QKeySequence::SelectAll);
            QCOMPARE(clipboard->text(), editor->document()->toPlainText());

            QTextCursor start(editor->document()), end(start);
            end.setPosition(5);
            editor->setTextCursor(start);
            const auto from = editor->cursorRect(start).center();
            dragWidget(editor->viewport(), from, editor->cursorRect(end).center());
            QTRY_COMPARE(clipboard->text(), QStringLiteral("alpha"));
            QContextMenuEvent event(QContextMenuEvent::Mouse, from, editor->viewport()->mapToGlobal(from));
            QApplication::sendEvent(editor->viewport(), &event);
            auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
            QVERIFY(menu);
            QCOMPARE(clipboard->text(), QStringLiteral("alpha"));
            auto *selectAll = menu->findChild<QAction *>(QStringLiteral("select-all"));
            QVERIFY(selectAll);
            selectAll->trigger();
            menu->close();
            QTRY_COMPARE(clipboard->text(), editor->document()->toPlainText());
            editor->hide();
        };
        exercise(&log);
        clipboard->setText(QStringLiteral("keep"));
        log.appendPlainText(QStringLiteral("new record"));
        QCoreApplication::processEvents();
        QCOMPARE(clipboard->text(), QStringLiteral("keep"));
        exercise(&message);
    }

    void autoCopySelectedText()
    {
        for (bool groupChat : { false, true }) {
            MamChatWidget chat;
            chat.resize(550, 350);
            chat.setGroupChat(groupChat);
            chat.setTheme(NativeChatThemes::instance()->theme(QStringLiteral("modern")));
            chat.appendMessage(message("auto-copy", "Some selectable text for copying"));
            chat.show();
            QTRY_VERIFY(chat.itemWidget(0));
            auto *body = chat.itemWidget(0)->findChild<ChatMessageText *>();
            QVERIFY(body);
            QTextCursor word = body->document()->find(QStringLiteral("selectable"));
            QVERIFY(!word.isNull());
            QTextCursor start = word;
            start.setPosition(word.selectionStart());
            QTextCursor end = word;
            end.setPosition(word.selectionEnd());
            const QPoint from = body->cursorRect(start).center();
            const QPoint to = body->cursorRect(end).center();
            auto *clipboard = QApplication::clipboard();
            clipboard->setText(QStringLiteral("previous"));
            dragWidget(body->viewport(), from, to);
            QVERIFY(body->textCursor().hasSelection());
            QCoreApplication::processEvents();
            QCOMPARE(clipboard->text(), QStringLiteral("previous"));

            chat.setAutoCopySelectedText(true);
            QTest::mouseClick(body->viewport(), Qt::LeftButton, Qt::NoModifier, from);
            body->selectAll();
            QCoreApplication::processEvents();
            QCOMPARE(clipboard->text(), QStringLiteral("previous"));
            QTest::mouseClick(body->viewport(), Qt::LeftButton, Qt::NoModifier, from);
            dragWidget(body->viewport(), from, to);
            QVERIFY(body->textCursor().hasSelection());
            QCOMPARE(clipboard->text(), QStringLiteral("selectable"));
            body->selectAll();
            QCoreApplication::processEvents();
            QCOMPARE(clipboard->text(), QStringLiteral("selectable"));
            clipboard->setText(QStringLiteral("keep"));
            QTest::mouseClick(body->viewport(), Qt::LeftButton, Qt::NoModifier, from);
            QCoreApplication::processEvents();
            QCOMPARE(clipboard->text(), QStringLiteral("keep"));
            chat.selectMessageRange(0, 0);
            QCoreApplication::processEvents();
            QCOMPARE(clipboard->text(), QStringLiteral("keep"));
        }
    }

    void wholeMessageSelectionContextMenuUsesAllSelectedMessages()
    {
        MamChatWidget chat;
        chat.resize(550, 350);
        chat.setHistoryLoading(true);
        chat.setLocalDeletionEnabled(true);
        auto incoming = message("incoming", "incoming secret");
        incoming.setHistoryId(101);
        auto outgoing = message("outgoing", "outgoing text", 1, true);
        outgoing.setHistoryId(102);
        chat.appendMessage(incoming);
        chat.appendMessage(outgoing);
        chat.appendMessage(message("other", "not selected", 2));
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        auto *body = chat.itemWidget(0)->findChild<ChatMessageText *>();
        QVERIFY(body);
        auto openMenu = [&]() -> QMenu * {
            QContextMenuEvent event(QContextMenuEvent::Mouse, QPoint(3, 3),
                                    body->viewport()->mapToGlobal(QPoint(3, 3)));
            QApplication::sendEvent(body->viewport(), &event);
            return chat.findChild<QMenu *>("mamMessageContextMenu");
        };

        chat.selectMessageRange(0, 1);
        QCOMPARE(chat.selectedMessageCount(), 2);
        QCOMPARE(body->textInteractionFlags(), Qt::TextInteractionFlags(Qt::NoTextInteraction));
        auto *menu = openMenu();
        QVERIFY(menu);
        auto *copy = menu->findChild<QAction *>("mamCopySelectedMessages");
        auto *clear = menu->findChild<QAction *>("mamClearMessageSelection");
        QVERIFY(copy);
        QVERIFY(clear);
        QVERIFY(!menu->findChild<QAction *>("mamCopyMessage"));
        copy->trigger();
        const auto copied = QApplication::clipboard()->text();
        QVERIFY(copied.contains("incoming secret"));
        QVERIFY(copied.contains("outgoing text"));
        QVERIFY(!copied.contains("not selected"));
        QCOMPARE(chat.selectedMessageCount(), 0);
        chat.selectMessageRange(0, 1);
        clear->trigger();
        QCOMPARE(chat.selectedMessageCount(), 0);
        delete menu;

        chat.selectMessageRange(0, 1);
        menu = openMenu();
        QVERIFY(menu);
        auto *remove = menu->findChild<QAction *>("mamDeleteSelectedMessagesLocally");
        QVERIFY(remove);
        QVERIFY(remove->isEnabled());
        QSignalSpy requested(&chat, &MamChatWidget::deleteMessageLocallyRequested);
        QSignalSpy retracted(&chat, &MamChatWidget::outgoingMessageRetraction);
        remove->trigger();
        QCOMPARE(chat.selectedMessageCount(), 0);
        QCOMPARE(requested.size(), 2);
        QCOMPARE(requested[0][0].toLongLong(), qint64(101));
        QCOMPARE(requested[0][2].toBool(), false);
        QCOMPARE(requested[1][0].toLongLong(), qint64(102));
        QCOMPARE(requested[1][2].toBool(), true);
        QCOMPARE(retracted.size(), 0);
        QCOMPARE(chat.itemCount(), 3);
        delete menu;
        chat.removeLocallyDeleted({ 101, 102 }, { "incoming" }, { "outgoing" });
        QCOMPARE(chat.itemCount(), 1);
        QCOMPARE(chat.selectedMessageCount(), 0);
    }

    void historyDeletionRequiresDurableRowsAndSendsOneLocalBatch()
    {
        MamChatWidget history;
        history.setHistoryBrowserMode(true);
        history.setHistoryLoading(true);
        auto incoming = message("incoming", "first");
        auto outgoing = message("outgoing", "second", 1, true);
        incoming.setHistoryId(101);
        outgoing.setHistoryId(102);
        history.appendMessage(incoming);
        history.appendMessage(outgoing);
        history.appendMessage(message("client-id-only", "third", 2));
        history.selectMessageRange(0, 1);
        QVERIFY(!history.canDeleteSelectedMessagesLocally());
        history.setLocalDeletionEnabled(true);
        history.selectMessageRange(0, 2);
        QVERIFY(!history.canDeleteSelectedMessagesLocally());
        history.selectMessageRange(0, 1);
        QVERIFY(history.canDeleteSelectedMessagesLocally());
        QList<QList<qint64>> requests;
        connect(&history, &MamChatWidget::deleteHistoryMessagesRequested, &history,
                [&](const QList<qint64> &ids) { requests.append(ids); });
        QSignalSpy live(&history, &MamChatWidget::deleteMessageLocallyRequested);
        QSignalSpy retract(&history, &MamChatWidget::outgoingMessageRetraction);
        auto *menu = history.createSelectionContextMenu();
        QVERIFY(!menu->findChild<QAction *>("mamRetractSelectedMessages"));
        auto *remove = menu->findChild<QAction *>("mamDeleteSelectedMessagesLocally");
        QVERIFY(remove && remove->isEnabled());
        remove->trigger();
        delete menu;
        QCOMPARE(requests.size(), 1);
        QCOMPARE(requests.first(), QList<qint64>({ 101, 102 }));
        QCOMPARE(history.selectedMessageCount(), 2); // No confirmation or commit yet.
        QCOMPARE(live.size(), 0);
        QCOMPARE(retract.size(), 0);
        history.setGroupChat(true);
        QVERIFY(!history.canDeleteSelectedMessagesLocally());
    }

    void selectedRemoteRetractionUsesOwnMessagesAndVerifiedRoomIds()
    {
        MamChatWidget chat;
        chat.setHistoryLoading(true);
        chat.appendMessage(message("own", "own text", 0, true));
        chat.appendMessage(message("peer", "peer text", 1));
        chat.selectMessageRange(0, 1);
        QSignalSpy own(&chat, &MamChatWidget::outgoingMessageRetraction);
        QSignalSpy moderated(&chat, &MamChatWidget::moderatedRetractionRequested);
        chat.retractSelectedMessages();
        QCOMPARE(own.size(), 1);
        QCOMPARE(own[0][0].toString(), QString("own"));
        QCOMPARE(moderated.size(), 0);

        MamChatWidget room;
        room.setGroupChat(true);
        room.setHistoryLoading(true);
        bool moderator = false;
        room.setModerationPermissionResolver([&] { return moderator; });
        auto peer = message("peer", "room peer text", 0);
        peer.setRetractionTargetId("room-assigned");
        peer.setRoomStanzaId("room-assigned");
        room.appendMessage(peer);
        auto fallback = message("fallback", "no room stanza ID", 1);
        fallback.setRetractionTargetId("origin-only");
        room.appendMessage(fallback);
        auto local = message("own", "room own text", 2, true);
        local.setRetractionTargetId("own-room");
        room.appendMessage(local);
        room.selectMessageRange(0, 2);
        QSignalSpy roomOwn(&room, &MamChatWidget::outgoingMessageRetraction);
        QSignalSpy roomModerated(&room, &MamChatWidget::moderatedRetractionRequested);
        room.retractSelectedMessages();
        QCOMPARE(roomOwn.size(), 1);
        QCOMPARE(roomOwn[0][0].toString(), QString("own-room"));
        QCOMPARE(roomModerated.size(), 0);
        QCOMPARE(room.selectedMessageCount(), 0);
        moderator = true;
        room.selectMessageRange(0, 2);
        room.retractSelectedMessages();
        QCOMPARE(room.selectedMessageCount(), 0);
        QCOMPARE(roomOwn.size(), 1);
        QCOMPARE(roomModerated.size(), 1);
        QCOMPARE(roomModerated[0][0].toString(), QString("room-assigned"));

        // Requesting moderation is not proof of success.
        room.applyModeratedRetraction("origin-only");
        room.selectMessageRange(0, 2);
        room.retractSelectedMessages();
        QCOMPARE(roomModerated.size(), 2);
        room.applyModeratedRetraction("room-assigned");
        room.selectMessageRange(0, 2);
        room.retractSelectedMessages();
        QCOMPARE(roomModerated.size(), 2);
    }

    void forwardSelectionTracksExactRevision_data()
    {
        QTest::addColumn<bool>("edit");
        QTest::newRow("correction") << true;
        QTest::newRow("retraction") << false;
    }

    void forwardFileRequiresKnownPlaintext()
    {
        for (int state = 0; state < 3; ++state) {
            MamChatWidget chat;
            chat.resize(550, 350);
            chat.setHistoryLoading(true);
            auto original = message("source", "rendered");
            auto file = QSharedPointer<ForwardFiles>::create();
            file->items.append(ForwardFile {});
            file->items.first().name = "photo.jpg";
            original.file_ = file;
            original.setForwardSource(QStringLiteral(""));
            if (state)
                original.setEncrypted(state == 2);
            chat.appendMessage(original);
            chat.show();
            QTRY_VERIFY(chat.itemWidget(0));
            auto *row = chat.itemWidget(0);
            QContextMenuEvent event(QContextMenuEvent::Mouse, QPoint(3, 3), row->mapToGlobal(QPoint(3, 3)));
            QApplication::sendEvent(row, &event);
            auto *menu = chat.findChild<QMenu *>("mamMessageContextMenu");
            QVERIFY(menu);
            auto *action = menu->findChild<QAction *>("mamForwardMessage");
            QVERIFY(action);
            QCOMPARE(action->isEnabled(), state == 1);
            if (state == 1) {
                QSignalSpy spy(&chat, &MamChatWidget::forwardMessageRequested);
                action->trigger();
                QCOMPARE(spy.size(), 1);
                const auto selection = spy.first().first().value<ForwardSelection>();
                QCOMPARE(selection.text, file->items.first().name);
                QVERIFY(selection.files && selection.current());
            }
            delete menu;
        }
    }

    void forwardSelectionTracksExactRevision()
    {
        MamChatWidget chat;
        chat.resize(550, 350);
        chat.setHistoryLoading(true);
        auto original = message("source", "rendered");
        const auto text = QString::fromUtf8("  🦊  code\n\n  ");
        original.setForwardSource(text);
        chat.appendMessage(original);
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        auto *row = chat.itemWidget(0);
        QContextMenuEvent event(QContextMenuEvent::Mouse, QPoint(3, 3), row->mapToGlobal(QPoint(3, 3)));
        QApplication::sendEvent(row, &event);
        auto *menu = chat.findChild<QMenu *>("mamMessageContextMenu");
        QVERIFY(menu);
        auto *action = menu->findChild<QAction *>("mamForwardMessage");
        QVERIFY(action && action->isEnabled());
        QSignalSpy spy(&chat, &MamChatWidget::forwardMessageRequested);
        action->trigger();
        QCOMPARE(spy.size(), 1);
        const auto selection = spy.first().first().value<ForwardSelection>();
        QCOMPARE(selection.text, text);
        QVERIFY(selection.current());
        QFETCH(bool, edit);
        if (edit) {
            auto corrected = message("revision", "updated");
            corrected.setReplaceId("source");
            chat.appendMessage(corrected);
        } else {
            MessageView retract(MessageView::MessageRetraction);
            retract.setRetractionId("source");
            chat.appendMessage(retract);
        }
        QVERIFY(!selection.current());
        delete menu;
    }

    void forwardEmoteKeepsOriginalTextWithoutRosterAlias()
    {
        MamChatWidget chat;
        chat.resize(550, 350);
        chat.setHistoryLoading(true);
        auto original = message("action", "/me waves", 42, true);
        original.setNick("Private alias");
        original.setEmote();
        chat.appendMessage(original);
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        auto *row = chat.itemWidget(0);
        QContextMenuEvent event(QContextMenuEvent::Mouse, QPoint(3, 3), row->mapToGlobal(QPoint(3, 3)));
        QApplication::sendEvent(row, &event);
        auto *menu = chat.findChild<QMenu *>("mamMessageContextMenu");
        QVERIFY(menu);
        auto *forward = menu->findChild<QAction *>("mamForwardMessage");
        QVERIFY(forward && forward->isEnabled());
        QSignalSpy forwarded(&chat, &MamChatWidget::forwardMessageRequested);
        forward->trigger();
        QCOMPARE(forwarded.size(), 1);
        QCOMPARE(forwarded.first().first().value<ForwardSelection>().text, QString("/me waves"));
        QCOMPARE(forwarded.first().first().value<ForwardSelection>().timestamp, original.dateTime());
        QVERIFY(forwarded.first().first().value<ForwardSelection>().local);
        delete menu;
    }

    void nativeMessageMenuCopiesQuotesSelectsAndForwards()
    {
        MamChatWidget chat;
        chat.resize(550, 350);
        chat.setHistoryLoading(true);
        auto original = message("client", "First <b>message</b>");
        original.setThread("topic-1");
        original.setReactionTargetId("origin");
        original.setUserId("peer@example.org/phone");
        chat.appendMessage(original);
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        auto *row = chat.itemWidget(0);
        auto *body = row->findChild<ChatMessageText *>();
        QVERIFY(body);
        const auto openMenu = [&]() -> QMenu * {
            QContextMenuEvent event(QContextMenuEvent::Mouse, QPoint(3, 3), row->mapToGlobal(QPoint(3, 3)));
            QApplication::sendEvent(row, &event);
            return chat.findChild<QMenu *>("mamMessageContextMenu");
        };
        const auto openMenuAt = [&](const QPoint &point) -> QMenu * {
            QContextMenuEvent event(QContextMenuEvent::Mouse, point, body->viewport()->mapToGlobal(point));
            QApplication::sendEvent(body->viewport(), &event);
            return chat.findChild<QMenu *>("mamMessageContextMenu");
        };
        chat.selectMessageRange(0, 0);
        chat.copySelectedMessages();
        const auto fullCopy = QApplication::clipboard()->text();
        chat.cancelMessageSelection();
        auto *menu = openMenu();
        QVERIFY(menu);
        menu->findChild<QAction *>("mamCopyMessage")->trigger();
        QCOMPARE(QApplication::clipboard()->text(), fullCopy);
        delete menu;

        auto cursor = body->textCursor();
        cursor.setPosition(0);
        cursor.setPosition(5, QTextCursor::KeepAnchor);
        body->setTextCursor(cursor);
        QTextCursor insideSelection = body->textCursor();
        insideSelection.setPosition(2);
        menu = openMenuAt(body->cursorRect(insideSelection).center());
        QVERIFY(menu);
        menu->findChild<QAction *>("mamCopyMessage")->trigger();
        QCOMPARE(QApplication::clipboard()->text(), QString("First"));
        QSignalSpy quote(&chat, &MamChatWidget::replyRequested);
        QSignalSpy quoteText(&chat, &MamChatWidget::quoteTextRequested);
        menu->findChild<QAction *>("mamQuoteMessage")->trigger();
        QCOMPARE(quoteText.size(), 1);
        QCOMPARE(quoteText.first().first().toString(), QString("First"));
        QCOMPARE(quote.size(), 0);
        delete menu;

        // Qt keeps the selection while a context menu is opened. Right-clicking
        // outside it still quotes the complete message.
        QTextCursor outsideSelection = body->textCursor();
        outsideSelection.setPosition(10);
        menu = openMenuAt(body->cursorRect(outsideSelection).center());
        QVERIFY(menu);
        menu->findChild<QAction *>("mamQuoteMessage")->trigger();
        QCOMPARE(quote.size(), 1);
        const auto reply = qvariant_cast<ChatReply>(quote.first().first());
        QCOMPARE(reply.id, QString("origin"));
        QCOMPARE(reply.to, QString("peer@example.org/phone"));
        QCOMPARE(reply.text, QString("First message"));
        QCOMPARE(reply.thread, QString("topic-1"));
        QCOMPARE(quoteText.size(), 1);
        QSignalSpy forwarded(&chat, &MamChatWidget::forwardMessageRequested);
        menu->findChild<QAction *>("mamForwardMessage")->trigger();
        QCOMPARE(forwarded.size(), 1);
        QCOMPARE(forwarded.first().first().value<ForwardSelection>().messageId, original.messageId());
        QCOMPARE(forwarded.first().first().value<ForwardSelection>().sender, reply.to);
        QCOMPARE(forwarded.first().first().value<ForwardSelection>().text, reply.text);
        QCOMPARE(forwarded.first().first().value<ForwardSelection>().timestamp, original.dateTime());
        QCOMPARE(forwarded.first().first().value<ForwardSelection>().local, original.isLocal());
        menu->findChild<QAction *>("mamSelectMessage")->trigger();
        QCOMPARE(chat.selectedMessageCount(), 1);
        delete menu;
    }

    void loadedRoomMediaIncludesNonMaterializedMessagesWithoutDuplicates()
    {
        FileSharingItem picture(QStringLiteral("image/png"));
        FileSharingItem audio(QStringLiteral("audio/ogg"));
        MamChatWidget room;
        room.setGroupChat(true);
        room.setHistoryLoading(true);
        auto first = message(QStringLiteral("photo"), QStringLiteral("Image"), 1);
        first.addReference(&picture);
        room.appendMessage(first);
        auto second = message(QStringLiteral("audio"), QStringLiteral("Audio"), 2);
        second.addReference(&picture); // Repeated share is one gallery item.
        second.addReference(&audio);
        room.appendMessage(second);
        const auto items = room.loadedMediaItems();
        QCOMPARE(items.size(), 2);
        QCOMPARE(items.at(0).data(), &picture);
        QCOMPARE(items.at(1).data(), &audio);
        room.clearMessages();
        QVERIFY(room.loadedMediaItems().isEmpty());
    }

    void imageOnlyRoomMessageRendersWithoutMam()
    {
        FileSharingDeviceOpener opener;
        FileSharingItem image(QStringLiteral("image/png"));
        image.cached_ = true;
        image.preview_ = QImage(120, 80, QImage::Format_RGB32);
        image.preview_.fill(Qt::blue);
        opener.items.insert(QStringLiteral("sole-image"), &image);
        MamChatWidget room;
        room.resize(550, 350);
        room.setGroupChat(true);
        room.setMediaOpener(&opener);
        room.setHistoryLoading(true);
        // No caption, no MAM and no other rendered text. The sole share must
        // not be hidden or reduced to an empty message.
        room.appendMessage(message(QStringLiteral("image-only"),
                                   QStringLiteral("<share id=\"sole-image\"/>")));
        room.show();
        QTRY_VERIFY(room.itemWidget(0));
        auto *body = room.itemWidget(0)->findChild<ChatMessageText *>(QStringLiteral("mamBody"));
        QVERIFY(body);
        QVERIFY(!body->isHidden());
        bool foundImage = false;
        for (QTextBlock block = body->document()->begin(); block.isValid(); block = block.next()) {
            for (auto it = block.begin(); !it.atEnd(); ++it) {
                if (it.fragment().charFormat().isImageFormat()) {
                    const auto fmt = it.fragment().charFormat().toImageFormat();
                    QCOMPARE(fmt.width(), qreal(120));
                    QCOMPARE(fmt.height(), qreal(80));
                    foundImage = true;
                }
            }
        }
        QVERIFY(foundImage);
    }

    void undecodableImageOnlyRoomMessageKeepsFileLink()
    {
        FileSharingDeviceOpener opener;
        FileSharingItem image(QStringLiteral("image/png"));
        image.cached_ = true;
        // An already cached image with an unresolvable path must not
        // collapse the whole message into a zero-sized QTextImageFormat.
        opener.items.insert(QStringLiteral("bad-image"), &image);
        MamChatWidget room;
        room.resize(550, 350);
        room.setGroupChat(true);
        room.setMediaOpener(&opener);
        room.setHistoryLoading(true);
        room.appendMessage(message(QStringLiteral("bad-photo"),
                                   QStringLiteral("<share id=\"bad-image\"/>")));
        room.show();
        QTRY_VERIFY(room.itemWidget(0));
        auto *body = room.itemWidget(0)->findChild<ChatMessageText *>(QStringLiteral("mamBody"));
        QVERIFY(body);
        QVERIFY(!body->isHidden());
        QVERIFY(body->toPlainText().contains(QStringLiteral("test.7z")));
    }

    void nonDownloadedRoomImageCanBePreviewedWithoutMam()
    {
        FileSharingDeviceOpener opener;
        FileSharingItem image(QStringLiteral("image/png"));
        image.cached_ = false;
        image.downloadsItself_ = false;
        opener.items.insert(QStringLiteral("room-image"), &image);
        QString openedId;
        MamChatWidget room;
        room.resize(550, 350);
        room.setGroupChat(true);
        room.setMediaOpener(&opener);
        room.setMediaOpenHandler([&openedId](const QImage &preview, const QString &, const QString &sourceId,
                                               qint64, bool) {
            QVERIFY(preview.isNull());
            openedId = sourceId;
        });
        room.setHistoryLoading(true);
        room.appendMessage(message(QStringLiteral("photo"),
                                   QStringLiteral("<share id=\"room-image\"/>")));
        room.show();
        QTRY_VERIFY(room.itemWidget(0));
        auto *preview = room.itemWidget(0)->findChild<QToolButton *>(QStringLiteral("mamFileImagePreview"));
        QVERIFY(preview);
        QVERIFY(preview->isVisible());
        QTest::mouseClick(preview, Qt::LeftButton);
        QCOMPARE(openedId, QStringLiteral("room-image"));
    }

    void animatedGifPreview_data()
    {
        QTest::addColumn<bool>("cached");
        QTest::newRow("cached") << true;
        QTest::newRow("download") << false;
    }

    void animatedGifPreview()
    {
        QFETCH(bool, cached);
        if (!QImageReader::supportedImageFormats().contains("gif"))
            QSKIP("GIF plugin unavailable");
        QTemporaryDir dir;
        QFile file(dir.filePath(QStringLiteral("cached-payload")));
        QVERIFY(file.open(QIODevice::WriteOnly));
        // A two-frame GIF, with no filename extension in the local cache.
        file.write(QByteArray::fromBase64(
            "R0lGODlhEAAQAIEAAP8AAAAAAAAAAAAAACH/C05FVFNDQVBFMi4wAwEAAAAh+QQAHgAAACwAAAAAEAAQAAAIHQABCBxIsKDBgwgTKlzIsKHDhxAjSpxIsaLFgQEBACH5BAEeAAEALAAAAAAQABAAgQCAAAAAAAAAAAAAAAgdAAEIHEiwoMGDCBMqXMiwocOHECNKnEixosWBAQEAOw=="));
        file.close();
        FileSharingDeviceOpener opener;
        FileSharingItem gif(QStringLiteral("image/gif"));
        gif.cachedPath_ = file.fileName();
        gif.preview_ = QImage(file.fileName());
        QVERIFY(!gif.preview_.isNull());
        gif.cached_ = cached;
        gif.urlOnly_ = true;
        gif.downloadsItself_ = true;
        opener.items.insert(QStringLiteral("gif"), &gif);
        auto &clock = ITEAnimationScheduler::instance();
        const int before = clock.subscriptionCount();
        ChatMessageText body;
        body.setMediaOpener(&opener);
        body.resize(240, 120);
        body.setRichText(QStringLiteral(R"(<share id="gif" auto="5000"/>)"));
        body.heightForWidth(180);
        QCOMPARE(clock.subscriptionCount(), before);
        body.show();
        if (!cached) {
            gif.cached_ = true;
            emit gif.downloadFinished();
        }
        QTRY_COMPARE(clock.subscriptionCount(), before + 1);
        auto greenFrame = [&] {
            const auto shot = body.viewport()->grab().toImage();
            for (int y = 0; y < shot.height(); ++y)
                for (int x = 0; x < shot.width(); ++x)
                    if (shot.pixelColor(x, y) == QColor(0, 128, 0))
                        return true;
            return false;
        };
        QTRY_VERIFY(greenFrame());
        body.hide();
        QCOMPARE(clock.subscriptionCount(), before);
        body.show();
        QTRY_COMPARE(clock.subscriptionCount(), before + 1);
        body.setPlainMessage(QStringLiteral("replaced"));
        QCOMPARE(clock.subscriptionCount(), before);

        // Two large thumbnails form a gallery. Share one decoder across tiles.
        gif.preview_ = gif.preview_.scaled(120, 120);
        body.resize(360, 280);
        body.setRichText(QStringLiteral(R"(<share id="gif"/> <share id="gif"/>)"));
        QTRY_COMPARE(clock.subscriptionCount(), before + 2);
        QTRY_VERIFY(greenFrame());
        body.hide();
        QCOMPARE(clock.subscriptionCount(), before);
    }

    void mediaPreviewContextMenu_data()
    {
        QTest::addColumn<bool>("audio");
        QTest::addColumn<QString>("source");
        QTest::addColumn<bool>("copyable");
        QTest::newRow("https") << false << QStringLiteral("https://cdn.example.org/a%20b.mp4?k=abc%2Fdef&n=1") << true;
        QTest::newRow("internal") << false << QStringLiteral("share:video") << false;
        QTest::newRow("local") << false << QStringLiteral("file:///tmp/movie.mp4") << false;
        QTest::newRow("audio-https") << true << QStringLiteral("https://cdn.example.org/a%20b.ogg?k=abc%2Fdef&n=1") << true;
        QTest::newRow("audio-http") << true << QStringLiteral("http://cdn.example.org/song.mp3") << true;
        QTest::newRow("audio-internal") << true << QStringLiteral("share:audio") << false;
        QTest::newRow("audio-local") << true << QStringLiteral("file:///tmp/voice.ogg") << false;
        QTest::newRow("audio-no-host") << true << QStringLiteral("https:/voice.ogg") << false;
    }

    void mediaPreviewContextMenu()
    {
        QFETCH(bool, audio);
        QFETCH(QString, source);
        QFETCH(bool, copyable);
        FileSharingDeviceOpener opener, account;
        opener.accounts.insert(QStringLiteral("account-a"), &account);
        FileSharingItem media(audio ? QStringLiteral("audio/ogg") : QStringLiteral("video/mp4"));
        media.source_ = QUrl(source);
        media.urlOnly_ = true;
        media.cached_ = false;
        account.items.insert(QStringLiteral("media"), &media);
        MamChatWidget chat;
        chat.resize(600, 450);
        chat.setMediaOpener(&opener);
        chat.setHistoryLoading(true);
        chat.appendMessage(message(QStringLiteral("media-link"),
                                   QStringLiteral(R"(<share id="media" account="account-a"/>)")));
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        auto *body = chat.itemWidget(0)->findChild<ChatMessageText *>();
        QVERIFY(body);
        QTRY_VERIFY(body->viewport()->isVisible());
        QWidget *target = body->viewport();
        QPoint global;
        if (audio) {
            // Qite paints the audio controls directly on the text viewport.
            const auto point = body->cursorRect(QTextCursor(body->document())).topLeft() + QPoint(8, 8);
            QVERIFY(body->objectAt(point).has_value());
            global = target->mapToGlobal(point);
        } else {
            QTRY_VERIFY(target->findChild<QWidget *>(QStringLiteral("qite-video-player")));
            auto *player = target->findChild<QWidget *>(QStringLiteral("qite-video-player"));
            QTRY_VERIFY(player->isVisible());
            const QPoint center = player->rect().center();
            target = player->childAt(center);
            if (!target)
                target = player;
            global = player->mapToGlobal(center);
        }
        QContextMenuEvent event(QContextMenuEvent::Mouse, target->mapFromGlobal(global), global);
        QApplication::sendEvent(target, &event);
        auto *menu = chat.findChild<QMenu *>(QStringLiteral("mamMessageContextMenu"));
        QVERIFY(menu);
        auto *save = menu->findChild<QAction *>("mamSaveMedia");
        QVERIFY(save);
        QCOMPARE(account.saves, 0);
        save->trigger();
        QCOMPARE(account.saves, 1);
        QCOMPARE(opener.saves, 0);
        const auto actionName = audio ? QStringLiteral("mamCopyAudioLink") : QStringLiteral("mamCopyVideoLink");
        auto *copy = menu->findChild<QAction *>(actionName);
        QCOMPARE(bool(copy), copyable);
        if (copy) {
            QApplication::clipboard()->clear();
            copy->trigger();
            QCOMPARE(QApplication::clipboard()->text(), source);
        }
        delete menu;
    }

    void imageContextMenuCopiesOnlyHttpLinks_data()
    {
        QTest::addColumn<QString>("source");
        QTest::addColumn<QString>("expected");
        QTest::newRow("https") << QStringLiteral("https://cdn.example.org/photo.png?key=123")
                               << QStringLiteral("https://cdn.example.org/photo.png?key=123");
        QTest::newRow("http") << QStringLiteral("http://cdn.example.org/photo.png")
                              << QStringLiteral("http://cdn.example.org/photo.png");
        QTest::newRow("file") << QStringLiteral("file:///tmp/photo.png") << QString();
        QTest::newRow("share") << QStringLiteral("share:private-id") << QString();
        QTest::newRow("mailto") << QStringLiteral("mailto:other@example.org") << QString();
        QTest::newRow("http-without-host") << QStringLiteral("http:/photo.png") << QString();
    }

    void imageContextMenuCopiesOnlyHttpLinks()
    {
        QFETCH(QString, source);
        QFETCH(QString, expected);

        FileSharingDeviceOpener opener;
        FileSharingDeviceOpener account;
        opener.accounts.insert(QStringLiteral("account-a"), &account);
        FileSharingItem image(QStringLiteral("image/png"));
        image.source_ = QUrl(source);
        image.preview_ = QImage(64, 48, QImage::Format_RGB32);
        image.preview_.fill(Qt::green);
        account.items.insert(QStringLiteral("picture"), &image);

        MamChatWidget chat;
        chat.resize(550, 350);
        chat.setMediaOpener(&opener);
        chat.setHistoryLoading(true);
        chat.appendMessage(message(QStringLiteral("image-message"),
                                   QStringLiteral("<share id=\"picture\" account=\"account-a\"/> after")));
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        auto *body = chat.itemWidget(0)->findChild<ChatMessageText *>();
        QVERIFY(body);
        QTRY_VERIFY(body->viewport()->isVisible());

        QTextCursor imageCursor(body->document());
        bool found = false;
        for (auto block = body->document()->begin(); block.isValid(); block = block.next()) {
            for (auto it = block.begin(); !it.atEnd(); ++it) {
                if (!it.fragment().charFormat().isImageFormat())
                    continue;
                imageCursor.setPosition(it.fragment().position());
                found = true;
                break;
            }
            if (found)
                break;
        }
        QVERIFY(found);
        const QPoint imagePoint = body->cursorRect(imageCursor).topLeft() + QPoint(10, 10);
        QVERIFY(body->viewport()->rect().contains(imagePoint));

        QContextMenuEvent event(QContextMenuEvent::Mouse, imagePoint,
                                body->viewport()->mapToGlobal(imagePoint));
        QApplication::sendEvent(body->viewport(), &event);
        auto *menu = chat.findChild<QMenu *>(QStringLiteral("mamMessageContextMenu"));
        QVERIFY(menu);
        auto *copyImage = menu->findChild<QAction *>(QStringLiteral("mamCopyImage"));
        auto *save = menu->findChild<QAction *>("mamSaveMedia");
        QVERIFY(save);
        QCOMPARE(account.saves, 0);
        save->trigger();
        QCOMPARE(account.saves, 1);
        QCOMPARE(opener.saves, 0);
        QVERIFY(copyImage); // Image pixels can be copied even without an HTTP URL.
        copyImage->trigger();
        const QImage copied = QApplication::clipboard()->image();
        QCOMPARE(copied.size(), QSize(64, 48));
        QCOMPARE(copied.pixelColor(0, 0), QColor(Qt::green));
        QVERIFY(menu->findChild<QAction *>(QStringLiteral("mamViewImage")));
        auto *copy = menu->findChild<QAction *>(QStringLiteral("mamCopyImageLink"));
        QCOMPARE(bool(menu->findChild<QAction *>("mamOpenImageLink")), !expected.isEmpty());
        if (!expected.isEmpty()) {
            QVERIFY(copy);
            QApplication::clipboard()->setText(QStringLiteral("previous"));
            copy->trigger();
            QCOMPARE(QApplication::clipboard()->text(), expected);
        } else {
            QVERIFY(!copy);
        }
        delete menu;

        // The image action must not appear for the surrounding text.
        const QTextCursor textCursor = body->document()->find(QStringLiteral("after"));
        QVERIFY(!textCursor.isNull());
        const QPoint textPoint = body->cursorRect(textCursor).center();
        QContextMenuEvent textEvent(QContextMenuEvent::Mouse, textPoint,
                                    body->viewport()->mapToGlobal(textPoint));
        QApplication::sendEvent(body->viewport(), &textEvent);
        menu = chat.findChild<QMenu *>(QStringLiteral("mamMessageContextMenu"));
        QVERIFY(menu);
        QVERIFY(!menu->findChild<QAction *>(QStringLiteral("mamCopyImageLink")));
        QVERIFY(!menu->findChild<QAction *>(QStringLiteral("mamCopyImage")));
        QVERIFY(!menu->findChild<QAction *>(QStringLiteral("mamViewImage")));
        delete menu;
    }

    void imageActionsUseCachedOriginalAndViewer()
    {
        QTemporaryDir cache;
        QVERIFY(cache.isValid());
        const QString path = cache.filePath(QStringLiteral("original.png"));
        QImage original(320, 180, QImage::Format_RGB32);
        original.fill(Qt::red);
        QVERIFY(original.save(path));

        FileSharingDeviceOpener opener;
        FileSharingItem item(QStringLiteral("image/png"));
        item.cachedPath_ = path;
        item.preview_ = QImage(60, 40, QImage::Format_RGB32);
        item.preview_.fill(Qt::blue);
        opener.items.insert(QStringLiteral("photo"), &item);

        MamChatWidget chat;
        chat.resize(550, 350);
        chat.setMediaOpener(&opener);
        chat.setHistoryLoading(true);
        chat.appendMessage(message(QStringLiteral("photo-message"),
                                   QStringLiteral("<share id=\"photo\"/> text")));
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        auto *body = chat.itemWidget(0)->findChild<ChatMessageText *>();
        QVERIFY(body);
        QTRY_VERIFY(body->viewport()->isVisible());

        QTextCursor imageCursor(body->document());
        bool found = false;
        for (auto block = body->document()->begin(); block.isValid(); block = block.next())
            for (auto it = block.begin(); !it.atEnd(); ++it)
                if (it.fragment().charFormat().isImageFormat()) {
                    imageCursor.setPosition(it.fragment().position());
                    found = true;
                    break;
                }
        QVERIFY(found);
        const QPoint click = body->cursorRect(imageCursor).topLeft() + QPoint(10, 10);
        QContextMenuEvent context(QContextMenuEvent::Mouse, click, body->viewport()->mapToGlobal(click));
        QApplication::sendEvent(body->viewport(), &context);
        auto *menu = chat.findChild<QMenu *>(QStringLiteral("mamMessageContextMenu"));
        QVERIFY(menu);
        auto *copyImage = menu->findChild<QAction *>(QStringLiteral("mamCopyImage"));
        QVERIFY(copyImage);
        copyImage->trigger();
        QCOMPARE(QApplication::clipboard()->image().size(), original.size());
        QCOMPARE(QApplication::clipboard()->image().pixelColor(0, 0), QColor(Qt::red));

        const auto viewerWindow = []() -> MediaViewer * {
            for (auto *widget : QApplication::topLevelWidgets())
                if (widget->isVisible() && widget->objectName() == QLatin1String("imageViewer"))
                    return qobject_cast<MediaViewer *>(widget);
            return nullptr;
        };
        auto *viewAction = menu->findChild<QAction *>(QStringLiteral("mamViewImage"));
        QVERIFY(viewAction);
        QPointer<QMenu> menuGuard(menu); // Focus changes may auto-close/delete this popup.
        viewAction->trigger();
        QTRY_VERIFY(viewerWindow());
        auto *viewer = viewerWindow();
        QVERIFY(viewer->displayedImageRect().width() >= 300);
        viewer->close();
        QCoreApplication::processEvents();
        if (menuGuard)
            menuGuard->close();

        // A normal left-click also opens the viewer, but a drag does not.
        QTest::mouseClick(body->viewport(), Qt::LeftButton, Qt::NoModifier, click);
        QTRY_VERIFY(viewerWindow());
        viewerWindow()->close();
        QCoreApplication::processEvents();

        const QPoint other = click + QPoint(QApplication::startDragDistance() + 40, 0);
        QTest::mousePress(body->viewport(), Qt::LeftButton, Qt::NoModifier, click);
        QTest::mouseMove(body->viewport(), other);
        QTest::mouseRelease(body->viewport(), Qt::LeftButton, Qt::NoModifier, other);
        QVERIFY(!viewerWindow());
    }

    void privateMucQuoteUsesSenderIdOrPlainText_data()
    {
        QTest::addColumn<QString>("senderId");
        QTest::newRow("archive-only") << QString();
        QTest::newRow("sender-id") << QStringLiteral("sender-id");
    }

    void privateMucQuoteUsesSenderIdOrPlainText()
    {
        QFETCH(QString, senderId);
        MamChatWidget chat;
        chat.resize(550, 350);
        chat.setHistoryLoading(true);
        auto original = message(senderId, "Private text");
        original.setUserId("room@example.org/Peer");
        original.setArchiveId("account-archive-id");
        chat.appendMessage(original);
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        auto *row = chat.itemWidget(0);
        QContextMenuEvent event(QContextMenuEvent::Mouse, QPoint(2, 2), row->mapToGlobal(QPoint(2, 2)));
        QApplication::sendEvent(row, &event);
        auto *menu = chat.findChild<QMenu *>("mamMessageContextMenu");
        QVERIFY(menu);
        auto *action = menu->findChild<QAction *>("mamQuoteMessage");
        QVERIFY(action && action->isEnabled());
        QSignalSpy quote(&chat, &MamChatWidget::replyRequested);
        action->trigger();
        QCOMPARE(quote.size(), 1);
        const auto reply = qvariant_cast<ChatReply>(quote.first().first());
        QVERIFY(reply.isValid());
        QCOMPARE(reply.id, senderId);
        QCOMPARE(reply.to, QString("room@example.org/Peer"));
        QCOMPARE(reply.text, QString("Private text"));
        delete menu;
    }

    void mucContactMenuAndQuoteUseRoomIdentity()
    {
        MamChatWidget chat;
        chat.resize(550, 350);
        chat.setGroupChat(true);
        chat.setHistoryLoading(true);
        auto original = message("client-id", "MUC message");
        original.setUserId("room@example.org/Peer");
        chat.appendMessage(original);
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        QSignalSpy contactMenu(&chat, &MamChatWidget::contactMenuRequested);
        for (const auto &name : { "mamAuthor", "mamAvatar" }) {
            auto *label = chat.itemWidget(0)->findChild<QLabel *>(name);
            QVERIFY(label);
            QContextMenuEvent event(QContextMenuEvent::Mouse, QPoint(2, 2), label->mapToGlobal(QPoint(2, 2)));
            QApplication::sendEvent(label, &event);
        }
        QCOMPARE(contactMenu.size(), 2);
        QCOMPARE(contactMenu.first().first().toString(), QString("Peer"));
        const auto openMenu = [&]() -> QMenu * {
            auto *row = chat.itemWidget(0);
            QContextMenuEvent event(QContextMenuEvent::Mouse, QPoint(2, 2), row->mapToGlobal(QPoint(2, 2)));
            QApplication::sendEvent(row, &event);
            return chat.findChild<QMenu *>("mamMessageContextMenu");
        };
        // Without a room-assigned id (old servers without stanza-ids) the
        // quote is still offered, but carries no reply reference.
        QSignalSpy quote(&chat, &MamChatWidget::replyRequested);
        auto *menu = openMenu();
        QVERIFY(menu);
        QVERIFY(menu->findChild<QAction *>("mamQuoteMessage")->isEnabled());
        menu->findChild<QAction *>("mamQuoteMessage")->trigger();
        QCOMPARE(quote.size(), 1);
        const auto plain = qvariant_cast<ChatReply>(quote.last().first());
        QVERIFY(plain.isValid());
        QVERIFY(!plain.hasReference());
        QCOMPARE(plain.author, QString("Peer"));
        QCOMPARE(plain.text, QString("MUC message"));
        delete menu;
        original.setReactionTargetId("room-assigned-id");
        original.setArchiveId("room-assigned-id");
        chat.appendMessage(original);
        menu = openMenu();
        QVERIFY(menu);
        QVERIFY(menu->findChild<QAction *>("mamQuoteMessage")->isEnabled());
        menu->findChild<QAction *>("mamQuoteMessage")->trigger();
        QCOMPARE(quote.size(), 2);
        QCOMPARE(qvariant_cast<ChatReply>(quote.last().first()).id, QString("room-assigned-id"));
        delete menu;
    }

    void replyPreviewResolvesLateArchiveTargetAndStripsOnlyMarkedFallback()
    {
        MamChatWidget chat;
        chat.resize(550, 350);
        chat.setHistoryLoading(true);
        auto reply = message("reply", "> old fallback\nAnswer", 5);
        reply.setReply({"origin", "peer@example.org", "Peer", "old fallback"}, "Answer", true);
        chat.appendMessage(reply);
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        auto *row = chat.itemWidget(0);
        QCOMPARE(row->findChild<ChatMessageText *>()->toPlainText(), QString("Answer"));
        auto *preview = row->findChild<MessagePreview *>("mamReplyPreview");
        QVERIFY(preview);
        QCOMPARE(preview->findChild<QTextEdit *>("previewText")->toPlainText(), QString("old fallback"));
        auto *quoteTime = preview->findChild<QLabel *>("previewTimestamp");
        QVERIFY(quoteTime);
        QVERIFY(quoteTime->text().isEmpty()); // No time in an XEP-0461 fallback.
        auto original = message("client", "The original message");
        original.setUserId("peer@example.org/phone");
        original.setReactionTargetId("origin");
        chat.prependArchivePage({qMakePair(QString("archive-original"), original)});
        QTRY_COMPARE(preview->findChild<QTextEdit *>("previewText")->toPlainText(), QString("The original message"));
        QCOMPARE(quoteTime->text(), ChatTimestamp::format(original.dateTime(), ChatTimestamp::Mode::Relative));
        QCOMPARE(quoteTime->toolTip(), ChatTimestamp::full(original.dateTime()));
        QCOMPARE(chat.messageCount(), 2);
        auto *excerpt = preview->findChild<QTextEdit *>("previewText");
        excerpt->selectAll();
        QContextMenuEvent event(QContextMenuEvent::Mouse, QPoint(2, 2), excerpt->viewport()->mapToGlobal(QPoint(2, 2)));
        QApplication::sendEvent(excerpt->viewport(), &event);
        auto *menu = chat.findChild<QMenu *>("mamMessageContextMenu");
        QVERIFY(menu);
        menu->findChild<QAction *>("mamCopyMessage")->trigger();
        QCOMPARE(QApplication::clipboard()->text(), QString("The original message"));
        QVERIFY(menu->findChild<QAction *>("mamQuoteMessage"));
        delete menu;
        auto corrected = original;
        corrected.setMessageId("correction");
        corrected.setReplaceId("client");
        corrected.setPlainText("Updated original");
        corrected.setRevisionTime(original.dateTime().addSecs(20));
        chat.appendMessage(corrected);
        QTRY_COMPARE(excerpt->toPlainText(), QString("Updated original"));
    }

    void replyPreviewClickNavigatesToOriginalMessage()
    {
        MamChatWidget chat;
        chat.resize(480, 230);
        chat.setHistoryLoading(true);
        auto original = message(QStringLiteral("original"), QStringLiteral("This is the original message."));
        original.setUserId(QStringLiteral("peer@example.org/phone"));
        original.setReactionTargetId(QStringLiteral("origin-id"));
        chat.appendMessage(original);
        for (int i = 1; i < 35; ++i)
            chat.appendMessage(message(QStringLiteral("intermediate-%1").arg(i),
                                       QStringLiteral("Ordinary conversation message"), i));

        auto reply = message(QStringLiteral("reply"), QStringLiteral("I agree with that."), 36, true);
        reply.setReply({ QStringLiteral("origin-id"), QStringLiteral("peer@example.org"),
                         QStringLiteral("Peer"), QStringLiteral("Fallback text") });
        chat.appendMessage(reply);
        chat.show();
        chat.scrollToEnd();
        QTRY_VERIFY(chat.itemWidget(35));
        auto *preview = chat.itemWidget(35)->findChild<MessagePreview *>(QStringLiteral("mamReplyPreview"));
        QVERIFY(preview && preview->property("replyResolved").toBool());
        QTRY_VERIFY(chat.visibleRange().contains(35));
        QVERIFY(!chat.visibleRange().contains(0));

        // A click inside the quoted excerpt navigates, without selecting a
        // whole message or relying on the quoted row's current index.
        auto *excerpt = preview->findChild<ChatMessageText *>(QStringLiteral("previewText"));
        QVERIFY(excerpt);
        // A drag out of the quote selects its text, never whole messages.
        dragWidget(excerpt->viewport(), QPoint(6, 6), excerpt->viewport()->mapFrom(chat.viewport(), QPoint(6, 10)));
        QCOMPARE(chat.selectedMessageCount(), 0);
        QVERIFY(chat.visibleRange().contains(35));
        QTest::mouseClick(excerpt->viewport(), Qt::LeftButton, Qt::NoModifier, QPoint(6, 6));
        QTRY_VERIFY(chat.visibleRange().contains(0));
        QCOMPARE(chat.selectedMessageCount(), 0);

        // Older history shifts every row: the target is found by its identity.
        QList<QPair<QString, MessageView>> older;
        for (int i = 0; i < 40; ++i)
            older.append({ QStringLiteral("archive-%1").arg(i),
                           message(QStringLiteral("older-%1").arg(i), QStringLiteral("Older message"), i - 100) });
        QCOMPARE(chat.prependArchivePage(older), 40);
        chat.scrollToEnd();
        QTRY_VERIFY(chat.itemWidget(75));
        QTRY_VERIFY(!chat.visibleRange().contains(40));
        preview = chat.itemWidget(75)->findChild<MessagePreview *>(QStringLiteral("mamReplyPreview"));
        QTest::mouseClick(preview->findChild<QLabel *>(QStringLiteral("previewTitle")), Qt::LeftButton);
        QTRY_VERIFY(chat.visibleRange().contains(40));
        QVERIFY(!chat.visibleRange().contains(0));
    }

    void unresolvedReplyPreviewDoesNotNavigate()
    {
        MamChatWidget chat;
        chat.resize(480, 250);
        auto orphan = message(QStringLiteral("orphan"), QStringLiteral("Latest message"), 1, true);
        orphan.setReply({ QStringLiteral("missing-id"), {}, QStringLiteral("Peer"),
                          QStringLiteral("Not available") });
        chat.appendMessage(orphan);
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        auto *preview = chat.itemWidget(0)->findChild<MessagePreview *>(QStringLiteral("mamReplyPreview"));
        QVERIFY(preview && !preview->property("replyResolved").toBool());
        QSignalSpy activated(preview, &MessagePreview::activated);
        QTest::mouseClick(preview->findChild<QLabel *>(QStringLiteral("previewTitle")), Qt::LeftButton);
        QCOMPARE(activated.size(), 0);
    }

    void clickablePreviewPreservesSelectionAndLinks()
    {
        QWidget window;
        window.resize(480, 280);
        auto *layout = new QVBoxLayout(&window);
        auto *preview = new MessagePreview(Qt::gray, {}, &window);
        layout->addWidget(preview);
        layout->addStretch();
        preview->setRichContent(QStringLiteral("Author"),
                                QStringLiteral("Some selectable text and "
                                               "<a href='https://example.org'>a link</a>."));
        preview->setActivatable(true);
        QSignalSpy activated(preview, &MessagePreview::activated);
        auto *excerpt = preview->findChild<ChatMessageText *>(QStringLiteral("previewText"));
        int linksOpened = 0;
        excerpt->setLinkHandler([&](const QString &) {
            ++linksOpened;
            return true;
        });
        window.show();
        QTRY_VERIFY(excerpt->height() > 0);
        const QPoint from(4, excerpt->fontMetrics().height() / 2);
        const QPoint to(from.x() + QApplication::startDragDistance() + 70, from.y());
        dragWidget(excerpt->viewport(), from, to);
        QVERIFY(excerpt->textCursor().hasSelection());
        QCOMPARE(activated.size(), 0);
        // A plain click clears that selection, and a selection does not block it.
        QTest::mouseClick(excerpt->viewport(), Qt::LeftButton, Qt::NoModifier, from);
        QVERIFY(!excerpt->textCursor().hasSelection());
        QCOMPARE(activated.size(), 1);
        activated.clear();
        // Selecting even a single letter is not a click, however short the drag.
        dragWidget(excerpt->viewport(), from, from + QPoint(QApplication::startDragDistance() - 1, 0));
        QVERIFY(excerpt->textCursor().hasSelection());
        QCOMPARE(activated.size(), 0);
        QTest::mouseClick(excerpt->viewport(), Qt::LeftButton, Qt::NoModifier, to);
        QCOMPARE(activated.size(), 1);
        activated.clear();
        // Modifiers and other buttons have their own meaning.
        QTest::mouseClick(excerpt->viewport(), Qt::LeftButton, Qt::ControlModifier, from);
        QTest::mouseClick(excerpt->viewport(), Qt::MiddleButton, Qt::NoModifier, from);
        QCOMPARE(activated.size(), 0);

        auto linkCursor = excerpt->document()->find(QStringLiteral("a link"));
        QVERIFY(!linkCursor.isNull());
        // QTextDocument::find() leaves the cursor at the end of the match.
        // Position it inside the anchor, not after the closing tag.
        linkCursor.setPosition(linkCursor.selectionStart() + 2);
        const QPoint linkPoint = excerpt->cursorRect(linkCursor).center();
        QCOMPARE(excerpt->anchorAt(linkPoint), QStringLiteral("https://example.org"));
        QTest::mouseClick(excerpt->viewport(), Qt::LeftButton, Qt::NoModifier, linkPoint);
        QCOMPARE(activated.size(), 0);
        QCOMPARE(linksOpened, 1);

        auto *title = preview->findChild<QLabel *>(QStringLiteral("previewTitle"));
        const QPoint titleFrom(2, title->height() / 2);
        const QPoint titleTo(titleFrom.x() + QApplication::startDragDistance() + 20, titleFrom.y());
        dragWidget(title, titleFrom, titleFrom + QPoint(QApplication::startDragDistance() - 1, 0));
        QVERIFY(title->hasSelectedText());
        QCOMPARE(activated.size(), 0);
        QTest::mouseClick(title, Qt::LeftButton, Qt::NoModifier, titleTo);
        QVERIFY(!title->hasSelectedText());
        QCOMPARE(activated.size(), 1);
        // The card's own surface activates too, but not a press on a child.
        QTest::mouseClick(preview, Qt::LeftButton, Qt::NoModifier, QPoint(1, preview->height() / 2));
        QCOMPARE(activated.size(), 2);
        QTest::mouseClick(preview, Qt::LeftButton, Qt::NoModifier, title->mapTo(preview, titleFrom));
        QCOMPARE(activated.size(), 2);
        const QPoint bar(1, preview->height() / 2);
        dragWidget(preview, bar, bar + QPoint(QApplication::startDragDistance() + 20, 0));
        QCOMPARE(activated.size(), 2);
        // A child button handles its own click. It must never bubble up as
        // activation, even when the preview itself is navigable.
        auto *footer = new QWidget(preview);
        auto *controls = new QHBoxLayout(footer);
        auto *action = new QPushButton(QStringLiteral("Download"), footer);
        controls->addWidget(action);
        preview->setFooter(footer);
        QSignalSpy actionClicked(action, &QPushButton::clicked);
        QTest::mouseClick(action, Qt::LeftButton);
        QCOMPARE(actionClicked.size(), 1);
        QCOMPARE(activated.size(), 2);

        preview->setActivatable(false);
        QTest::mouseClick(title, Qt::LeftButton);
        QTest::mouseClick(excerpt->viewport(), Qt::LeftButton, Qt::NoModifier, from);
        QCOMPARE(activated.size(), 2);
    }

    void quotesAroundCodeStayQuotes()
    {
        MamChatWidget chat;
        chat.resize(620, 620);
        chat.setHistoryLoading(true);
        chat.setQuoteColor(QColor("#707070"));
        const QString fence(3, QChar(0x60));
        chat.appendMessage(message(QStringLiteral("m"), MessageStyling::toHtml(
            QStringLiteral("&gt; first quote<br>First answer<br>") + fence + QStringLiteral("cpp<br>int a = 1;<br>")
            + fence + QStringLiteral("<br>&gt; second quote<br>Second answer"))));
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        auto *row = chat.itemWidget(0);
        const auto prose = row->findChildren<ChatMessageText *>(QStringLiteral("mamBody"));
        QCOMPARE(prose.size(), 2);
        auto *first = prose.first();
        auto *second = prose.last();
        auto *code = row->findChild<CodeBlockWidget *>();
        QVERIFY(code);
        QVERIFY(opensMessageMenu(chat, second->viewport()));
        QVERIFY(opensMessageMenu(chat, code->editor()->viewport()));
        const auto quoteColor = [](ChatMessageText *text, const QString &quote) {
            return text->document()->find(quote).charFormat().foreground().color();
        };
        for (const auto &[text, quote, answer] :
             { std::make_tuple(first, QStringLiteral("first quote"), QStringLiteral("First answer")),
               std::make_tuple(second, QStringLiteral("second quote"), QStringLiteral("Second answer")) }) {
            QCOMPARE(text->toPlainText(), quote + QLatin1Char('\n') + answer);
            QVERIFY(text->isQuotedBlock(text->document()->begin()));
            QCOMPARE(text->document()->begin().blockFormat().leftMargin(), 10.0);
            QVERIFY(!text->isQuotedBlock(text->document()->begin().next()));
            QCOMPARE(quoteColor(text, quote), QColor("#707070"));
        }
        // The parts are spaced like the rest of the message's column.
        QTRY_COMPARE(code->y() - first->geometry().bottom() - 1, 4);

        // Later changes reach every part.
        chat.setQuoteColor(QColor("#a0a4a8"));
        QCOMPARE(quoteColor(first, QStringLiteral("first quote")), QColor("#a0a4a8"));
        QCOMPARE(quoteColor(second, QStringLiteral("second quote")), QColor("#a0a4a8"));
        chat.selectMessageRange(0, 0);
        QCOMPARE(second->textInteractionFlags(), Qt::TextInteractionFlags(Qt::NoTextInteraction));
        chat.cancelMessageSelection();
        QVERIFY(second->textInteractionFlags().testFlag(Qt::TextSelectableByMouse));
        QPalette colors = chat.palette();
        colors.setColor(QPalette::Text, QColor("#102030"));
        chat.setPalette(colors);
        QTRY_COMPARE(second->palette().color(QPalette::Text), first->palette().color(QPalette::Text));
        QCOMPARE(second->palette().color(QPalette::Text), QColor("#102030"));

        // A document that cannot be split shows its quotes the same way.
        FileSharingDeviceOpener opener;
        FileSharingItem audio(QStringLiteral("audio/ogg"));
        opener.items.insert(QStringLiteral("audio"), &audio);
        chat.setMediaOpener(&opener);
        chat.appendMessage(message(QStringLiteral("whole"), MessageStyling::toHtml(
            QStringLiteral("&gt; a quote<br><share id=\"audio\"/><br>") + fence + QStringLiteral("<br>code<br>")
            + fence), 1));
        QTRY_VERIFY(chat.itemWidget(1));
        auto *whole = chat.itemWidget(1)->findChild<ChatMessageText *>(QStringLiteral("mamBody"));
        QVERIFY(whole->isQuotedBlock(whole->document()->begin()));
        QVERIFY(chat.itemWidget(1)->findChildren<CodeBlockWidget *>().isEmpty());
    }

    void codeKeepsLinesThatLookLikeQuotes()
    {
        MamChatWidget chat;
        chat.resize(620, 620);
        chat.setHistoryLoading(true);
        const QString fence(3, QChar(0x60));
        const QString html = MessageStyling::toHtml(QStringLiteral("Before<br>") + fence
            + QStringLiteral("sh<br>&gt; ls -l<br>echo ok<br>&gt; cat file<br>") + fence + QStringLiteral("<br>After"));
        auto original = message(QStringLiteral("original"), html);
        original.setReactionTargetId(QStringLiteral("original-id"));
        chat.appendMessage(original);
        auto reply = message(QStringLiteral("reply"), QStringLiteral("Answer"), 1, true);
        reply.setReply({ QStringLiteral("original-id"), {}, QStringLiteral("Peer"), QStringLiteral("fallback") });
        chat.appendMessage(reply);
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0) && chat.itemWidget(1));
        const QString source = QStringLiteral("> ls -l\necho ok\n> cat file");
        auto *code = chat.itemWidget(0)->findChild<CodeBlockWidget *>();
        QVERIFY(code);
        QCOMPARE(code->code(), source);
        auto *preview = chat.itemWidget(1)->findChild<MessagePreview *>(QStringLiteral("mamReplyPreview"));
        auto *quoted = preview ? preview->findChild<CodeBlockWidget *>() : nullptr;
        QVERIFY(quoted);
        QCOMPARE(quoted->code(), source);

        // In a document that stays whole they are not quotes either.
        FileSharingDeviceOpener opener;
        FileSharingItem audio(QStringLiteral("audio/ogg"));
        opener.items.insert(QStringLiteral("audio"), &audio);
        ChatMessageBody whole;
        whole.text()->setMediaOpener(&opener);
        whole.setRichText(QStringLiteral("<share id=\"audio\"/><br>") + html, {});
        QVERIFY(whole.codeBlocks().isEmpty());
        QVERIFY(whole.text()->toPlainText().contains(QStringLiteral("> ls -l")));
        ChatMessageBody::RichTextOptions withoutQuotes;
        withoutQuotes.withoutQuotedLines = true;
        whole.setRichText(QStringLiteral("<share id=\"audio\"/><br>") + html, withoutQuotes);
        QVERIFY(whole.text()->toPlainText().contains(QStringLiteral("> ls -l")));

        // A fenced block in a quote is part of that quote.
        const QString inQuote = MessageStyling::toHtml(QStringLiteral("&gt; ") + fence
                                                       + QStringLiteral("<br>&gt; old<br>&gt; ") + fence
                                                       + QStringLiteral("<br>Answer"));
        ChatMessageBody body;
        body.setRichText(inQuote, {});
        QVERIFY(body.codeBlocks().isEmpty());
        QCOMPARE(body.text()->toPlainText(), fence + QStringLiteral("\nold\n") + fence + QStringLiteral("\nAnswer"));
        const auto quotedBlock = body.text()->document()->begin();
        QVERIFY(body.text()->isQuotedBlock(quotedBlock));
        QVERIFY(body.text()->isQuotedBlock(quotedBlock.next()));
        QVERIFY(body.text()->isQuotedBlock(quotedBlock.next().next()));
        body.setRichText(inQuote, withoutQuotes);
        QCOMPARE(body.text()->toPlainText(), QStringLiteral("Answer"));
    }

    void settingsFontChangeUpdatesVisibleAlertsWithoutScrolling()
    {
        for (const QString &themeId : { QStringLiteral("modern"), QStringLiteral("classic") }) {
            MamChatWidget chat;
            chat.setHistoryLoading(true);
            chat.resize(720, 500);
            chat.setTheme(NativeChatThemes::instance()->theme(themeId));
            QFont small = chat.font();
            small.setPointSize(9);
            chat.setFont(small);
            auto alert = message(QStringLiteral("alert-font"), QStringLiteral("Alert with `code`"));
            alert.setAlert();
            chat.appendMessage(alert);
            chat.appendMessage(message(QStringLiteral("prose"), proseAroundFencedCode(
                QStringLiteral("cpp"), { QStringLiteral("int value = 42;") }), 1));
            chat.show();
            QTRY_VERIFY(chat.itemWidget(0) && chat.itemWidget(1));
            auto *alertRow = chat.itemWidget(0);
            auto *regularRow = chat.itemWidget(1);
            auto *alertText = alertRow->findChild<ChatMessageText *>(QStringLiteral("mamBody"));
            auto *regularText = regularRow->findChild<ChatMessageText *>(QStringLiteral("mamBody"));
            auto *code = regularRow->findChild<CodeBlockWidget *>();
            QVERIFY(alertText && regularText && code);
            const int scroll = chat.verticalScrollBar()->value();
            for (int size : { 17, 12, 20 }) {
                QFont configured = small;
                configured.setPointSize(size);
                chat.setFont(configured); // The same path as chat Settings.
                // Reapply the surrounding palette/look without evicting rows.
                chat.setStyleBackgroundColor(QColor(248, 248, 248));
                QCOMPARE(chat.itemWidget(0), alertRow);
                QCOMPARE(chat.itemWidget(1), regularRow);
                QCOMPARE(chat.verticalScrollBar()->value(), scroll);
                for (auto *prose : { alertText, regularText }) {
                    QCOMPARE(prose->font().pointSize(), size);
                    QCOMPARE(prose->document()->defaultFont().pointSize(), size);
                    for (auto block = prose->document()->begin(); block.isValid(); block = block.next())
                        for (auto it = block.begin(); !it.atEnd(); ++it)
                            QCOMPARE(it.fragment().charFormat().fontPointSize(), qreal(size));
                }
                QVERIFY(alertText->font().bold());
                QVERIFY(!regularText->font().bold());
                QCOMPARE(code->font().pointSize(), size);
            }
        }
    }

    void fontChangeReachesEveryPartOfTheBody()
    {
        MamChatWidget chat;
        chat.resize(620, 620);
        chat.setHistoryLoading(true);
        QFont font = chat.font();
        font.setPointSizeF(font.pointSizeF() + 2);
        chat.setFont(font);
        chat.appendMessage(message(QStringLiteral("m"),
                                   proseAroundFencedCode(QStringLiteral("cpp"), { QStringLiteral("int a = 1;") })));
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        auto *row = chat.itemWidget(0);
        const auto prose = row->findChildren<ChatMessageText *>(QStringLiteral("mamBody"));
        QCOMPARE(prose.size(), 2);
        auto *first = prose.first();
        auto *second = prose.last();
        auto *code = row->findChild<CodeBlockWidget *>();
        QVERIFY(code);
        font.setPointSizeF(font.pointSizeF() + 6);
        chat.setFont(font);
        QTRY_COMPARE(first->font().pointSizeF(), font.pointSizeF());
        QCOMPARE(second->font().pointSizeF(), font.pointSizeF());
        QCOMPARE(code->font().pointSizeF(), font.pointSizeF());
    }

    void rendererTextColorReachesEveryPieceOfMessageText()
    {
        FramedRenderer renderer;
        MamChatWidget chat;
        chat.resize(620, 620);
        chat.setHistoryLoading(true);
        chat.setTheme(testRendererTheme(NativeChatTheme(QStringLiteral("framed"), QStringLiteral("Framed"), 0, 4), &renderer));
        const QString html = proseAroundFencedCode(QStringLiteral("cpp"), { QStringLiteral("int a = 1;") });
        chat.appendMessage(message(QStringLiteral("own"), html, 0, true));
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        const auto prose = chat.itemWidget(0)->findChildren<ChatMessageText *>(QStringLiteral("mamBody"));
        QCOMPARE(prose.size(), 2);
        QCOMPARE(prose.first()->palette().color(QPalette::Text), QColor(200, 0, 0));
        QCOMPARE(prose.last()->palette().color(QPalette::Text), QColor(200, 0, 0));
    }

    void codeWidgetsAreForStyledMessagesOnly()
    {
        const QString fence(3, QChar(0x60));
        const QString html = MessageStyling::toHtml(fence + QStringLiteral("cpp<br>int a = 1;<br>") + fence);
        MamChatWidget chat;
        chat.resize(620, 620);
        chat.setHistoryLoading(true);
        chat.appendMessage(message(QStringLiteral("styled"), html));
        auto unstyled = message(QStringLiteral("unstyled"), html, 1);
        unstyled.setStylingDisabled(true);
        chat.appendMessage(unstyled);
        MessageView notice(MessageView::System);
        notice.setPlainText(html);
        notice.setDateTime(unstyled.dateTime().addSecs(1));
        chat.appendMessage(notice);
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0) && chat.itemWidget(1) && chat.itemWidget(2));
        QCOMPARE(chat.itemWidget(0)->findChildren<CodeBlockWidget *>().size(), 1);
        QVERIFY(chat.itemWidget(1)->findChildren<CodeBlockWidget *>().isEmpty());
        QVERIFY(chat.itemWidget(2)->findChildren<CodeBlockWidget *>().isEmpty());
    }

    void fileCardsNeedNoTextAndAllowCodeBeside()
    {
        FileSharingDeviceOpener opener;
        FileSharingItem archive(QStringLiteral("application/x-7z-compressed"));
        opener.items.insert(QStringLiteral("archive"), &archive);
        MamChatWidget chat;
        chat.resize(620, 620);
        chat.setHistoryLoading(true);
        chat.setMediaOpener(&opener);
        const QString share = QStringLiteral("<share id=\"archive\"/>");
        const QString fence(3, QChar(0x60));
        chat.appendMessage(message(QStringLiteral("card"), share));
        chat.appendMessage(message(QStringLiteral("caption"), MessageStyling::toHtml(
            share + QStringLiteral("Before<br>") + fence + QStringLiteral("cpp<br>int a = 1;<br>") + fence), 1));
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0) && chat.itemWidget(1));
        // Only the card: not even the gap of an empty text above it.
        auto *card = chat.itemWidget(0)->findChild<MessagePreview *>(QStringLiteral("mamFilePreview"));
        QVERIFY(card);
        QVERIFY(chat.itemWidget(0)->findChild<ChatMessageBody *>()->isHidden());
        QTRY_COMPARE(card->y(), 0);
        // The share is out of the text, so nothing keeps that from being split.
        QVERIFY(chat.itemWidget(1)->findChild<MessagePreview *>(QStringLiteral("mamFilePreview")));
        QCOMPARE(chat.itemWidget(1)->findChildren<CodeBlockWidget *>().size(), 1);
    }

    void mediaWithoutPreviewsUsesExistingFileCards()
    {
        FileSharingDeviceOpener opener;
        FileSharingItem image(QStringLiteral("image/png"));
        image.preview_ = QImage(120, 80, QImage::Format_RGB32);
        image.preview_.fill(Qt::blue);
        FileSharingItem audio(QStringLiteral("audio/ogg"));
        audio.cached_ = false;
        audio.urlOnly_ = true;
        FileSharingItem video(QStringLiteral("video/mp4"));
        video.cached_ = false;
        video.urlOnly_ = true;
        opener.items.insert(QStringLiteral("image"), &image);
        opener.items.insert(QStringLiteral("audio"), &audio);
        opener.items.insert(QStringLiteral("video"), &video);
        MamChatWidget chat;
        chat.resize(620, 620);
        chat.setGroupChat(true);
        chat.setHistoryLoading(true);
        chat.setMediaOpener(&opener);
        chat.appendMessage(message(QStringLiteral("media"),
            QStringLiteral("<share id=\"image\" preview=\"false\"/>"
                           "<share id=\"audio\" preview=\"false\"/>"
                           "<share id=\"video\" preview=\"false\"/>")));
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        QCOMPARE(chat.itemWidget(0)->findChildren<MessagePreview *>(QStringLiteral("mamFilePreview")).size(), 3);
        QVERIFY(chat.itemWidget(0)->findChild<ChatMessageBody *>()->isHidden());
        for (const auto *item : { &image, &audio, &video }) {
            QVERIFY(item->autoLimits_.isEmpty());
            QCOMPARE(item->remoteChecks_, 0);
        }
        QCOMPARE(opener.opens, 0);
    }

    void fileCardDestination_data()
    {
        QTest::addColumn<quint64>("size");
        QTest::addColumn<bool>("askFirst");
        QTest::newRow("half") << MediaDownloadPolicy::TemporaryLimit << false;
        QTest::newRow("above-half") << (MediaDownloadPolicy::TemporaryLimit + 1) << true;
        QTest::newRow("unknown") << quint64(0) << false;
    }

    void fileCardDestination()
    {
        QFETCH(quint64, size);
        QFETCH(bool, askFirst);
        QTemporaryDir cache;
        QVERIFY(cache.isValid());
        QScopedValueRollback<QString> restore(sharingTempDir, cache.path());
        FileSharingDeviceOpener opener;
        FileSharingItem archive(QStringLiteral("application/x-7z-compressed"));
        archive.cached_ = false;
        archive.size_ = size ? std::optional<quint64>(size) : std::nullopt;
        opener.items.insert(QStringLiteral("archive"), &archive);
        MamChatWidget chat;
        chat.resize(620, 520);
        chat.setHistoryLoading(true);
        chat.setMediaOpener(&opener);
        chat.appendMessage(message(QStringLiteral("file"), QStringLiteral("<share id=\"archive\"/>")));
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        auto *card = chat.itemWidget(0)->findChild<MessagePreview *>(QStringLiteral("mamFilePreview"));
        QVERIFY(card);
        for (auto *button : card->findChildren<QToolButton *>())
            if (button->toolTip() == QStringLiteral("Open file"))
                button->click();
        QCOMPARE(opener.saves, 1);
        QCOMPARE(bool(opener.saveAsFinished), askFirst);
        QCOMPARE(opener.savePath.isEmpty(), askFirst);
        QCOMPARE(QDir(cache.path()).isEmpty(), askFirst);
        if (!size) {
            QVERIFY(opener.requestDestination);
            opener.requestDestination();
            QTRY_COMPARE(opener.saves, 2);
            QVERIFY(opener.saveAsFinished);
        }
    }

    void fileCardOpensOnlyInProfileCache()
    {
        QTemporaryDir cache;
        QVERIFY(cache.isValid());
        QScopedValueRollback<QString> restore(sharingTempDir, cache.filePath(QStringLiteral("missing")));
        FileSharingDeviceOpener opener;
        FileSharingItem archive(QStringLiteral("application/x-7z-compressed"));
        opener.items.insert(QStringLiteral("archive"), &archive);
        QString directory;
        {
            MamChatWidget chat;
            chat.resize(620, 520);
            chat.setHistoryLoading(true);
            chat.setMediaOpener(&opener);
            chat.appendMessage(message(QStringLiteral("file"), QStringLiteral("<share id=\"archive\"/>")));
            chat.show();
            QTRY_VERIFY(chat.itemWidget(0));
            auto *card = chat.itemWidget(0)->findChild<MessagePreview *>(QStringLiteral("mamFilePreview"));
            QVERIFY(card);
            QToolButton *open = nullptr;
            for (auto *button : card->findChildren<QToolButton *>())
                if (button->toolTip() == QStringLiteral("Open file"))
                    open = button;
            QVERIFY(open);
            open->click();
            QCOMPARE(opener.saves, 0);
            sharingTempDir = cache.path();
            open->click();
            QCOMPARE(opener.saves, 1);
            QCOMPARE(QFileInfo(opener.savePath).fileName(), archive.displayName());
            directory = QFileInfo(opener.savePath).absolutePath();
            QVERIFY(QFileInfo(directory).isDir());
            QCOMPARE(QFileInfo(directory).absolutePath(), cache.path());
        }
        QVERIFY(!QFileInfo::exists(directory));
    }

    void fileCardContextMenuCopiesRemoteLinkAndSavedPath()
    {
        FileSharingDeviceOpener opener;
        FileSharingItem archive(QStringLiteral("application/x-7z-compressed"));
        const QUrl originalLink(QStringLiteral("https://example.org/archive.7z?token=one%2Ftwo#decrypt-key"));
        archive.source_ = originalLink;
        opener.items.insert(QStringLiteral("archive"), &archive);

        MamChatWidget chat;
        chat.resize(620, 520);
        chat.setHistoryLoading(true);
        chat.setMediaOpener(&opener);
        chat.appendMessage(message(QStringLiteral("file"), QStringLiteral("<share id=\"archive\"/>")));
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        auto *card = chat.itemWidget(0)->findChild<MessagePreview *>(QStringLiteral("mamFilePreview"));
        QVERIFY(card);
        auto *title = card->findChild<QLabel *>(QStringLiteral("previewTitle"));
        QVERIFY(title);

        const auto action = [](QMenu *menu, const QString &name) -> QAction * {
            for (auto *entry : menu->actions())
                if (entry->objectName() == name)
                    return entry;
            return nullptr;
        };
        const auto openMenu = [&](QWidget *target) {
            QContextMenuEvent event(QContextMenuEvent::Mouse, QPoint(3, 3),
                                    target->mapToGlobal(QPoint(3, 3)));
            QApplication::sendEvent(target, &event);
            return std::unique_ptr<QMenu>(chat.findChild<QMenu *>(QStringLiteral("mamMessageContextMenu")));
        };

        // Right-click on the file name gets a direct URL, never the internal
        // share: address. No local path is offered before Save As.
        {
            auto menu = openMenu(title);
            QVERIFY(menu);
            QVERIFY(action(menu.get(), QStringLiteral("mamCopyMessage")));
            auto *copyLink = action(menu.get(), QStringLiteral("mamCopyFileLink"));
            QVERIFY(copyLink);
            QVERIFY(!action(menu.get(), QStringLiteral("mamCopyFilePath")));
            QApplication::clipboard()->clear();
            copyLink->trigger();
            QCOMPARE(QApplication::clipboard()->text(), originalLink.toString(QUrl::FullyEncoded));
        }
        for (auto *button : card->findChildren<QToolButton *>())
            QVERIFY(button->toolTip() != QStringLiteral("Copy file path"));

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString saved = dir.filePath(QStringLiteral("my archive 1.7z"));
        QFile file(saved);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write("saved bytes"), qint64(11));
        file.close();
        QToolButton *download = nullptr;
        for (auto *button : card->findChildren<QToolButton *>())
            if (button->toolTip() == QStringLiteral("Download file"))
                download = button;
        QVERIFY(download);
        download->click();
        QVERIFY(bool(opener.saveAsFinished));
        QVERIFY(bool(opener.saveAsProgress));
        auto *pending = card->findChild<QLabel *>(QStringLiteral("mamFileStatus"));
        QVERIFY(pending);
        auto *indicator = card->findChild<QWidget *>(QStringLiteral("mamFileTransfer"));
        QVERIFY(indicator);
        QVERIFY(!indicator->isHidden());
        opener.saveAsProgress(-1);
        QCOMPARE(indicator->accessibleName(), QStringLiteral("Downloading…"));
        opener.saveAsProgress(0.5);
        QCOMPARE(pending->text(), QStringLiteral("Downloading: 50%"));
        opener.saveAsProgress(1);
        QCOMPARE(indicator->accessibleName(), QStringLiteral("Saving…"));
        QCOMPARE(pending->text(), QStringLiteral("Saving…"));
        opener.saveAsFinished({}, QStringLiteral("Commit failed"));
        QCOMPARE(pending->text(), QStringLiteral("Commit failed"));
        QVERIFY(indicator->isHidden());
        QVERIFY(download->isEnabled());
        download->click();
        opener.saveAsFinished(saved, {});
        QVERIFY(!indicator->isHidden());
        QCOMPARE(indicator->accessibleName(), QStringLiteral("Download complete"));

        // Save As makes Copy file path available in the same materialized row,
        // including from a context click on a control rather than the title.
        card = chat.itemWidget(0)->findChild<MessagePreview *>(QStringLiteral("mamFilePreview"));
        QVERIFY(card);
        auto *status = card->findChild<QLabel *>(QStringLiteral("mamFileStatus"));
        QVERIFY(status);
        QCOMPARE(status->text(), QStringLiteral("Saved to %1").arg(saved));
        {
            auto menu = openMenu(status);
            QVERIFY(menu);
            auto *copyLink = action(menu.get(), QStringLiteral("mamCopyFileLink"));
            auto *copyPath = action(menu.get(), QStringLiteral("mamCopyFilePath"));
            QVERIFY(copyLink);
            QVERIFY(copyPath);
            QCOMPARE(menu->actions().indexOf(copyPath), menu->actions().indexOf(copyLink) + 1);
            copyPath->trigger();
            QCOMPARE(QApplication::clipboard()->text(), saved);
        }

        // Intercept the actual desktop handoff without launching an external application.
        QToolButton *open = nullptr;
        for (auto *button : card->findChildren<QToolButton *>())
            if (button->toolTip() == QStringLiteral("Open file"))
                open = button;
        QVERIFY(open);
        LocalFileReceiver receiver;
        QDesktopServices::setUrlHandler(QStringLiteral("file"), &receiver, "record");
        open->click();
        QDesktopServices::unsetUrlHandler(QStringLiteral("file"));
        QCOMPARE(receiver.opened.toLocalFile(), saved);
        QVERIFY(receiver.opened.toEncoded().endsWith("my%20archive%201.7z"));

        // Jingle-only shares have no transferable direct URL. They must not
        // expose the internal share: lookup key as a Copy file link action.
        FileSharingItem jingleOnly(QStringLiteral("application/x-7z-compressed"));
        jingleOnly.source_ = QUrl();
        opener.items.insert(QStringLiteral("jingle"), &jingleOnly);
        chat.appendMessage(message(QStringLiteral("jingle"), QStringLiteral("<share id=\"jingle\"/>"), 1));
        QTRY_VERIFY(chat.itemWidget(1));
        auto *jingleCard = chat.itemWidget(1)->findChild<MessagePreview *>(QStringLiteral("mamFilePreview"));
        QVERIFY(jingleCard);
        auto *jingleTitle = jingleCard->findChild<QLabel *>(QStringLiteral("previewTitle"));
        QVERIFY(jingleTitle);
        auto menu = openMenu(jingleTitle);
        QVERIFY(menu);
        QVERIFY(action(menu.get(), QStringLiteral("mamCopyMessage")));
        QVERIFY(!action(menu.get(), QStringLiteral("mamCopyFileLink")));
        QVERIFY(!action(menu.get(), QStringLiteral("mamCopyFilePath")));
    }

    void themeStylesEveryPieceOfMessageText()
    {
        MamChatWidget chat;
        chat.resize(620, 620);
        chat.setHistoryLoading(true);
        NativeChatTheme theme { QStringLiteral("styled"), QStringLiteral("Styled"), 0, 4, {} };
        theme.styleSheet = QStringLiteral("QTextEdit#mamBody { padding-left: 7px; }");
        chat.setTheme(theme);
        chat.appendMessage(message(QStringLiteral("m"),
                                   proseAroundFencedCode(QStringLiteral("cpp"), { QStringLiteral("int a = 1;") })));
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        const auto prose = chat.itemWidget(0)->findChildren<ChatMessageText *>(QStringLiteral("mamBody"));
        QCOMPARE(prose.size(), 2);
        QTRY_VERIFY(prose.first()->contentsMargins().left() >= 7);
        QTRY_COMPARE(prose.last()->contentsMargins().left(), prose.first()->contentsMargins().left());
    }

    void embeddedDataImagesAreProcessedOnce()
    {
        QImage source(119, 220, QImage::Format_RGB32);
        source.fill(Qt::white);
        QByteArray jpeg;
        QBuffer buffer(&jpeg);
        QVERIFY(buffer.open(QIODevice::WriteOnly));
        QVERIFY(source.save(&buffer, "JPEG"));
        const auto imageTag = QStringLiteral("<img alt=\"img\" src=\"data:image/jpeg;base64,%1\"/>")
                                  .arg(QString::fromLatin1(jpeg.toBase64()));
        // XHTML-IM is serialized into a span with its namespace. The first
        // image starts beyond the length of the generated resource name.
        const auto prefix = QStringLiteral("<span xmlns=\"http://www.w3.org/1999/xhtml\">\n<br/>\n");
        const auto html = prefix + imageTag + QStringLiteral("</span>");

        ChatMessageBody body;
        body.setRichText(html, {});
        auto *doc = body.text()->document();
        auto image = doc->find(QString(QChar::ObjectReplacementCharacter));
        QVERIFY(!image.isNull());
        QVERIFY(image.charFormat().isImageFormat());
        QVERIFY(!body.text()->isHidden());
        const QUrl resource(image.charFormat().toImageFormat().name());
        QCOMPARE(doc->resource(QTextDocument::ImageResource, resource).value<QImage>().size(), source.size());
        QVERIFY(body.text()->heightForWidth(300) >= source.height());

        // Rewriting and removing tags must not skip or revisit later images.
        QTextDocument multiple;
        PsiRichText::setText(&multiple, prefix + imageTag
            + QStringLiteral("<img src=\"file:///psi-forbidden-image.png\"/>") + imageTag + QStringLiteral("</span>"));
        QTextCursor cursor(&multiple);
        int count = 0;
        while (!(cursor = multiple.find(QString(QChar::ObjectReplacementCharacter), cursor)).isNull()) {
            QVERIFY(cursor.charFormat().isImageFormat());
            const QUrl url(cursor.charFormat().toImageFormat().name());
            QCOMPARE(multiple.resource(QTextDocument::ImageResource, url).value<QImage>().size(), source.size());
            ++count;
        }
        QCOMPARE(count, 2);
    }

    void bodyAppliesItsOptionsToEveryPart()
    {
        const QString fence(3, QChar(0x60));
        const QString code = fence + QStringLiteral("cpp<br>int a = 1;<br>") + fence;
        QPixmap pixmap(8, 8);
        pixmap.fill(Qt::red);
        const QString image = QStringLiteral("<img src=\"test:icon\" width=\"8\" height=\"8\"/>");

        ChatMessageBody body;
        ChatMessageBody::RichTextOptions options;
        options.inlineImages.insert(QStringLiteral("test:icon"), pixmap);
        body.setRichText(MessageStyling::toHtml(image + QStringLiteral(" Head<br>") + code + QStringLiteral("<br>")
                                                + image + QStringLiteral(" Tail")), options);
        QCOMPARE(body.prose().size(), 2);
        QCOMPARE(body.codeBlocks().size(), 1);
        const QUrl icon(QStringLiteral("test:icon"));
        QVERIFY(body.prose().at(0)->document()->resource(QTextDocument::ImageResource, icon).isValid());
        QVERIFY(body.prose().at(1)->document()->resource(QTextDocument::ImageResource, icon).isValid());
        // A document staying whole has its images, too.
        body.setRichText(image + QStringLiteral(" Without any code"), options);
        QVERIFY(body.text()->document()->resource(QTextDocument::ImageResource, icon).isValid());

        // Without styling, a marker is just text in every part.
        const QString quotes = MessageStyling::toHtml(QStringLiteral("&gt; one<br>") + code
                                                      + QStringLiteral("<br>&gt; two"));
        ChatMessageBody::RichTextOptions unstyled;
        unstyled.quoteStyling = false;
        body.setRichText(quotes, unstyled);
        QCOMPARE(body.prose().size(), 2);
        QCOMPARE(body.prose().at(0)->toPlainText(), QStringLiteral("> one"));
        QCOMPARE(body.prose().at(1)->toPlainText(), QStringLiteral("> two"));
        ChatMessageBody::RichTextOptions whole;
        whole.splitCode = false;
        body.setRichText(quotes, whole);
        QVERIFY(body.codeBlocks().isEmpty());
        QCOMPARE(body.prose().size(), 1);
        QVERIFY(body.text()->isQuotedBlock(body.text()->document()->begin()));

        // Code alone measures by that code, not by the document it came from.
        ChatMessageBody::RichTextOptions trusted;
        trusted.messageEncrypted = true;
        trusted.verifiedOmemo = true;
        body.setRichText(MessageStyling::toHtml(code), trusted);
        QCOMPARE(body.codeBlocks().size(), 1);
        QCOMPARE(body.naturalWidth(), body.codeBlocks().first()->naturalWidth());
        body.setPlainText(QStringLiteral("A very long line of text that is wider than the code would ever need to be"));
        QVERIFY(body.codeBlocks().isEmpty());
        QCOMPARE(body.naturalWidth(), body.text()->naturalWidth());

        // Code gets the provenance of its message: a trusted one needs no risk checkbox.
        body.setRichText(MessageStyling::toHtml(code), trusted);
        auto *block = body.codeBlocks().first();
        QAction run(QStringLiteral("Execute"), block);
        block->setRunAction(&run);
        bool asked = false;
        bool riskCheckbox = true;
        QTimer::singleShot(0, block, [&] {
            if (auto *dialog = qobject_cast<QMessageBox *>(QApplication::activeModalWidget())) {
                asked = true;
                riskCheckbox = dialog->checkBox() != nullptr;
                dialog->button(QMessageBox::Cancel)->click();
            }
        });
        block->runAction()->trigger();
        QVERIFY(asked);
        QVERIFY(!riskCheckbox);
    }

    void fencedCodeTrimsOnlyTheEndOfTheMessage()
    {
        const QString fence(3, QChar(0x60));
        const QString code = fence + QStringLiteral("txt<br>one<br><br>three<br>") + fence;
        ChatMessageBody body;
        const auto render = [&body](const QString &html) {
            body.setRichText(MessageStyling::toHtml(html), {});
        };

        // Trailing whitespace belongs to the message, not to a new prose
        // widget. Blank lines inside code must remain untouched.
        render(code + QStringLiteral("<br><br>   <br>"));
        QCOMPARE(body.codeBlocks().size(), 1);
        QCOMPARE(body.codeBlocks().first()->code(), QStringLiteral("one\n\nthree"));
        QCOMPARE(body.prose().size(), 1);
        QVERIFY(body.text()->isHidden());
        QCOMPARE(body.naturalWidth(), body.codeBlocks().first()->naturalWidth());

        render(QStringLiteral("before<br>") + code + QStringLiteral("<br><br>   <br>"));
        QCOMPARE(body.codeBlocks().size(), 1);
        QCOMPARE(body.prose().size(), 1);
        QCOMPARE(body.prose().first()->toPlainText(), QStringLiteral("before"));
        QVERIFY(!body.text()->isHidden());

        // Only the newline separating the fence from the next widget is
        // consumed. Subsequent whitespace is still ordinary prose.
        render(QStringLiteral("before<br>") + code + QStringLiteral("<br><br>after<br><br> "));
        QCOMPARE(body.codeBlocks().size(), 1);
        QCOMPARE(body.prose().size(), 2);
        QVERIFY(body.prose().last()->toPlainText().contains(QStringLiteral("after")));
        render(code + QStringLiteral("<br><br><br>") + code);
        QCOMPARE(body.codeBlocks().size(), 2);
        QCOMPARE(body.prose().size(), 2);
        QVERIFY(body.text()->isHidden());
        QVERIFY(!body.prose().last()->isHidden());

        // A closing fence must end its line. A suffix on the same line
        // cannot terminate the code block, even if a newline follows it.
        render(fence + QStringLiteral("txt<br>one<br>") + fence + QStringLiteral("suffix<br>after"));
        QVERIFY(body.codeBlocks().isEmpty());
        render(fence + QStringLiteral("txt<br>one<br>") + fence + QStringLiteral(" <br>after"));
        QVERIFY(body.codeBlocks().isEmpty());

        // No leftover whitespace-only text widget, even without code.
        render(QStringLiteral("  <br>  <br> "));
        QVERIFY(body.text()->isHidden());
        body.setPlainText(QStringLiteral("  \n\t  "));
        QVERIFY(body.text()->isHidden());
        body.setPlainText(QStringLiteral("  retained  \n\t  "));
        QVERIFY(!body.text()->isHidden());
        QCOMPARE(body.text()->toPlainText(), QStringLiteral("  retained"));
    }

    void onlyDocumentsWithoutForeignObjectsAreSplit()
    {
        const QString fence(3, QChar(0x60));
        const QString code = fence + QStringLiteral("cpp<br>int a = 1;<br>") + fence;
        FileSharingDeviceOpener opener;
        FileSharingItem cached(QStringLiteral("image/png"));
        cached.cached_ = true;
        cached.preview_ = QImage(60, 40, QImage::Format_RGB32);
        cached.preview_.fill(Qt::green);
        FileSharingItem downloading(QStringLiteral("image/png"));
        FileSharingItem audio(QStringLiteral("audio/ogg"));
        opener.items.insert(QStringLiteral("cached"), &cached);
        opener.items.insert(QStringLiteral("downloading"), &downloading);
        opener.items.insert(QStringLiteral("audio"), &audio);
        const auto parts = [&](const QString &html, const QStringList &allowed = {}) {
            ChatMessageText text;
            text.setMediaOpener(&opener);
            text.setRichText(MessageStyling::toHtml(html));
            return PsiRichText::splitCodeBlocks(text.document(), allowed).size();
        };
        QCOMPARE(parts(QStringLiteral("Before<br>") + code + QStringLiteral("<br>After")), 3);
        QCOMPARE(parts(code), 1);
        QCOMPARE(parts(QStringLiteral("No fence at all")), 0);

        const QString icon = QStringLiteral("<img src=\"psi-icon:a\" width=\"10\" height=\"10\"/> Head<br>") + code;
        QCOMPARE(parts(icon), 0);
        QCOMPARE(parts(icon, { QStringLiteral("psi-icon:a") }), 2);
        // The resource name decides, not any text in the tag.
        const QString otherIcon
            = QStringLiteral("<img src=\"psi-icon:b\" title=\"psi-icon:a\" width=\"10\" height=\"10\"/> Head<br>");
        QCOMPARE(parts(otherIcon + code, { QStringLiteral("psi-icon:a") }), 0);
        QCOMPARE(parts(QStringLiteral("<share id=\"cached\"/><br>") + code), 0);
        QCOMPARE(parts(QStringLiteral("<share id=\"downloading\"/><br>") + code), 0);
        QCOMPARE(parts(QStringLiteral("<share id=\"audio\"/><br>") + code), 0);
        // A share that created nothing cannot lose anything either.
        QCOMPARE(parts(QStringLiteral("<share id=\"unknown\"/>Head<br>") + code), 2);
    }

    void pressTakenByAnEventFilterIsNotAPlainClick()
    {
        // As a media player's control does: it takes the press, not the release.
        class PressFilter final : public QObject {
        protected:
            bool eventFilter(QObject *, QEvent *event) override { return event->type() == QEvent::MouseButtonPress; }
        };
        ChatMessageText text;
        text.setRichText(QStringLiteral("Some text"));
        text.resize(200, 80);
        text.show();
        QVERIFY(QTest::qWaitForWindowExposed(&text));
        QSignalSpy clicked(&text, &ChatMessageText::plainClicked);
        const QPoint point(4, text.fontMetrics().height() / 2);
        QTest::mouseClick(text.viewport(), Qt::LeftButton, Qt::NoModifier, point);
        QCOMPARE(clicked.size(), 1);
        PressFilter filter;
        text.viewport()->installEventFilter(&filter);
        QTest::mouseClick(text.viewport(), Qt::LeftButton, Qt::NoModifier, point);
        QTest::mouseClick(text.viewport(), Qt::LeftButton, Qt::NoModifier, point);
        QCOMPARE(clicked.size(), 1);
    }

    void standaloneEmojiFitTheMessageRow()
    {
        MamChatWidget list;
        list.setHistoryLoading(true);
        list.resize(480, 500);
        list.setTheme(NativeChatThemes::instance()->theme(QStringLiteral("classic")));
        const auto tree = QStringLiteral(R"(<icon text="🎄" type="smiley">)");
        list.appendMessage(message(QStringLiteral("one"), tree));
        list.appendMessage(message(QStringLiteral("two"), tree + tree, 1));
        list.show();
        QTRY_VERIFY(list.itemWidget(0) && list.itemWidget(1));
        for (int i : { 0, 1 }) {
            auto *body = list.itemWidget(i)->findChild<ChatMessageText *>(QStringLiteral("mamBody"));
            QVERIFY(body);
            const auto match = body->document()->find(QStringLiteral("🎄"));
            QVERIFY(!match.isNull());
            const auto base = body->font();
            if (base.pointSizeF() > 0)
                QCOMPARE(match.charFormat().fontPointSize(), base.pointSizeF() * (3 - i));
            else
                QCOMPARE(match.charFormat().font().pixelSize(), base.pixelSize() * (3 - i));
            QTRY_VERIFY(body->height() >= body->document()->size().height());
        }
    }

    void unicodeEmojiShareTheMessageTextBaseline()
    {
        ChatMessageText text;
        auto font = text.font();
        font.setPointSizeF(10);
        text.synchronizeBaseFont(font);
        text.setRichText(QStringLiteral("<icon text=\"📩\" type=\"smiley\"> -&gt; <icon text=\"🚤\" type=\"smiley\"> "
                                        "-&gt; <icon text=\"🚢\" type=\"smiley\"> -&gt; <icon text=\"🚜\" type=\"smiley\">"));
        QCOMPARE(text.toPlainText(), QStringLiteral("📩 -> 🚤 -> 🚢 -> 🚜"));
        text.show();
        for (int points : { 10, 15 }) {
            font.setPointSizeF(points);
            text.synchronizeBaseFont(font);
            const auto emoji = text.document()->find(QStringLiteral("🚢")).charFormat();
            QCOMPARE(emoji.objectType(), int(QTextFormat::NoObject));
            QCOMPARE(emoji.verticalAlignment(), QTextCharFormat::AlignNormal);
            QCOMPARE(emoji.fontPointSize(), points * 1.3);
            QCOMPARE(text.document()->find(QStringLiteral("->")).charFormat().fontPointSize(), qreal(points));
            const int width = 480;
            text.resize(width, text.heightForWidth(width));
            QVERIFY(text.height() >= text.document()->size().height());
        }
    }

    void inlineSmileyTooltipsFollowRenderedObjectsOnRepeatedHover()
    {
        ChatMessageText text;
        text.resize(340, 100);
        text.setRichText(QStringLiteral("Before "
            "<icon name=\"test/smile\" text=\":-)\" type=\"smiley\">"
            "<icon name=\"test/smile\" text=\":-)\" type=\"smiley\">"
            "<icon name=\"test/smile\" text=\":(\" type=\"smiley\"> After"));
        text.show();
        QVERIFY(QTest::qWaitForWindowExposed(&text));

        QVector<QPoint> points;
        QTextCursor search(text.document());
        for (;;) {
            search = text.document()->find(QString(QChar::ObjectReplacementCharacter), search);
            if (search.isNull())
                break;
            QTextCursor cursor(text.document());
            cursor.setPosition(search.selectionStart());
            const QTextCharFormat format = search.charFormat();
            auto *handler = text.document()->documentLayout()->handlerForObject(format.objectType());
            QVERIFY(handler);
            const QSizeF size = handler->intrinsicSize(text.document(), cursor.position(), format);
            const QPoint point = text.cursorRect(cursor).topLeft()
                + QPoint(qMax(1, int(size.width() / 2)), qMax(1, int(size.height() / 2)));
            QVERIFY(text.viewport()->rect().contains(point));
            points.append(point);
        }
        QCOMPARE(points.size(), 3);
        // The first two icons may share one QTextFragment; each still owns
        // its own hit rectangle and tooltip.
        const QStringList expected { QStringLiteral(":-)"), QStringLiteral(":-)"), QStringLiteral(":(") };
        for (const int index : { 0, 1, 2, 0, 2 }) {
            const auto format = text.objectAt(points.at(index));
            QVERIFY(format);
            QCOMPARE(format->toolTip(), expected.at(index));

            QHelpEvent help(QEvent::ToolTip, points.at(index), text.viewport()->mapToGlobal(points.at(index)));
            help.ignore();
            QApplication::sendEvent(text.viewport(), &help);
            QVERIFY(help.isAccepted());
        }

        // Ordinary text must not be mistaken for the nearby icon.
        QTextCursor ordinary = text.document()->find(QStringLiteral("Before"));
        QVERIFY(!ordinary.isNull());
        QVERIFY(!text.objectAt(text.cursorRect(ordinary).center()));
    }

    void imageHitTestUsesTheDrawnSize()
    {
        ChatMessageText text;
        text.resize(300, 120);
        QImage picture(600, 400, QImage::Format_RGB32);
        picture.fill(Qt::green);
        text.document()->addResource(QTextDocument::ImageResource, QUrl(QStringLiteral("test:picture")), picture);
        QTextImageFormat format;
        format.setName(QStringLiteral("test:picture"));
        QTextCursor(text.document()).insertImage(format);
        text.setMaximumImageHeight(60); // Drawn at 90x60, without a size of its own in the format.
        text.show();
        QVERIFY(QTest::qWaitForWindowExposed(&text));
        QVERIFY(text.imageAt(QPoint(45, 30)));
        QVERIFY(!text.imageAt(QPoint(120, 30)));
        QVERIFY(!text.imageAt(QPoint(45, 90)));
        // The image claims a click on it, and only there.
        QSignalSpy clicked(&text, &ChatMessageText::plainClicked);
        QTest::mouseClick(text.viewport(), Qt::LeftButton, Qt::NoModifier, QPoint(45, 30));
        QCOMPARE(clicked.size(), 0);
        QTest::mouseClick(text.viewport(), Qt::LeftButton, Qt::NoModifier, QPoint(120, 30));
        QCOMPARE(clicked.size(), 1);
    }

    void quotedImageOpensItsViewerInsteadOfActivatingThePreview()
    {
        QTemporaryDir cache;
        QVERIFY(cache.isValid());
        const QString path = cache.filePath(QStringLiteral("original.png"));
        QImage original(1200, 800, QImage::Format_RGB32);
        original.fill(Qt::red);
        QVERIFY(original.save(path));
        FileSharingDeviceOpener opener;
        FileSharingItem item(QStringLiteral("image/png"));
        item.cachedPath_ = path;
        item.preview_ = QImage(600, 400, QImage::Format_RGB32);
        item.preview_.fill(Qt::blue);
        opener.items.insert(QStringLiteral("photo"), &item);

        MamChatWidget chat;
        chat.resize(560, 700);
        chat.setHistoryLoading(true);
        chat.setMediaOpener(&opener);
        auto quoted = message(QStringLiteral("original"), QStringLiteral("<share id=\"photo\"/>"));
        quoted.setReactionTargetId(QStringLiteral("original-id"));
        chat.appendMessage(quoted);
        auto reply = message(QStringLiteral("reply"), QStringLiteral("Answer"), 1, true);
        reply.setReply({ QStringLiteral("original-id"), {}, QStringLiteral("Peer"), QStringLiteral("fallback") });
        chat.appendMessage(reply);
        chat.show();
        QTRY_VERIFY(chat.itemWidget(1));
        auto *preview = chat.itemWidget(1)->findChild<MessagePreview *>(QStringLiteral("mamReplyPreview"));
        QVERIFY(preview && preview->property("replyResolved").toBool());
        auto *text = preview->findChild<ChatMessageText *>(QStringLiteral("previewText"));
        QVERIFY(text);
        QTRY_VERIFY(text->viewport()->isVisible());

        const auto viewerWindow = []() -> MediaViewer * {
            for (auto *widget : QApplication::topLevelWidgets())
                if (widget->isVisible() && widget->objectName() == QLatin1String("imageViewer"))
                    return qobject_cast<MediaViewer *>(widget);
            return nullptr;
        };
        // Collapsed, the thumbnail is as high as three lines, keeping its 3:2 aspect.
        const int thumbnailHeight = 3 * preview->fontMetrics().lineSpacing();
        const int thumbnailWidth = thumbnailHeight * 3 / 2;
        QSignalSpy activated(preview, &MessagePreview::activated);
        QTest::mouseClick(text->viewport(), Qt::LeftButton, Qt::NoModifier,
                          QPoint(thumbnailWidth / 2, thumbnailHeight / 2));
        QTRY_VERIFY(viewerWindow());
        // The original of the quoted message: the share is not in the reply's own markup.
        QVERIFY(viewerWindow()->displayedImageRect().width() > 600);
        QCOMPARE(activated.size(), 0);
        viewerWindow()->close();
        QCoreApplication::processEvents();

        // Beside the thumbnail is the quote itself, even within the image's natural size.
        QTest::mouseClick(text->viewport(), Qt::LeftButton, Qt::NoModifier,
                          QPoint(thumbnailWidth + 40, thumbnailHeight / 2));
        QCOMPARE(activated.size(), 1);
        QVERIFY(!viewerWindow());
    }

    void quotedMediaPlayerIsNotAPlainClickSurface()
    {
        FileSharingDeviceOpener opener;
        FileSharingItem audio(QStringLiteral("audio/ogg"));
        opener.items.insert(QStringLiteral("audio"), &audio);
        QWidget window;
        auto *layout = new QVBoxLayout(&window);
        auto *preview = new MessagePreview(Qt::gray, {}, &window);
        layout->addWidget(preview);
        layout->addStretch();
        preview->setMediaOpener(&opener);
        preview->setRichContent(QStringLiteral("Author"), QStringLiteral("<share id=\"audio\"/>"));
        preview->setActivatable(true);
        window.resize(600, 300);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *text = preview->findChild<ChatMessageText *>(QStringLiteral("previewText"));
        QTRY_VERIFY(text->height() > 0);
        // The corner of the player, away from its controls: they take the press themselves.
        const QPoint surface(2, 2);
        QVERIFY(text->objectAt(surface));
        QSignalSpy activated(preview, &MessagePreview::activated);
        QTest::mouseClick(text->viewport(), Qt::LeftButton, Qt::NoModifier, surface);
        QCOMPARE(activated.size(), 0);
        // The title beside it stays the way to the quoted message.
        QTest::mouseClick(preview->findChild<QLabel *>(QStringLiteral("previewTitle")), Qt::LeftButton);
        QCOMPARE(activated.size(), 1);
    }

    void wheelOverReplyPreviewTextScrollsTimeline()
    {
        MamChatWidget chat;
        chat.resize(550, 300);
        chat.setHistoryLoading(true);
        QStringList sourceLines;
        for (int i = 0; i < 55; ++i)
            sourceLines << QStringLiteral("int value_%1 = %1;").arg(i);
        auto reply = message(QStringLiteral("reply"), QStringLiteral("Answer"), 0, true);
        reply.setReply({ QStringLiteral("original-id"), {}, QStringLiteral("Peer"), QStringLiteral("fallback") });
        chat.appendMessage(reply);
        auto original = message(QStringLiteral("original"),
                                proseAroundFencedCode(QStringLiteral("cpp"), sourceLines), 1);
        original.setReactionTargetId(QStringLiteral("original-id"));
        chat.appendMessage(original);
        for (int i = 0; i < 30; ++i)
            chat.appendMessage(message(QString::number(i), QStringLiteral("Message text"), i + 2));
        chat.show();

        const auto wheelMovesTimeline = [&chat] {
            chat.scrollToIndex(0, MamChatWidget::Alignment::Top);
            QTRY_VERIFY_WITH_TIMEOUT(chat.verticalScrollBar()->value() == 0 && chat.itemWidget(0), 2000);
            auto *preview = chat.itemWidget(0)->findChild<MessagePreview *>(QStringLiteral("mamReplyPreview"));
            auto *text = preview->findChild<ChatMessageText *>(QStringLiteral("previewText"));
            QWheelEvent wheel(QPointF(4, 4), QPointF(text->viewport()->mapToGlobal(QPoint(4, 4))),
                              QPoint(), QPoint(0, -120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QApplication::sendEvent(text->viewport(), &wheel);
            QTRY_VERIFY_WITH_TIMEOUT(chat.verticalScrollBar()->value() > 0, 2000);
            // Everything the preview contains stays at its place.
            QCOMPARE(preview->findChild<QWidget *>(QStringLiteral("previewContent"))->y(), 0);
        };
        wheelMovesTimeline();
        if (QTest::currentTestFailed())
            return;
        auto *preview = chat.itemWidget(0)->findChild<MessagePreview *>(QStringLiteral("mamReplyPreview"));
        QTest::mouseClick(preview->findChild<LinkButton *>(QStringLiteral("previewShowMore")), Qt::LeftButton);
        QVERIFY(preview->isExpanded());
        wheelMovesTimeline();
    }

    void previewFollowsTheHeightOfItsParts()
    {
        QWidget window;
        window.resize(600, 500);
        auto *layout = new QVBoxLayout(&window);
        auto *preview = new MessagePreview(Qt::gray, {}, &window);
        layout->addWidget(preview);
        layout->addStretch();
        const QString json = QStringLiteral("{&quot;a&quot;:1,&quot;b&quot;:{&quot;c&quot;:2,&quot;d&quot;:[1,2,3]}}");
        preview->setRichContent(QStringLiteral("Author"), proseAroundFencedCode(QStringLiteral("json"), { json }));
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *code = preview->findChild<CodeBlockWidget *>();
        auto *clip = preview->findChild<QWidget *>(QStringLiteral("previewClip"));
        auto *more = preview->findChild<LinkButton *>(QStringLiteral("previewShowMore"));
        auto *text = preview->findChild<ChatMessageText *>(QStringLiteral("previewText"));
        QVERIFY(code && clip && more && text);
        QTRY_VERIFY(more->isVisible());
        QTest::mouseClick(more, Qt::LeftButton);
        QVERIFY(preview->isExpanded());
        QTRY_VERIFY(clip->height() > code->height());
        // Let the window finish laying out the expansion: a pending resize would update the preview too.
        QTRY_VERIFY(preview->rect().contains(QRect(clip->mapTo(preview, QPoint()), clip->size())));
        const int expanded = clip->height();
        const int codeHeight = code->height();

        // A part changes its height by itself: nothing resizes the preview for it.
        code->formatAction()->setChecked(true);
        QVERIFY(code->editor()->document()->blockCount() > 1);
        QTRY_VERIFY(code->sizeHint().height() > codeHeight && code->height() == code->sizeHint().height());
        QTRY_COMPARE(clip->height(), expanded + code->height() - codeHeight);

        // As does media that arrives after the text.
        const int beforeMedia = clip->height();
        QImage picture(60, 90, QImage::Format_RGB32);
        picture.fill(Qt::green);
        text->document()->addResource(QTextDocument::ImageResource, QUrl(QStringLiteral("test:picture")), picture);
        QTextImageFormat format;
        format.setName(QStringLiteral("test:picture"));
        QTextCursor(text->document()).insertImage(format);
        QTRY_VERIFY(clip->height() >= beforeMedia + 90 - text->fontMetrics().height());
    }

    void previewOfCodeAloneHasNoEmptyTextAboveIt()
    {
        QWidget window;
        window.resize(600, 500);
        auto *layout = new QVBoxLayout(&window);
        auto *preview = new MessagePreview(Qt::gray, {}, &window);
        layout->addWidget(preview);
        layout->addStretch();
        const QString fence(3, QChar(0x60));
        const QString source = QStringLiteral("int a = 1;<br>").repeated(8);
        preview->setRichContent(QStringLiteral("Author"),
                                MessageStyling::toHtml(fence + QStringLiteral("cpp<br>") + source + fence));
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto *text = preview->findChild<ChatMessageText *>(QStringLiteral("previewText"));
        auto *code = preview->findChild<CodeBlockWidget *>();
        auto *clip = preview->findChild<QWidget *>(QStringLiteral("previewClip"));
        auto *more = preview->findChild<LinkButton *>(QStringLiteral("previewShowMore"));
        QVERIFY(text && code && clip && more);
        QVERIFY(text->isHidden());
        QVERIFY(text->toPlainText().isEmpty()); // It does not keep a second copy of the code.
        QTRY_VERIFY(more->isVisible());
        QTest::mouseClick(more, Qt::LeftButton);
        QTRY_COMPARE(clip->height(), code->sizeHint().height());
        QTRY_COMPARE(code->y(), 0);

        // Other content brings the text back, without the code.
        preview->setContent(QStringLiteral("Author"), QStringLiteral("Just text"));
        QVERIFY(!text->isHidden());
        QVERIFY(preview->findChildren<CodeBlockWidget *>().isEmpty());
    }

    void codeQuotedFromALateTargetKeepsTheMessageMenu()
    {
        MamChatWidget chat;
        chat.resize(550, 420);
        chat.setHistoryLoading(true);
        chat.setQuoteColor(QColor("#707070"));
        auto reply = message(QStringLiteral("reply"), QStringLiteral("Answer"), 100, true);
        reply.setReply({ QStringLiteral("origin"), {}, QStringLiteral("Peer"), QStringLiteral("old fallback") });
        chat.appendMessage(reply);
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        auto *preview = chat.itemWidget(0)->findChild<MessagePreview *>(QStringLiteral("mamReplyPreview"));
        QVERIFY(preview && preview->findChildren<CodeBlockWidget *>().isEmpty());

        // Only now does the preview create its code and additional prose widgets.
        auto original = message(QStringLiteral("client"),
                                proseAroundFencedCode(QStringLiteral("cpp"), { QStringLiteral("int a = 1;") }));
        original.setUserId(QStringLiteral("peer@example.org/phone"));
        original.setReactionTargetId(QStringLiteral("origin"));
        chat.prependArchivePage({ qMakePair(QStringLiteral("archive-original"), original) });
        QTRY_VERIFY(!preview->findChildren<CodeBlockWidget *>().isEmpty());
        auto *code = preview->findChild<CodeBlockWidget *>();
        auto *prose = preview->findChildren<ChatMessageText *>(QStringLiteral("previewText")).last();
        QVERIFY(prose != preview->findChild<ChatMessageText *>(QStringLiteral("previewText")));
        // Nothing has changed the palette since this part was created.
        QCOMPARE(prose->palette().color(QPalette::Text), QColor("#707070"));

        QVERIFY(opensMessageMenu(chat, prose->viewport()));
        QVERIFY(opensMessageMenu(chat, code->editor()->viewport()));
    }

    void replyPreviewShowsTheQuotedMessageWithoutNestedQuotes()
    {
        FileSharingDeviceOpener opener;
        FileSharingDeviceOpener account;
        opener.accounts.insert(QStringLiteral("account-a"), &account);
        FileSharingItem image(QStringLiteral("image/png"));
        image.preview_ = QImage(600, 400, QImage::Format_RGB32);
        image.preview_.fill(QColor(0, 170, 0));
        account.items.insert(QStringLiteral("picture"), &image);

        MamChatWidget chat;
        chat.resize(560, 700);
        chat.setHistoryLoading(true);
        chat.setMediaOpener(&opener);
        chat.setQuoteColor(QColor("#707070"));
        QPalette colors = chat.palette();
        colors.setColor(QPalette::Link, QColor("#2a6fb0"));
        chat.setPalette(colors);
        auto original = message(QStringLiteral("original"),
                                QStringLiteral("&gt; Someone:<br>&gt; an older quote<br>Look at "
                                               "<a href=\"https://psi-im.org\">psi-im.org</a><br>"
                                               "&gt; an interleaved quote<br>"
                                               "<share id=\"picture\" account=\"account-a\"/><br>The end"));
        original.setReactionTargetId(QStringLiteral("original-id"));
        chat.appendMessage(original);
        auto reply = message(QStringLiteral("reply"), QStringLiteral("Answer"), 1, true);
        reply.setReply({ QStringLiteral("original-id"), {}, QStringLiteral("Peer"), QStringLiteral("fallback") });
        chat.appendMessage(reply);
        // The quoted message is not here: the quoting client's fallback text.
        auto orphan = message(QStringLiteral("orphan"), QStringLiteral("Another answer"), 2, true);
        orphan.setReply({ QStringLiteral("missing-id"), {}, QStringLiteral("Peer"),
                          QStringLiteral("> a deeper quote\nVisit https://example.org now\n> skipped\ntail") });
        chat.appendMessage(orphan);
        chat.show();
        QTRY_VERIFY(chat.itemWidget(1) && chat.itemWidget(2));

        auto *preview = chat.itemWidget(1)->findChild<MessagePreview *>(QStringLiteral("mamReplyPreview"));
        QVERIFY(preview && preview->property("replyResolved").toBool());
        auto *text = preview->findChild<ChatMessageText *>(QStringLiteral("previewText"));
        QVERIFY(text);
        // The row's own text is still the message, not its quote.
        QCOMPARE(chat.itemWidget(1)->findChild<ChatMessageText *>(QStringLiteral("mamBody"))->toPlainText(),
                 QStringLiteral("Answer"));
        const QString shown = text->toPlainText();
        QVERIFY2(shown.startsWith(QStringLiteral("Look at psi-im.org")), qPrintable(shown));
        QVERIFY2(shown.endsWith(QStringLiteral("The end")), qPrintable(shown));
        for (const char *hidden : { "Someone", "an older quote", "an interleaved quote", ">" })
            QVERIFY2(!shown.contains(QLatin1String(hidden)), qPrintable(shown));
        // Rich content as in the message: the link and the picture.
        const QTextCursor link = text->document()->find(QStringLiteral("psi-im.org"));
        QCOMPARE(link.charFormat().anchorHref(), QStringLiteral("https://psi-im.org"));
        QCOMPARE(link.charFormat().foreground().color(), QColor("#2a6fb0"));
        bool picture = false;
        for (auto block = text->document()->begin(); block.isValid(); block = block.next())
            for (auto it = block.begin(); !it.atEnd(); ++it)
                picture = picture || it.fragment().charFormat().isImageFormat();
        QVERIFY(picture);
        // Everything else in the quote's colour.
        QCOMPARE(text->palette().color(QPalette::Text), QColor("#707070"));

        // Collapsed, the picture is a thumbnail as high as three lines;
        // expanded, it is as large as in the message.
        auto *more = preview->findChild<LinkButton *>(QStringLiteral("previewShowMore"));
        QTRY_VERIFY(more->isVisible());
        auto *clip = preview->findChild<QWidget *>(QStringLiteral("previewClip"));
        const int collapsed = clip->height();
        QVERIFY(collapsed <= 3 * text->fontMetrics().lineSpacing() + 1);
        QTest::mouseClick(more, Qt::LeftButton);
        QTRY_VERIFY(clip->height() > collapsed + 100);
        QTRY_VERIFY(preview->rect().contains(QRect(text->mapTo(preview, QPoint()), text->size())));

        auto *fallback = chat.itemWidget(2)->findChild<MessagePreview *>(QStringLiteral("mamReplyPreview"));
        QVERIFY(fallback && !fallback->property("replyResolved").toBool());
        auto *fallbackText = fallback->findChild<ChatMessageText *>(QStringLiteral("previewText"));
        QCOMPARE(fallbackText->toPlainText(), QStringLiteral("Visit https://example.org now\ntail"));
        QCOMPARE(fallbackText->document()->find(QStringLiteral("https://example.org")).charFormat().anchorHref(),
                 QStringLiteral("https://example.org"));
        // Two short lines fit: nothing more to show.
        QTRY_VERIFY(!fallback->findChild<LinkButton *>(QStringLiteral("previewShowMore"))->isVisible());
        QCOMPARE(fallbackText->height(), fallbackText->heightForWidth(fallbackText->width()));
    }

    void quotesWithinAMessageAreShownAsQuotes()
    {
        MamChatWidget chat;
        chat.resize(560, 400);
        chat.setHistoryLoading(true);
        chat.setQuoteColor(QColor("#707070"));
        QPalette colors = chat.palette();
        colors.setColor(QPalette::Text, QColor("#101010"));
        colors.setColor(QPalette::Link, QColor("#2a6fb0"));
        chat.setPalette(colors);
        chat.appendMessage(message(QStringLiteral("quotes"),
                                   QStringLiteral("Top<br>&gt; first with <a href=\"https://psi-im.org\">a link</a><br>"
                                                  "&gt; &gt; second<br>&gt;&gt; also second<br>Answer")));
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        auto *body = chat.itemWidget(0)->findChild<ChatMessageText *>(QStringLiteral("mamBody"));
        QVERIFY(body);
        // The markers are gone; each quoted line is a block of its own.
        QCOMPARE(body->toPlainText(), QStringLiteral("Top\nfirst with a link\nsecond\nalso second\nAnswer"));
        const auto blockOf = [body](const QString &text) { return body->document()->find(text).block(); };
        QCOMPARE(blockOf(QStringLiteral("Top")).blockFormat().leftMargin(), 0.0);
        QCOMPARE(blockOf(QStringLiteral("first")).blockFormat().leftMargin(), 10.0);
        QCOMPARE(blockOf(QStringLiteral("second")).blockFormat().leftMargin(), 20.0);
        QCOMPARE(blockOf(QStringLiteral("also second")).blockFormat().leftMargin(), 20.0);
        QCOMPARE(blockOf(QStringLiteral("Answer")).blockFormat().leftMargin(), 0.0);
        // Quoted text in the quote colour, links in theirs, the rest as usual.
        QCOMPARE(body->document()->find(QStringLiteral("first")).charFormat().foreground().color(), QColor("#707070"));
        QCOMPARE(body->document()->find(QStringLiteral("a link")).charFormat().foreground().color(), QColor("#2a6fb0"));
        QVERIFY(body->document()->find(QStringLiteral("Answer")).charFormat().foreground().color() != QColor("#707070"));
        // A bar per level beside the quoted lines.
        QTRY_VERIFY(body->height() >= body->heightForWidth(body->width()));
        const QImage shot  = body->viewport()->grab().toImage();
        const auto   barAt = [&](const QString &text, int x) {
            const QRect line = body->cursorRect(body->document()->find(text));
            const qreal ratio = shot.devicePixelRatio();
            // A glyph can have the quote colour at the centre of the text
            // line. Sample above its ink so only a full-height bar counts.
            return shot.pixelColor(qRound(x * ratio), qRound((line.top() + 1) * ratio)) == QColor("#707070");
        };
        QVERIFY(barAt(QStringLiteral("first"), 1));
        QVERIFY(!barAt(QStringLiteral("first"), 11));
        QVERIFY(barAt(QStringLiteral("second"), 1) && barAt(QStringLiteral("second"), 11));
        QVERIFY(!barAt(QStringLiteral("Top"), 1));
        // Copying gives the markers back.
        body->selectAll();
        body->copy();
        QCOMPARE(QApplication::clipboard()->text(),
                 QStringLiteral("Top\n> first with a link\n>> second\n>> also second\nAnswer"));
        // The quote colour follows the option.
        chat.setQuoteColor(QColor("#a0a4a8"));
        QCOMPARE(body->document()->find(QStringLiteral("first")).charFormat().foreground().color(), QColor("#a0a4a8"));
    }

    void imageOnlyReplyKeepsQuotedPreview_data()
    {
        QTest::addColumn<bool>("bubble");
        QTest::addColumn<bool>("cached");
        QTest::addColumn<bool>("idless");
        QTest::newRow("modern-inline") << false << true << false;
        QTest::newRow("bubble-inline") << true << true << false;
        QTest::newRow("modern-card") << false << false << false;
        QTest::newRow("bubble-card") << true << false << false;
        QTest::newRow("modern-inline-idless") << false << true << true;
        QTest::newRow("bubble-card-idless") << true << false << true;
    }

    void imageOnlyReplyKeepsQuotedPreview()
    {
        QFETCH(bool, bubble);
        QFETCH(bool, cached);
        QFETCH(bool, idless);

        FileSharingDeviceOpener opener;
        opener.accounts.insert(QStringLiteral("account-a"), &opener);
        FileSharingItem image(QStringLiteral("image/png"));
        image.cached_ = cached;
        if (cached) {
            image.preview_ = QImage(640, 420, QImage::Format_RGB32);
            image.preview_.fill(Qt::green);
        }
        opener.items.insert(QStringLiteral("photo"), &image);

        MamChatWidget chat;
        chat.resize(520, 600);
        chat.setHistoryLoading(true);
        chat.setMediaOpener(&opener);
        if (bubble)
            chat.setTheme(NativeChatThemes::instance()->theme(QStringLiteral("bubble")));
        auto reply = message(QStringLiteral("photo-reply"),
                             QStringLiteral("<share id=\"photo\" account=\"account-a\"/>"));
        reply.setReply({ idless ? QString() : QStringLiteral("missing-target"), {},
                         QStringLiteral("Peer"), QStringLiteral("This is the quoted message") });
        chat.appendMessage(reply);
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        auto *row = chat.itemWidget(0);
        auto *quote = row->findChild<MessagePreview *>(QStringLiteral("mamReplyPreview"));
        QVERIFY2(quote, "A reply with an image-only body must still render its quoted message.");
        auto *quotedText = quote->findChild<ChatMessageText *>(QStringLiteral("previewText"));
        QVERIFY(quotedText);
        QCOMPARE(quotedText->toPlainText(), QStringLiteral("This is the quoted message"));
        QTRY_VERIFY2(quote->isVisible() && quote->height() > quotedText->fontMetrics().height(),
                     "Image-only replies must keep the quote preview visible.");

        auto *body = row->findChild<ChatMessageText *>(QStringLiteral("mamBody"));
        QVERIFY(body);
        QWidget *attachment = nullptr;
        if (cached) {
            QVERIFY(body->toPlainText().contains(QChar::ObjectReplacementCharacter));
            attachment = body;
        } else {
            attachment = row->findChild<MessagePreview *>(QStringLiteral("mamFilePreview"));
            QVERIFY(attachment);
        }
        QTRY_VERIFY(attachment->isVisible());
        const QRect quoteRect(quote->mapTo(row, QPoint()), quote->size());
        const QRect attachmentRect(attachment->mapTo(row, QPoint()), attachment->size());
        QTRY_VERIFY2(row->rect().contains(quoteRect), "Quoted preview must not be clipped by the row.");
        QTRY_VERIFY2(row->rect().contains(attachmentRect), "Image must not be clipped by the row.");
        QVERIFY2(quoteRect.bottom() < attachmentRect.top(),
                 qPrintable(QStringLiteral("Quote y=%1..%2 image y=%3..%4")
                                .arg(quoteRect.top()).arg(quoteRect.bottom())
                                .arg(attachmentRect.top()).arg(attachmentRect.bottom())));
    }

    void inlineReplyPreviewContributesToRowHeight_data()
    {
        QTest::addColumn<bool>("classic");
        QTest::addColumn<bool>("longQuote");
        QTest::newRow("modern") << false << false;
        QTest::newRow("classic") << true << false;
        QTest::newRow("modern-long") << false << true;
        QTest::newRow("classic-long") << true << true;
    }

    void inlineReplyPreviewContributesToRowHeight()
    {
        QFETCH(bool, classic);
        QFETCH(bool, longQuote);
        MamChatWidget chat;
        chat.resize(550, 450);
        chat.setHistoryLoading(true);
        chat.setQuoteColor(QColor("#707070"));
        if (classic)
            chat.setTheme(NativeChatThemes::instance()->theme(QStringLiteral("classic")));
        auto reply = message("reply", "1234");
        QString quoted = "Quoted first line\nQuoted second line";
        if (longQuote)
            for (int i = 0; i < 50; ++i)
                quoted += QString("\nAdditional quoted line %1").arg(i);
        reply.setReply({ "original", "peer@example.org", "Peer", quoted });
        chat.appendMessage(reply);
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        auto *row = chat.itemWidget(0);
        auto *preview = row->findChild<MessagePreview *>("mamReplyPreview");
        QVERIFY(preview);
        auto *excerpt = preview->findChild<QTextEdit *>("previewText");
        auto *clip = preview->findChild<QWidget *>("previewClip");
        auto *title = preview->findChild<QLabel *>("previewTitle");
        auto *body = row->findChild<ChatMessageText *>();
        QVERIFY(excerpt && clip && title && body);
        QTRY_VERIFY2(preview->height() >= preview->minimumSizeHint().height(),
                     qPrintable(QString("preview height=%1 minimum=%2 row=%3 rowHint=%4")
                                    .arg(preview->height()).arg(preview->minimumSizeHint().height())
                                    .arg(row->height()).arg(row->sizeHint().height())));
        const auto insideRow = [row](QWidget *child) {
            return row->rect().contains(QRect(child->mapTo(row, QPoint()), child->size()));
        };
        QTRY_VERIFY(insideRow(preview));
        QTRY_VERIFY2(preview->rect().contains(QRect(clip->mapTo(preview, QPoint()), clip->size())),
                     qPrintable(QString("preview=%1x%2 hint=%3x%4 excerpt=%5,%6 %7x%8 row=%9")
                                    .arg(preview->width()).arg(preview->height())
                                    .arg(preview->sizeHint().width()).arg(preview->sizeHint().height())
                                    .arg(clip->mapTo(preview, QPoint()).x()).arg(clip->mapTo(preview, QPoint()).y())
                                    .arg(clip->width()).arg(clip->height()).arg(row->height())));
        QTRY_VERIFY(clip->height() >= 2 * excerpt->fontMetrics().lineSpacing());
        QVERIFY(title->height() >= title->fontMetrics().height());
        QCOMPARE(excerpt->palette().color(QPalette::Text), QColor("#707070"));
        QCOMPARE(title->palette().color(QPalette::WindowText), QColor("#707070"));
        QVERIFY(body->mapTo(row, QPoint()).y() >= preview->mapTo(row, QPoint()).y() + preview->height());
        QVERIFY(insideRow(body));

        if (longQuote) {
            auto *more = preview->findChild<LinkButton *>("previewShowMore");
            QVERIFY(more->isVisible());
            const int collapsedRowHeight = row->height();
            QTest::mouseClick(more, Qt::LeftButton);
            QTRY_VERIFY(row->height() > collapsedRowHeight);
            QPalette links = chat.palette();
            links.setColor(QPalette::Link, QColor("#34789c"));
            chat.setPalette(links);
            QTRY_COMPARE(more->linkColor(), QColor("#34789c"));
            chat.setQuoteColor(QColor("#a0a4a8"));
            QVERIFY(preview->isExpanded());
            QCOMPARE(excerpt->palette().color(QPalette::Text), QColor("#a0a4a8"));
            QTRY_VERIFY(insideRow(preview) && insideRow(body));
            QVERIFY(preview->rect().contains(QRect(more->mapTo(preview, QPoint()), more->size())));
            QTest::mouseClick(more, Qt::LeftButton);
            QTRY_COMPARE(row->height(), collapsedRowHeight);
        }
        for (int width : { 280, 700, 550 }) {
            chat.resize(width, chat.height());
            QTRY_VERIFY(insideRow(preview) && insideRow(body));
            QTRY_VERIFY(preview->rect().contains(QRect(clip->mapTo(preview, QPoint()), clip->size())));
        }
    }

    void previewColorsCanOverrideOrInheritText_data()
    {
        QTest::addColumn<bool>("dark");
        QTest::addColumn<bool>("overrideText");
        QTest::addColumn<bool>("stylesheet");
        for (bool stylesheet : { false, true }) {
            const QByteArray suffix = stylesheet ? "-stylesheet" : "";
            QTest::newRow(("light-quote" + suffix).constData()) << false << true << stylesheet;
            QTest::newRow(("dark-quote" + suffix).constData()) << true << true << stylesheet;
            QTest::newRow(("light-link" + suffix).constData()) << false << false << stylesheet;
            QTest::newRow(("dark-link" + suffix).constData()) << true << false << stylesheet;
        }
    }

    void previewColorsCanOverrideOrInheritText()
    {
        QFETCH(bool, dark);
        QFETCH(bool, overrideText);
        QFETCH(bool, stylesheet);
        QWidget window;
        window.setObjectName(QStringLiteral("previewPaletteHost"));
        if (stylesheet)
            window.setStyleSheet(QStringLiteral("QWidget#previewPaletteHost { padding: 0px; }"));
        window.resize(400, 400);
        QPalette parentPalette = window.palette();
        parentPalette.setColor(QPalette::Text, dark ? QColor("#eeeeee") : QColor("#202020"));
        parentPalette.setColor(QPalette::WindowText, dark ? QColor("#dddddd") : QColor("#303030"));
        window.setPalette(parentPalette);
        const QColor quoteColor(dark ? "#a0a4a8" : "#707070");
        const QColor lineColor = overrideText ? quoteColor : QColor("#4080c0");
        auto *layout = new QVBoxLayout(&window);
        auto *preview = new MessagePreview(lineColor, overrideText ? quoteColor : QColor(), &window);
        // Qt's stylesheet propagation policy can use the application palette
        // instead of a parent's custom palette. With no override we must match
        // ordinary Qt controls, including that policy, rather than freeze a
        // manually resolved parent color into the preview.
        QTextBrowser normalText(preview);
        QLabel normalTitle(preview);
        normalText.hide();
        normalTitle.hide();
        normalText.ensurePolished();
        normalTitle.ensurePolished();
        layout->addWidget(preview);
        layout->addStretch();
        preview->setContent("Author", "Selectable quoted excerpt");
        window.show();
        auto *bar = preview->findChild<QFrame *>("previewBar");
        auto *title = preview->findChild<QLabel *>("previewTitle");
        auto *excerpt = preview->findChild<QTextEdit *>("previewText");
        QVERIFY(bar && title && excerpt);
        QTRY_VERIFY(bar->height() >= excerpt->height());
        QCOMPARE(excerpt->palette().color(QPalette::Text),
                 overrideText ? quoteColor : normalText.palette().color(QPalette::Text));
        QCOMPARE(excerpt->viewport()->palette().color(QPalette::Text), excerpt->palette().color(QPalette::Text));
        QCOMPARE(title->palette().color(QPalette::WindowText),
                 overrideText ? quoteColor : normalTitle.palette().color(QPalette::WindowText));
        const QImage line = bar->grab().toImage();
        QCOMPARE(line.pixelColor(line.width() / 2, line.height() / 2), lineColor);

        // A parent palette change follows ordinary Qt color resolution, while
        // explicitly supplied quote colors remain independent of those roles.
        parentPalette.setColor(QPalette::Text, QColor("#467856"));
        parentPalette.setColor(QPalette::WindowText, QColor("#566876"));
        window.setPalette(parentPalette);
        QTRY_COMPARE(excerpt->palette().color(QPalette::Text),
                     overrideText ? quoteColor : normalText.palette().color(QPalette::Text));
        QTRY_COMPARE(title->palette().color(QPalette::WindowText),
                     overrideText ? quoteColor : normalTitle.palette().color(QPalette::WindowText));
        QTRY_COMPARE(excerpt->viewport()->palette().color(QPalette::Text), excerpt->palette().color(QPalette::Text));
        preview->setColors(lineColor); // Clear a previous text override, too.
        QCOMPARE(excerpt->palette().color(QPalette::Text), normalText.palette().color(QPalette::Text));
        QCOMPARE(title->palette().color(QPalette::WindowText), normalTitle.palette().color(QPalette::WindowText));
        QCOMPARE(excerpt->palette().color(QPalette::Highlight), normalText.palette().color(QPalette::Highlight));
    }

    void linkButtonPaintsOnlyTextAndKeepsButtonInput()
    {
        LinkButton link;
        link.setAttribute(Qt::WA_TranslucentBackground);
        QFont font = link.font();
        font.setPixelSize(24);
        font.setBold(true);
        link.setFont(font);
        link.setText("More");
        link.setLinkColor(QColor("#3070c0"));
        const QSize textSize = link.fontMetrics().size(Qt::TextShowMnemonic, link.text());
        QCOMPARE(link.sizeHint(), textSize); // No native button padding.
        link.resize(link.sizeHint());
        link.show();
        const auto capture = [&] {
            QImage result(link.size(), QImage::Format_ARGB32_Premultiplied);
            result.fill(Qt::transparent);
            link.render(&result, QPoint(), QRegion(), QWidget::DrawChildren);
            return result;
        };
        const auto maxAlpha = [](const QImage &image) {
            int alpha = 0;
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x)
                    alpha = qMax(alpha, image.pixelColor(x, y).alpha());
            return alpha;
        };
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(&link, &leave);
        const auto resting = capture();
        QVERIFY(qAbs(maxAlpha(resting) - 204) <= 1);
        QCOMPARE(resting.pixelColor(resting.width() - 1, 0).alpha(), 0); // No background or frame.
        enterWidget(&link);
        const auto hovered = capture();
        QCOMPARE(maxAlpha(hovered), 255);
        QCOMPARE(hovered.pixelColor(hovered.width() - 1, 0).alpha(), 0);
        const auto strongColor = [](const QImage &image) {
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x)
                    if (image.pixelColor(x, y).alpha() == 255)
                        return image.pixelColor(x, y);
            return QColor();
        };
        QCOMPARE(strongColor(hovered), QColor("#3070c0"));
        link.setLinkColor(QColor("#906030"));
        QCOMPARE(strongColor(capture()), QColor("#906030"));
        QApplication::sendEvent(&link, &leave);
        QVERIFY(qAbs(maxAlpha(capture()) - 204) <= 1);

        QSignalSpy clicked(&link, &LinkButton::clicked);
        QTest::mouseClick(&link, Qt::RightButton);
        QCOMPARE(clicked.size(), 0);
        QTest::mouseClick(&link, Qt::LeftButton);
        QCOMPARE(clicked.size(), 1);
        QTest::mousePress(&link, Qt::LeftButton);
        QTest::mouseRelease(&link, Qt::LeftButton, Qt::NoModifier, QPoint(-5, -5));
        QCOMPARE(clicked.size(), 1); // Releasing outside cancels a press.
        QTest::keyClick(&link, Qt::Key_Space);
        QTest::keyClick(&link, Qt::Key_Return);
        QCOMPARE(clicked.size(), 3);
        link.setEnabled(false);
        QTest::mouseClick(&link, Qt::LeftButton);
        QTest::keyClick(&link, Qt::Key_Return);
        QCOMPARE(clicked.size(), 3);
    }

    void previewExpandsWithoutDiscardingSelectableContent()
    {
        QWidget window;
        window.resize(400, 400);
        auto *layout = new QVBoxLayout(&window);
        auto *preview = new MessagePreview(Qt::gray, {}, &window);
        layout->addWidget(preview);
        layout->addStretch();
        QString text;
        for (int i = 0; i < 100; ++i)
            text += QString("Selectable line %1\n").arg(i);
        preview->setContent("Author", text);
        preview->setClosable(true);
        window.show();
        auto *browser = preview->findChild<QTextEdit *>("previewText");
        auto *more = preview->findChild<LinkButton *>("previewShowMore");
        auto *clip = preview->findChild<QWidget *>("previewClip");
        QTRY_VERIFY(more->isVisible());
        const int collapsedHeight = clip->height();
        // A message's trailing newline is not rendered or copied.
        QString displayedText = text;
        displayedText.chop(1);
        browser->selectAll();
        browser->copy();
        QCOMPARE(QApplication::clipboard()->text(), displayedText);
        QTest::mouseClick(more, Qt::LeftButton);
        QVERIFY(preview->isExpanded());
        // Refreshing the same source must not collapse a previously expanded
        // preview just because its rendered text lost a trailing newline.
        preview->setContent(QStringLiteral("Author"), text);
        QVERIFY(preview->isExpanded());
        QTRY_VERIFY(clip->height() > collapsedHeight);
        QVERIFY(clip->height() > window.height() / 2);
        // The outer chat timeline owns scrolling once Show more is clicked.
        // The text preview itself must have no independent scrollbar.
        QTRY_COMPARE(browser->verticalScrollBar()->maximum(), 0);
        QCOMPARE(browser->toPlainText(), displayedText);
        QTest::mouseClick(more, Qt::LeftButton);
        QVERIFY(!preview->isExpanded());
        QCOMPARE(clip->height(), collapsedHeight);
        QCOMPARE(browser->verticalScrollBar()->value(), 0);
        QSignalSpy dismissed(preview, &MessagePreview::dismissed);
        QTest::mouseClick(preview->findChild<QPushButton *>("previewDismiss"), Qt::LeftButton);
        QCOMPARE(dismissed.size(), 1);
    }

    void hoveredRowSurfaceFollowsPointerAndPreservesSelection_data()
    {
        QTest::addColumn<bool>("dark");
        QTest::addColumn<bool>("classic");
        QTest::newRow("light-modern") << false << false;
        QTest::newRow("dark-modern") << true << false;
        QTest::newRow("light-classic") << false << true;
        QTest::newRow("dark-classic") << true << true;
    }

    void hoveredRowSurfaceFollowsPointerAndPreservesSelection()
    {
        QFETCH(bool, dark);
        QFETCH(bool, classic);
        MamChatWidget chat;
        chat.resize(550, 350);
        chat.setHistoryLoading(true);
        if (classic)
            chat.setTheme(NativeChatThemes::instance()->theme(QStringLiteral("classic")));
        QPalette palette = chat.palette();
        const QColor base = dark ? QColor(25, 25, 25) : QColor(Qt::white);
        palette.setColor(QPalette::Base, base);
        palette.setColor(QPalette::Window, base);
        palette.setColor(QPalette::Text, dark ? Qt::white : Qt::black);
        palette.setColor(QPalette::Highlight, QColor(0, 120, 230));
        chat.setPalette(palette);
        chat.appendMessage(message("hover-first", "First <a href='https://example.org'>message</a>"));
        chat.appendMessage(message("hover-second", "Second message", 1));
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0) && chat.itemWidget(1));
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(chat.viewport(), &leave);
        auto *first = chat.itemWidget(0);
        auto *second = chat.itemWidget(1);
        auto *body = first->findChild<ChatMessageText *>();
        QVERIFY(body);
        body->selectAll();
        const auto selection = body->textCursor().selectedText();
        const int revision = body->document()->revision();
        enterWidget(first);
        const auto hover = chat.hoverHighlightSurfaceColor();
        QVERIFY(hover != base);
        const QColor expectedHover = classic ? base : hover;
        QCOMPARE(first->palette().color(QPalette::Base), expectedHover);
        QCOMPARE(second->palette().color(QPalette::Base), base);
        QCOMPARE(body->textCursor().selectedText(), selection);
        QCOMPARE(body->document()->revision(), revision);
        // Check actual pixels, including QTextEdit's child viewport: changing
        // just the outer list's paint does not show through opaque row surfaces.
        const auto point = body->viewport()->mapTo(&chat, QPoint(body->viewport()->width() - 3,
                                                                body->viewport()->height() - 3));
        const auto image = chat.grab().toImage();
        QCOMPARE(image.pixelColor(qRound(point.x() * image.devicePixelRatio()),
                                  qRound(point.y() * image.devicePixelRatio())).rgba(), expectedHover.rgba());
        auto *actions = chat.findChild<QFrame *>("mamMessageActions");
        QVERIFY(actions);
        QTRY_VERIFY(actions->isVisible());
        QApplication::sendEvent(first, &leave);
        enterWidget(actions);
        QCOMPARE(first->palette().color(QPalette::Base), expectedHover);
        enterWidget(second);
        QCOMPARE(first->palette().color(QPalette::Base), base);
        QCOMPARE(second->palette().color(QPalette::Base), expectedHover);
        chat.selectMessageRange(1, 1);
        const auto selected = second->palette().color(QPalette::Base);
        QVERIFY(selected != expectedHover);
        QApplication::sendEvent(chat.viewport(), &leave);
        QCOMPARE(second->palette().color(QPalette::Base), selected);
        chat.cancelMessageSelection();
        QCOMPARE(second->palette().color(QPalette::Base), base);
        enterWidget(first);
        palette.setColor(QPalette::Highlight, QColor(200, 80, 20));
        chat.setPalette(palette);
        const QColor expectedAfterPaletteChange = classic ? base : chat.hoverHighlightSurfaceColor();
        QTRY_COMPARE(first->palette().color(QPalette::Base), expectedAfterPaletteChange);
        // show() need not activate a test window on Windows. Establish an
        // actual transition; deactivating an already inactive window is a no-op.
        QApplication::setActiveWindow(&chat);
        QVERIFY(chat.isActiveWindow());
        QSignalSpy physicalHover(&chat, &Mattermost::LongListWidget::hoveredItemChanged);
        // Re-establish physical row hover after activation and require that
        // the base list, not just the opaque row palette, clears its state.
        QApplication::sendEvent(first, &leave);
        enterWidget(first);
        QTRY_COMPARE(first->palette().color(QPalette::Base), expectedAfterPaletteChange);
        if (!classic) {
            QVERIFY(!physicalHover.isEmpty());
            QCOMPARE(physicalHover.constLast().at(1).toInt(), 0);
        }
        QApplication::setActiveWindow(nullptr);
        QTRY_COMPARE(first->palette().color(QPalette::Base), base);
        if (!classic) {
            QVERIFY(!physicalHover.isEmpty());
            QCOMPARE(physicalHover.constLast().at(1).toInt(), -1);
        }
        enterWidget(first);
        chat.hide();
        QCOMPARE(first->palette().color(QPalette::Base), base);
    }

    void copyLinkTarget()
    {
        QCOMPARE(URLObject::targetAddress("xmpp:user@example.org?message;body=Hello"), QString("user@example.org"));
        QCOMPARE(URLObject::targetAddress("xmpp://me@example.org/room@conference.example.org?join"),
                 QString("room@conference.example.org"));
        QCOMPARE(URLObject::targetAddress("mailto:other@example.org?subject=Hi"), QString("other@example.org"));
        QVERIFY(URLObject::targetAddress("https://example.org/").isEmpty());
        QVERIFY(URLObject::targetAddress("xmpp:").isEmpty());

        MamChatWidget chat;
        chat.resize(620, 420);
        chat.setHistoryLoading(true);
        const QString link = QStringLiteral("xmpp:user@example.org?chat");
        chat.appendMessage(message("target", QStringLiteral("<a href='%1'>Contact</a>").arg(link)));
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        auto *body = chat.itemWidget(0)->findChild<ChatMessageText *>("mamBody");
        QVERIFY(body);
        QTRY_VERIFY(body->isVisible());
        const auto point = body->cursorRect(body->document()->find("Con")).center();
        QCOMPARE(body->anchorAt(point), link);
        QContextMenuEvent event(QContextMenuEvent::Mouse, point, body->viewport()->mapToGlobal(point));
        QApplication::sendEvent(body->viewport(), &event);
        auto *menu = chat.findChild<QMenu *>("mamMessageContextMenu");
        QVERIFY(menu);
        auto *copy = menu->findChild<QAction *>("mamCopyAddress");
        auto *full = menu->findChild<QAction *>("mamCopyLink");
        QVERIFY(copy && full);
        copy->trigger();
        QCOMPARE(QApplication::clipboard()->text(), QString("user@example.org"));
        full->trigger();
        QCOMPARE(QApplication::clipboard()->text(), link);
        menu->close();
    }

    void copyLinkInReply_data()
    {
        QTest::addColumn<bool>("plain");
        QTest::addColumn<bool>("resolved");
        QTest::newRow("rich source") << false << true;
        QTest::newRow("rich fallback") << false << false;
        QTest::newRow("classic source") << true << true;
        QTest::newRow("classic fallback") << true << false;
    }

    void copyLinkInReply()
    {
        QFETCH(bool, plain);
        QFETCH(bool, resolved);
        MamChatWidget chat;
        chat.resize(620, 420);
        chat.setHistoryLoading(true);
        chat.setTheme(NativeChatBuiltins::classic(), plain);
        const QString url = QStringLiteral("https://example.org/path");
        if (resolved) {
            auto source = message("original", QStringLiteral("<a href='%1'>%1</a>").arg(url));
            source.setReactionTargetId("source-id");
            chat.appendMessage(source);
        }
        auto reply = message("reply", "Answer", 1, true);
        reply.setReply({ "source-id", {}, "Peer", url });
        chat.appendMessage(reply);
        chat.show();
        const int row = resolved ? 1 : 0;
        QTRY_VERIFY(chat.itemWidget(row));
        auto *preview = chat.itemWidget(row)->findChild<MessagePreview *>("mamReplyPreview");
        QVERIFY(preview);
        QCOMPARE(preview->property("replyResolved").toBool(), resolved);
        auto *body = preview->findChild<ChatMessageText *>("previewText");
        QVERIFY(body);
        QTRY_VERIFY(body->isVisible());
        const auto point = body->cursorRect(body->document()->find("https")).center();
        QCOMPARE(body->anchorAt(point), url);
        QContextMenuEvent event(QContextMenuEvent::Mouse, point, body->viewport()->mapToGlobal(point));
        QApplication::sendEvent(body->viewport(), &event);
        auto *menu = chat.findChild<QMenu *>("mamMessageContextMenu");
        QVERIFY(menu);
        auto *copy = menu->findChild<QAction *>("mamCopyLink");
        QVERIFY(copy);
        QApplication::clipboard()->clear();
        copy->trigger();
        QCOMPARE(QApplication::clipboard()->text(), url);
        menu->close();
    }

    void classicPlainQuotesAndThemeIndependentCopy()
    {
        MamChatWidget chat;
        chat.resize(620, 420);
        chat.setHistoryLoading(true);
        QSignalSpy changes(&chat, &MamChatWidget::plainQuotesChanged);
        chat.setTheme(NativeChatBuiltins::classic(), true, true);
        QCOMPARE(changes.size(), 1);
        auto first = message("first", "First<br>continued");
        auto reply = message("reply", "Answer", 1, true);
        reply.setReply({ "missing", {}, "Peer", "one\n<two>" });
        chat.appendMessage(first);
        chat.appendMessage(reply);
        chat.show();
        QTRY_VERIFY(chat.itemWidget(1));
        auto *preview = chat.itemWidget(1)->findChild<MessagePreview *>("mamReplyPreview");
        QVERIFY(preview);
        QCOMPARE(preview->findChild<QLabel *>("previewTitle")->text(), QString("> Peer:"));
        QCOMPARE(preview->findChild<QTextEdit *>("previewText")->toPlainText(), QString("> one\n> <two>"));
        QVERIFY(preview->findChild<QFrame *>("previewBar")->isHidden());
        const auto stamp = [](const MessageView &m) { return m.dateTime().toLocalTime().toString("yyyy-MM-dd HH:mm"); };
        const auto expected = QString("[%1] <Peer> First\ncontinued\n[%2] <Me> Answer").arg(stamp(first), stamp(reply));
        const auto checkCopy = [&] {
            QApplication::clipboard()->clear();
            chat.selectMessageRange(0, 1);
            chat.copySelectedMessages();
            QCOMPARE(QApplication::clipboard()->text(), expected);
        };
        checkCopy();
        chat.setTheme(NativeChatBuiltins::classic());
        QCOMPARE(changes.size(), 2);
        QVERIFY(!changes.last().first().toBool());
        checkCopy();
        chat.setTheme(NativeChatBuiltins::bubble({ 50, true }));
        checkCopy();
    }

    void classicTextDragAcrossRows()
    {
        MamChatWidget chat;
        chat.resize(620, 420);
        chat.setHistoryLoading(true);
        chat.setTheme(NativeChatBuiltins::classic(), false, true);
        chat.appendMessage(message("first", "begin alpha"));
        chat.appendMessage(message("last", "omega end", 1, true));
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0) && chat.itemWidget(1));
        auto *first = chat.itemWidget(0)->findChild<ChatMessageText *>("mamBody");
        auto *last = chat.itemWidget(1)->findChild<ChatMessageText *>("mamBody");
        QVERIFY(first && last);
        const auto point = [](ChatMessageText *body, const QString &word, bool after) {
            auto cursor = body->document()->find(word);
            cursor.setPosition(after ? cursor.selectionEnd() : cursor.selectionStart());
            return body->cursorRect(cursor).center();
        };
        for (bool reverse : { false, true }) {
            auto *source = reverse ? last : first;
            const auto a = point(first, "alpha", false);
            const auto b = point(last, "omega", true);
            const auto to = (reverse ? first : last)->viewport()->mapTo(chat.viewport(), reverse ? a : b);
            QTest::mousePress(source->viewport(), Qt::LeftButton, Qt::NoModifier, reverse ? b : a);
            QVERIFY(chat.updateDragSelection(to));
            chat.finishDragSelection();
            QCOMPARE(chat.selectedMessageCount(), 2);
            QVERIFY(!chat.canRetractSelectedMessages());
            chat.copySelectedMessages();
            const auto copied = QApplication::clipboard()->text();
            QVERIFY2(copied.startsWith("alpha\n["), qPrintable(copied));
            QVERIFY2(copied.endsWith("] <Me> omega"), qPrintable(copied));
            QTest::mouseRelease(source->viewport(), Qt::LeftButton, Qt::NoModifier, reverse ? b : a);
            chat.cancelMessageSelection();
            QVERIFY(first->extraSelections().isEmpty());
        }
    }

    void disabledReactionsPreserveIncomingState()
    {
        MamChatWidget chat;
        chat.resize(400, 250);
        chat.setHistoryLoading(true);
        chat.setReactionsEnabled(false);
        chat.appendMessage(message("original", "hello"));
        MessageView reaction(MessageView::Reactions);
        reaction.setReactionsId("original");
        reaction.setReactions({ QString::fromUtf8("👍") });
        chat.appendMessage(reaction);
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        const auto chip = [&] { return chat.itemWidget(0)->findChild<QPushButton *>("mamReactionChip"); };
        QVERIFY(!chip());
        QSignalSpy outgoing(&chat, &MamChatWidget::outgoingReactions);
        chat.toggleReaction("original", QString::fromUtf8("👍"));
        QCOMPARE(outgoing.size(), 0);
        chat.setReactionsEnabled(true);
        QTRY_VERIFY(chip());
        chat.setReactionsEnabled(false);
        QTRY_VERIFY(!chip());
    }

    void classicMessageGap()
    {
        MamChatWidget chat;
        chat.resize(620, 420);
        chat.setHistoryLoading(true);
        chat.setTheme(NativeChatBuiltins::classic());
        chat.appendMessage(message(QStringLiteral("first"), QStringLiteral("First")));
        chat.appendMessage(message(QStringLiteral("second"), QStringLiteral("One\nTwo"), 1));
        chat.show();
        // The second row has no date divider around its renderer layout.
        QTRY_VERIFY(chat.itemWidget(1) && chat.itemWidget(1)->layout());
        QCOMPARE(chat.itemWidget(1)->layout()->contentsMargins(), QMargins(12, 2, 12, 2));
        const auto body = [&] {
            return chat.itemWidget(1)->findChild<ChatMessageText *>(QStringLiteral("mamBody"));
        };
        QVERIFY(body());
        const int textHeight = body()->heightForWidth(480);
        for (int gap : { 0, 1, 5, 10, 11, -1, 4 }) {
            chat.setTheme(NativeChatBuiltins::classic(gap));
            // LongListWidget keeps the previous row visible while the new height settles.
            const int expected = qBound(0, gap, 10);
            QTRY_VERIFY(chat.itemWidget(1) && chat.itemWidget(1)->layout()
                        && chat.itemWidget(1)->layout()->contentsMargins()
                            == QMargins(12, expected / 2, 12, expected - expected / 2));
            const auto margins = chat.itemWidget(1)->layout()->contentsMargins();
            QCOMPARE(margins.left(), 12);
            QCOMPARE(margins.right(), 12);
            QVERIFY(body());
            QCOMPARE(body()->heightForWidth(480), textHeight);
        }
    }

    void classicAbsoluteTimeDoesNotDuplicate()
    {
        MamChatWidget chat;
        chat.resize(620, 280);
        chat.setHistoryLoading(true);
        chat.setTheme(NativeChatThemes::instance()->theme(QStringLiteral("classic")));
        auto view = message(QStringLiteral("classic-clock"), QStringLiteral("Clock text"));
        view.setDateTime(QDateTime::fromString(QStringLiteral("2026-10-18T10:08:51Z"), Qt::ISODate));
        chat.appendMessage(view);
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        const QString clock = view.dateTime().toLocalTime().toString(QStringLiteral("HH:mm:ss"));
        const auto bodyText = [&chat] {
            auto *row = chat.itemWidget(0);
            auto *body = row ? row->findChild<ChatMessageText *>(QStringLiteral("mamBody")) : nullptr;
            return body ? body->toPlainText() : QString();
        };
        QTRY_VERIFY(bodyText().contains(QStringLiteral("[") + clock + QStringLiteral("] <Peer> Clock text")));
        chat.setTimestampMode(ChatTimestamp::Mode::Clock);
        chat.setTimestampMode(ChatTimestamp::Mode::Relative);
        chat.hide();
        chat.show();
        QTRY_VERIFY(bodyText().contains(QStringLiteral("[") + clock + QStringLiteral("] <Peer> Clock text")));
        QCOMPARE(bodyText().count(clock), 1);
    }

    void quotedOwnMessageResolvesByMucStanzaId()
    {
        MamChatWidget chat;
        chat.setGroupChat(true);
        chat.setHistoryLoading(true);
        auto mine = message(QStringLiteral("my-client-id"), QStringLiteral("Mine"), 0, true);
        mine.setUserId(QStringLiteral("room@example.org/My Nick"));
        mine.setReactionTargetId(QStringLiteral("room-stanza-123"));
        chat.appendMessage(mine);
        auto other = message(QStringLiteral("other-id"), QStringLiteral("Other"), 1);
        other.setUserId(QStringLiteral("room@example.org/Other"));
        other.setReactionTargetId(QStringLiteral("room-stanza-456"));
        chat.appendMessage(other);
        QVERIFY(chat.replyReferencesLocalMessage({ QStringLiteral("room-stanza-123"), {}, {}, {} }));
        QVERIFY(chat.replyReferencesLocalMessage({ QStringLiteral("room-stanza-123"),
                                                   QStringLiteral("room@example.org/My Nick"), {}, {} }));
        QVERIFY(!chat.replyReferencesLocalMessage({ QStringLiteral("room-stanza-123"),
                                                    QStringLiteral("room@example.org/Other"), {}, {} }));
        QVERIFY(!chat.replyReferencesLocalMessage({ QStringLiteral("room-stanza-456"), {}, {}, {} }));
        QVERIFY(!chat.replyReferencesLocalMessage({ QStringLiteral("my-client-id"), {}, {}, {} }));
        QVERIFY(!chat.replyReferencesLocalMessage({ QStringLiteral("unknown"), {}, {}, {} }));
    }

    void hoverClockOnNoticesAndThemeAlerts()
    {
        for (const QString &themeId : { QStringLiteral("classic"), QStringLiteral("modern"),
                                        QStringLiteral("bubble") }) {
            const bool bubble = themeId == QLatin1String("bubble");
            MamChatWidget chat;
            chat.resize(700, 440);
            chat.setHistoryLoading(true);
            chat.setTheme(NativeChatThemes::instance()->theme(themeId));
            auto join = MessageView::mucJoinMessage(QStringLiteral("Peer"), 0, QStringLiteral("Peer joined"));
            const auto when = QDateTime::fromString(QStringLiteral("2026-10-18T10:42:00Z"), Qt::ISODate);
            join.setDateTime(when);
            chat.appendMessage(join);
            auto action = message(QStringLiteral("action"), QStringLiteral("waves"), 1);
            action.setEmote();
            chat.appendMessage(action);
            auto highlighted = message(QStringLiteral("alert"), QStringLiteral("please look"), 2);
            highlighted.setAlert();
            chat.appendMessage(highlighted);
            chat.appendMessage(message(QStringLiteral("plain"), QStringLiteral("ordinary message"), 3));
            chat.show();
            QTRY_VERIFY(chat.itemWidget(0) && chat.itemWidget(1) && chat.itemWidget(2) && chat.itemWidget(3));

            auto *row = chat.itemWidget(0);
            auto *time = row->findChild<QLabel *>(QStringLiteral("mamNoticeHoverTimestamp"));
            if (bubble) {
                QVERIFY(time);
                QCOMPARE(time->text(), when.toLocalTime().toString(QStringLiteral("HH:mm")));
                auto *effect = qobject_cast<QGraphicsOpacityEffect *>(time->graphicsEffect());
                QVERIFY(effect);
                QCOMPARE(effect->opacity(), 0.0);
                auto *noticeBubble = row->findChild<QWidget *>(QStringLiteral("mamBubble"));
                auto *regularTime = chat.itemWidget(2)->findChild<QLabel *>(QStringLiteral("mamTimestamp"));
                QVERIFY(noticeBubble && regularTime);
                QCOMPARE(time->font().family(), regularTime->font().family());
                QCOMPARE(time->font().pointSizeF(), regularTime->font().pointSizeF());
                QCOMPARE(time->palette().color(QPalette::Text), regularTime->palette().color(QPalette::Text));
                const auto centred = [row, noticeBubble] {
                    const int centre = noticeBubble->mapTo(row, QPoint(noticeBubble->width() / 2, 0)).x();
                    return qAbs(centre - row->width() / 2) <= 2;
                };
                QTRY_VERIFY(centred());
                QVERIFY(time->x() + time->width() <= noticeBubble->mapTo(row, QPoint()).x());
                QApplication::setActiveWindow(&chat);
                QTRY_VERIFY(chat.isActiveWindow());
                if (QGuiApplication::platformName() == QLatin1String("windows")) {
                    // Windows delivers queued enter events for the real cursor
                    // after show(). A fabricated enter on another row can be
                    // immediately overwritten by that pending pointer update.
                    QCursor::setPos(row->mapToGlobal(row->rect().center()));
                    QTRY_VERIFY(effect->opacity() > 0.99);
                    auto *other = chat.itemWidget(3);
                    QCursor::setPos(other->mapToGlobal(other->rect().center()));
                } else {
                    // Offscreen backends do not necessarily support cursor warping.
                    enterWidget(row);
                    QTRY_VERIFY(effect->opacity() > 0.99);
                    QEvent leave(QEvent::Leave);
                    QApplication::sendEvent(row, &leave);
                }
                QTRY_VERIFY(effect->opacity() < 0.01);
                QVERIFY(centred());
                chat.setLayoutDirection(Qt::RightToLeft);
                QTRY_VERIFY(centred());
                QTRY_VERIFY(time->x() >= noticeBubble->mapTo(row, QPoint()).x() + noticeBubble->width());
            } else {
                QVERIFY(!time);
            }

            auto *emoteRow = chat.itemWidget(1);
            QVERIFY(!emoteRow->findChild<QLabel *>(QStringLiteral("mamNoticeHoverTimestamp")));
            QVERIFY(!emoteRow->findChild<QLabel *>(QStringLiteral("mamAuthor")));
            if (themeId == QLatin1String("classic")) {
                QVERIFY(!emoteRow->findChild<QLabel *>(QStringLiteral("mamAvatar")));
                QVERIFY(!emoteRow->findChild<QLabel *>(QStringLiteral("mamTimestamp")));
            } else {
                QVERIFY(emoteRow->findChild<QLabel *>(QStringLiteral("mamAvatar")));
                QVERIFY(emoteRow->findChild<QLabel *>(QStringLiteral("mamTimestamp")));
                auto *emoteBody = emoteRow->findChild<ChatMessageText *>(QStringLiteral("mamBody"));
                QVERIFY(emoteBody);
                QCOMPARE(int(emoteBody->document()->begin().blockFormat().alignment()), int(Qt::AlignLeft));
            }
            auto *alertRow = chat.itemWidget(2);
            QCOMPARE(alertRow->property("alert").toBool(), true);
            if (themeId == QLatin1String("bubble")) {
                auto *emoteBubble = emoteRow->findChild<QWidget *>(QStringLiteral("mamBubble"));
                auto *alertBubble = alertRow->findChild<QWidget *>(QStringLiteral("mamBubble"));
                QVERIFY(emoteBubble && alertBubble);
                QCOMPARE(emoteBubble->property("tone").toString(), QStringLiteral("incoming"));
                QCOMPARE(emoteBubble->property("tailSide").toString(), QStringLiteral("none"));
                QCOMPARE(alertBubble->property("tone").toString(), QStringLiteral("alert"));
            } else {
                auto *body = alertRow->findChild<ChatMessageText *>();
                auto *plainRow = chat.itemWidget(3);
                auto *plainBody = plainRow->findChild<ChatMessageText *>();
                QVERIFY(body && plainBody);
                QVERIFY(body->font().bold());
                QVERIFY(body->document()->defaultFont().bold());
                QVERIFY(!plainBody->font().bold());
                const QColor color = body->palette().color(QPalette::Text);
                QVERIFY(color.red() > color.green());
                if (themeId == QLatin1String("modern")) {
                    // No extra marker or indentation compared with an ordinary message.
                    QVERIFY(!alertRow->findChild<QFrame *>(QStringLiteral("mamAlertMarker")));
                    QCOMPARE(body->mapTo(alertRow, QPoint()).x(), plainBody->mapTo(plainRow, QPoint()).x());
                }
                QFont changed = chat.font();
                changed.setPointSizeF(qMax(8.0, changed.pointSizeF() + 1.0));
                chat.setFont(changed);
                QTRY_VERIFY(body->font().bold());
            }
        }
    }

    void emoteMessageLayoutRespectsDirectionInBubbleAndModern()
    {
        for (const QString &themeId : { QStringLiteral("bubble"), QStringLiteral("modern"),
                                        QStringLiteral("classic") }) {
            MamChatWidget chat;
            chat.resize(800, 630);
            chat.setHistoryLoading(true);
            chat.setTheme(NativeChatThemes::instance()->theme(themeId));
            // Make the informational colour visibly different from ordinary text.
            chat.setInformationalColor(QColor(0, 170, 210));
            auto ownMessage = message(QStringLiteral("mine"), QStringLiteral("hello"), 0, true);
            auto ownAction = message(QStringLiteral("mine-action"), QStringLiteral("greets"), 1, true);
            ownAction.setEmote();
            auto incomingMessage = message(QStringLiteral("remote"), QStringLiteral("hi"), 2);
            auto incomingAction = message(QStringLiteral("remote-action"), QStringLiteral("waves"), 3);
            incomingAction.setEmote();
            chat.appendMessage(ownMessage);
            chat.appendMessage(ownAction);
            chat.appendMessage(incomingMessage);
            chat.appendMessage(incomingAction);
            chat.show();
            QTRY_VERIFY(chat.itemWidget(0) && chat.itemWidget(1) && chat.itemWidget(2) && chat.itemWidget(3));

            auto *ownRow = chat.itemWidget(0);
            auto *ownEmote = chat.itemWidget(1);
            auto *remoteRow = chat.itemWidget(2);
            auto *remoteEmote = chat.itemWidget(3);
            for (auto *row : { ownEmote, remoteEmote }) {
                QVERIFY(!row->findChild<QLabel *>(QStringLiteral("mamAuthor")));
                auto *body = row->findChild<ChatMessageText *>(QStringLiteral("mamBody"));
                QVERIFY(body);
                QCOMPARE(int(body->document()->begin().blockFormat().alignment()), int(Qt::AlignLeft));
                QVERIFY(!row->property("_psiMamInformational").toBool());
                QCOMPARE(bool(row->findChild<QLabel *>(QStringLiteral("mamAvatar"))),
                         themeId != QLatin1String("classic"));
                QCOMPARE(bool(row->findChild<QLabel *>(QStringLiteral("mamTimestamp"))),
                         themeId != QLatin1String("classic"));
            }
            auto *ownBody = ownEmote->findChild<ChatMessageText *>(QStringLiteral("mamBody"));
            auto *remoteBody = remoteEmote->findChild<ChatMessageText *>(QStringLiteral("mamBody"));
            if (themeId != QLatin1String("classic")) {
                QCOMPARE(ownBody->toPlainText(), QStringLiteral("*Me greets"));
                QCOMPARE(remoteBody->toPlainText(), QStringLiteral("*Peer waves"));
            }

            if (themeId == QLatin1String("bubble")) {
                auto *ownBubble = ownRow->findChild<QWidget *>(QStringLiteral("mamBubble"));
                auto *ownActionBubble = ownEmote->findChild<QWidget *>(QStringLiteral("mamBubble"));
                auto *remoteBubble = remoteRow->findChild<QWidget *>(QStringLiteral("mamBubble"));
                auto *remoteActionBubble = remoteEmote->findChild<QWidget *>(QStringLiteral("mamBubble"));
                QVERIFY(ownBubble && ownActionBubble && remoteBubble && remoteActionBubble);
                QCOMPARE(ownBubble->property("tailSide").toString(), QStringLiteral("right"));
                QCOMPARE(remoteBubble->property("tailSide").toString(), QStringLiteral("left"));
                QCOMPARE(ownActionBubble->property("tailSide").toString(), QStringLiteral("none"));
                QCOMPARE(remoteActionBubble->property("tailSide").toString(), QStringLiteral("none"));
                QCOMPARE(ownActionBubble->property("tone").toString(), QStringLiteral("own"));
                QCOMPARE(remoteActionBubble->property("tone").toString(), QStringLiteral("incoming"));
                QTRY_VERIFY(ownActionBubble->mapTo(ownEmote, QPoint()).x()
                            > remoteActionBubble->mapTo(remoteEmote, QPoint()).x());
            } else if (themeId == QLatin1String("modern")) {
                QCOMPARE(ownBody->mapTo(ownEmote, QPoint()).x(),
                         ownRow->findChild<ChatMessageText *>(QStringLiteral("mamBody"))
                             ->mapTo(ownRow, QPoint()).x());
                QCOMPARE(remoteBody->mapTo(remoteEmote, QPoint()).x(),
                         remoteRow->findChild<ChatMessageText *>(QStringLiteral("mamBody"))
                             ->mapTo(remoteRow, QPoint()).x());
            } else {
                QVERIFY(!ownEmote->findChild<QWidget *>(QStringLiteral("mamBubble")));
                QVERIFY(!remoteEmote->findChild<QWidget *>(QStringLiteral("mamBubble")));
                const auto ownText = ownBody->toPlainText();
                const auto remoteText = remoteBody->toPlainText();
                const auto ownTime = ownAction.dateTime().toLocalTime().toString(QStringLiteral("HH:mm:ss"));
                const auto remoteTime = incomingAction.dateTime().toLocalTime().toString(QStringLiteral("HH:mm:ss"));
                QVERIFY(ownText.contains(QStringLiteral("[") + ownTime + QStringLiteral("] *Me greets")));
                QVERIFY(remoteText.contains(QStringLiteral("[") + remoteTime + QStringLiteral("] *Peer waves")));
                QCOMPARE(ownText.count(QStringLiteral("*Me")), 1);
                QCOMPARE(remoteText.count(QStringLiteral("*Peer")), 1);
                QCOMPARE(ownBody->palette().color(QPalette::Text),
                         ownRow->findChild<ChatMessageText *>(QStringLiteral("mamBody"))
                             ->palette().color(QPalette::Text));
                QCOMPARE(remoteBody->palette().color(QPalette::Text),
                         remoteRow->findChild<ChatMessageText *>(QStringLiteral("mamBody"))
                             ->palette().color(QPalette::Text));
            }
        }
    }

    void emoteUsesSenderPrefixWithoutChangingStoredMessage()
    {
        MamChatWidget chat;
        chat.resize(500, 280);
        chat.setHistoryLoading(true);
        auto action = message(QStringLiteral("action"), QStringLiteral("танцует"));
        action.setEmote();
        action.setNick(QStringLiteral("Алиса <&>"));
        chat.appendMessage(action);
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        auto *body = chat.itemWidget(0)->findChild<ChatMessageText *>();
        QVERIFY(body);
        QCOMPARE(body->toPlainText(), QStringLiteral("*Алиса <&> танцует"));
        QCOMPARE(chat.messageCount(), 1);
        // Regular messages are not decorated with the emote prefix.
        chat.appendMessage(message(QStringLiteral("normal"), QStringLiteral("танцует"), 1));
        QTRY_VERIFY(chat.itemWidget(1));
        QCOMPARE(chat.itemWidget(1)->findChild<ChatMessageText *>()->toPlainText(), QStringLiteral("танцует"));
    }

    void legacyHistoryWithoutServerIdsPreservesLiveTailAndSeparateMessages()
    {
        // Old XMPP servers may have neither MAM nor XEP-0359 IDs. History
        // loading must never replace the live tail or deduplicate equal text
        // and timestamps without a proven local identity.
        for (bool room : { false, true }) {
            MamChatWidget chat;
            chat.setGroupChat(room);
            chat.setHistoryLoading(true);
            auto live = message(QString(), QStringLiteral("same text"), 20);
            chat.appendMessage(live);

            auto older1 = message(QString(), QStringLiteral("same text"), 0);
            older1.setHistoryId(101);
            older1.setSpooled(true);
            auto older2 = message(QString(), QStringLiteral("same text"), 0);
            older2.setHistoryId(102);
            older2.setSpooled(true);
            QCOMPARE(chat.prependArchivePage({ { QString(), older1 }, { QString(), older2 } }), 2);
            QCOMPARE(chat.messageCount(), 3);

            // The same local records can arrive again from a delayed read.
            QCOMPARE(chat.prependArchivePage({ { QString(), older1 }, { QString(), older2 } }), 0);
            QCOMPARE(chat.messageCount(), 3);

            // No server ID: a genuinely new delivery with the same payload
            // cannot be mistaken for a known archived message.
            chat.appendMessage(message(QString(), QStringLiteral("same text"), 20));
            QCOMPARE(chat.messageCount(), 4);
        }
    }

    void distinctPayloadsWithReusedClientIdAreNotDiscarded()
    {
        MamChatWidget chat;
        chat.setHistoryLoading(true);
        chat.appendMessage(message("same-id", "first"));
        chat.appendMessage(message("same-id", "second", 1));
        QCOMPARE(chat.messageCount(), 2);
    }

    void resolvedCorrectionUpdatesKnownArchiveKeyWithoutMovingOriginalTime()
    {
        MamChatWidget chat;
        chat.resize(400, 250);
        chat.setHistoryLoading(true);
        auto original = message("a", "original");
        original.setHistoryId(1);
        chat.prependArchivePage({ qMakePair(QString("uid-a"), original) });
        auto corrected = original;
        corrected.setMessageId("b");
        corrected.setReplaceId("a");
        corrected.setPlainText("corrected");
        corrected.setRevisionTime(original.dateTime().addSecs(30));
        chat.prependArchivePage({ qMakePair(QString("uid-a"), corrected) });
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        QCOMPARE(chat.messageCount(), 1);
        QCOMPARE(chat.itemWidget(0)->findChild<ChatMessageText *>()->toPlainText(), QString("corrected"));
        QCOMPARE(chat.itemWidget(0)->findChild<QLabel *>("mamTimestamp")->toolTip(),
                 MamChatWidget::fullTimestamp(original.dateTime()));
    }

    void reactionsReplaceAnActorsWholeSetAndSurviveLateMessageArrival()
    {
        MamChatWidget chat;
        chat.resize(400, 250);
        chat.setHistoryLoading(true);
        MessageView reaction(MessageView::Reactions);
        reaction.setReactionsId("original");
        reaction.setReactions({ QString::fromUtf8("👍"), QString::fromUtf8("❤️") });
        chat.appendMessage(reaction);
        chat.appendMessage(message("original", "hello"));
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        QCOMPARE(chat.messageCount(), 1);
        const auto chips = chat.itemWidget(0)->findChildren<QPushButton *>("mamReactionChip");
        QCOMPARE(chips.size(), 2);
#if QT_VERSION < QT_VERSION_CHECK(6, 9, 0)
        for (auto *chip : chips)
            QCOMPARE(chip->font().family(), EmojiSupport::platformFamily());
#endif
        reaction.setReactions({ QString::fromUtf8("❤️") });
        chat.appendMessage(reaction);
        QTRY_COMPARE(chat.itemWidget(0)->findChildren<QPushButton *>("mamReactionChip").size(), 1);
        QSignalSpy outgoing(&chat, &MamChatWidget::outgoingReactions);
        chat.toggleReaction("original", QString::fromUtf8("❤️"));
        QCOMPARE(outgoing.size(), 1);
        QCOMPARE(qvariant_cast<QSet<QString>>(outgoing.first().at(1)).size(), 1);
        chat.toggleReaction("original", QString::fromUtf8("❤️"));
        QCOMPARE(qvariant_cast<QSet<QString>>(outgoing.last().at(1)).size(), 0);
        reaction.setReactions({});
        chat.appendMessage(reaction);
        QTRY_VERIFY(chat.itemWidget(0)->findChildren<QPushButton *>("mamReactionChip").isEmpty());
    }

    void quickReactionsUseSharedRankingAndCountOnlyAdditions()
    {
        MamChatWidget chat;
        QStringList ranked;
        for (int i = 0; i < 16; ++i)
            ranked.append(QString::number(i));
        QStringList recorded;
        chat.setReactionRanking([&ranked] { return ranked; }, {},
                                [&recorded](const QString &emoji) { recorded.append(emoji); });
        const auto buttons = [&chat] {
            return chat.findChildren<QPushButton *>(QStringLiteral("mamQuickReaction"));
        };
        QCOMPARE(buttons().size(), 10);
        QCOMPARE(buttons().first()->text(), ranked.first());
        ranked.move(15, 0);
        chat.setQuickReactionsExpanded(true);
        QCOMPARE(buttons().size(), 10);
        QCOMPARE(buttons().first()->text(), ranked.first());
        auto original = message("ranked-reaction", "hello");
        original.setReactionTargetId("ranked-origin");
        chat.appendMessage(original);
        const QString emoji = QString::fromUtf8("🔥");
        chat.toggleReaction("ranked-origin", emoji);
        QCOMPARE(recorded, QStringList { emoji });
        chat.toggleReaction("ranked-origin", emoji);
        QCOMPARE(recorded, QStringList { emoji });
    }

    void floatingReactionBarUsesPsiChooserSignalAndOriginalTarget()
    {
        MamChatWidget chat;
        chat.resize(500, 250);
        chat.setHistoryLoading(true);
        auto original = message("client-id", "hello");
        original.setReactionTargetId("origin-id");
        chat.appendMessage(original);
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        QEvent enter(QEvent::Enter);
        QApplication::sendEvent(chat.itemWidget(0), &enter);
        auto *bar = chat.findChild<QFrame *>("mamMessageActions");
        QTRY_VERIFY(bar->isVisible());
        const auto quick = bar->findChildren<QPushButton *>(QStringLiteral("mamQuickReaction"));
        QCOMPARE(quick.size(), 3);
        QCOMPARE(quick.at(0)->toolTip(), QStringLiteral("thumbs up"));
        QCOMPARE(quick.at(1)->toolTip(), QStringLiteral("fire"));
        QCOMPARE(quick.at(2)->toolTip(), QStringLiteral("red heart"));
#if QT_VERSION < QT_VERSION_CHECK(6, 9, 0)
        for (auto *button : quick)
            QCOMPARE(button->font().family(), EmojiSupport::platformFamily());
#endif
        QSignalSpy chooser(&chat, &MamChatWidget::emojiChooserRequested);
        auto      *choose = bar->findChild<QPushButton *>("mamChooseReaction");
        QTest::mouseClick(choose, Qt::LeftButton);
        QCOMPARE(chooser.size(), 1);
        QCOMPARE(chooser.first().first().toString(), QString("origin-id"));
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(bar, &leave);
        QTRY_VERIFY(!bar->isVisible());
    }

    void messageActionsRemainVisibleAcrossRowChildrenAndPadding()
    {
        MamChatWidget chat;
        chat.resize(600, 400);
        chat.setHistoryLoading(true);
        auto own = message("actions-client", "Message text<br>Second line<br>Third line", 0, true);
        own.setReactionTargetId("actions-origin");
        own.setRetractionTargetId("actions-client");
        chat.appendMessage(own);
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        auto *row = chat.itemWidget(0);
        auto *body = row->findChild<ChatMessageText *>();
        auto *author = row->findChild<QLabel *>("mamAuthor");
        auto *bar = chat.findChild<QFrame *>("mamMessageActions");
        QVERIFY(bar);
        auto *opacity = qobject_cast<QGraphicsOpacityEffect *>(bar->graphicsEffect());
        QVERIFY(body && author && opacity);

        QTest::mouseMove(body->viewport(), body->viewport()->rect().center());
        QTRY_VERIFY(bar->isVisible());
        QTRY_COMPARE(opacity->opacity(), 1.0);
        // The right/bottom padding belongs to the message row but to none of
        // its text widgets. No child Enter follows the text viewport's Leave.
        const QPoint padding(row->width() - 3, row->height() - 3);
        QVERIFY(!body->viewport()->rect().contains(body->viewport()->mapFrom(row, padding)));
        QTest::mouseMove(row, padding);
        QTest::qWait(350); // Longer than hide delay plus fade duration.
        QVERIFY(bar->isVisible());
        QCOMPARE(opacity->opacity(), 1.0);
        QTest::mouseMove(author, author->rect().center());
        QTest::mouseMove(row, padding);
        QTest::qWait(350);
        QVERIFY(bar->isVisible());
        QCOMPARE(opacity->opacity(), 1.0);

        auto *choose = bar->findChild<QPushButton *>("mamChooseReaction");
        auto *more = bar->findChild<QPushButton *>("mamMoreActions");
        QVERIFY(choose && more && more->isVisible());
        QTest::mouseMove(choose, choose->rect().center());
        QTest::qWait(350);
        QVERIFY(bar->isVisible());
        QCOMPARE(opacity->opacity(), 1.0);
        auto *quick = bar->findChild<QPushButton *>("mamQuickReaction");
        QVERIFY(quick && quick->isVisible());
        QTest::mouseMove(quick, quick->rect().center());
        QTest::qWait(350);
        QVERIFY(bar->isVisible());
        QCOMPARE(opacity->opacity(), 1.0);
        QTest::mouseMove(more, more->rect().center());
        QTest::qWait(350);
        QVERIFY(bar->isVisible());
        QCOMPARE(opacity->opacity(), 1.0);

        const QPoint outside(chat.viewport()->width() / 2, chat.viewport()->height() - 3);
        QVERIFY(!QRect(row->mapTo(chat.viewport(), QPoint()), row->size()).contains(outside));
        QTest::mouseMove(chat.viewport(), outside);
        QTRY_VERIFY(!bar->isVisible());
    }

    void messageActionsKeepRetractionBehindMoreMenu()
    {
        MamChatWidget chat;
        chat.resize(500, 250);
        chat.setHistoryLoading(true);
        auto own = message("message-id", "mine", 0, true);
        own.setReactionTargetId("origin-id");
        own.setRetractionTargetId("message-id");
        chat.appendMessage(own);
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        QEvent enter(QEvent::Enter);
        QApplication::sendEvent(chat.itemWidget(0), &enter);
        auto *bar = chat.findChild<QFrame *>("mamMessageActions");
        QTRY_VERIFY(bar->isVisible());
        // Left to right: quick slot, react, more. No direct retract button.
        auto *quick  = bar->findChild<QWidget *>("mamQuickReactions");
        auto *choose = bar->findChild<QPushButton *>("mamChooseReaction");
        auto *more   = bar->findChild<QPushButton *>("mamMoreActions");
        QVERIFY(quick && choose && more);
        QVERIFY(more->isVisible());
        QCOMPARE(quick->maximumWidth(), 0);
        QVERIFY(choose->mapTo(bar, QPoint()).x() < more->mapTo(bar, QPoint()).x());
        for (auto *button : bar->findChildren<QPushButton *>())
            QVERIFY(!button->text().contains("Retract"));

        // Expanding quick reactions grows leftwards; react/more stay put.
        const QPoint chooseAt = choose->mapTo(chat.viewport(), QPoint());
        QApplication::sendEvent(choose, &enter);
        QTRY_VERIFY(quick->maximumWidth() > 0);
        QTRY_COMPARE(quick->maximumWidth(), quick->layout()->sizeHint().width());
        QCOMPARE(choose->mapTo(chat.viewport(), QPoint()), chooseAt);
        QVERIFY(quick->mapTo(bar, QPoint()).x() < choose->mapTo(bar, QPoint()).x());

        // XEP-0424: a direct chat retracts message@id, not the origin-id.
        QSignalSpy retraction(&chat, &MamChatWidget::outgoingMessageRetraction);
        more->click();
        auto *retract = chat.findChild<QAction *>("mamRetractMessage");
        QVERIFY(retract);
        retract->trigger();
        QCOMPARE(retraction.size(), 1);
        QCOMPARE(retraction.first().first().toString(), QString("message-id"));
        QTRY_COMPARE(chat.itemWidget(0)->findChild<ChatMessageText *>()->toPlainText(), QString("Message retracted"));
        if (auto *menu = chat.findChild<QMenu *>("mamMessageMenu"))
            menu->hide();
    }

    void peerMessageActionsHaveNoMoreMenu()
    {
        MamChatWidget chat;
        chat.resize(500, 250);
        chat.setHistoryLoading(true);
        chat.appendMessage(message("peer-id", "theirs"));
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        QEvent enter(QEvent::Enter);
        QApplication::sendEvent(chat.itemWidget(0), &enter);
        auto *bar = chat.findChild<QFrame *>("mamMessageActions");
        QTRY_VERIFY(bar->isVisible());
        QVERIFY(bar->findChild<QPushButton *>("mamChooseReaction")->isVisible());
        QVERIFY(!bar->findChild<QPushButton *>("mamMoreActions")->isVisible());
    }

    void roomRowLearnsArchiveStanzaIdForActions()
    {
        MamChatWidget room;
        room.setGroupChat(true);
        room.resize(500, 250);
        room.setHistoryLoading(true);
        // Live copy without a room-assigned stanza-id: only the bounded
        // legacy message@id fallback, addressed through a local row key.
        room.appendMessage(message("client-id", "hello"));
        room.show();
        QTRY_VERIFY(room.itemWidget(0));
        QEvent enter(QEvent::Enter);
        QApplication::sendEvent(room.itemWidget(0), &enter);
        auto *bar = room.findChild<QFrame *>("mamMessageActions");
        QTRY_VERIFY(bar->isVisible());
        QSignalSpy chooser(&room, &MamChatWidget::emojiChooserRequested);
        bar->findChild<QPushButton *>("mamChooseReaction")->click();
        QCOMPARE(chooser.size(), 1);
        QVERIFY(chooser.last().first().toString().startsWith(QStringLiteral("legacy-row:")));

        // The archived copy of the same message carries the stanza-id.
        auto archived = message("client-id", "hello");
        archived.setReactionTargetId("room-stanza-id");
        archived.setRetractionTargetId("room-stanza-id");
        archived.setSpooled(true);
        QCOMPARE(room.prependArchivePage({ qMakePair(QString("room-stanza-id"), archived) }), 0);
        QCOMPARE(room.messageCount(), 1);
        QTRY_VERIFY(room.itemWidget(0));
        QApplication::sendEvent(room.itemWidget(0), &enter);
        QTRY_VERIFY(bar->isVisible());
        bar->findChild<QPushButton *>("mamChooseReaction")->click();
        QCOMPARE(chooser.size(), 2);
        QCOMPARE(chooser.last().first().toString(), QString("room-stanza-id"));
    }

    void forwardedFormattingIsInertAcrossThemes()
    {
        for (const auto &theme : { QString("classic"), QString("modern"), QString("bubble") }) {
            MamChatWidget chat;
            chat.resize(640, 720);
            chat.setTheme(NativeChatThemes::instance()->theme(theme), theme == "classic");
            chat.setHistoryLoading(true);
            ChatReply quote;
            quote.author = "Forwarded from Alice";
            quote.text = "*bold* https://example.org <img src='file:///private'>\n" + QString(3, QChar(96))
                + "\n*code*\n" + QString(3, QChar(96));
            for (int i = 0; i < 3; ++i) {
                auto row = message(QString::number(i), "comment", i + 1);
                quote.unstyled = i == 1;
                if (i == 2) {
                    quote.styles = QByteArray(quote.text.size(), 0);
                    quote.styles[1] = 2;
                    row.setReply(ChatReply { "missing", "peer", "Peer", "outer excerpt" });
                }
                row.setForwardedQuote(quote);
                chat.appendMessage(row);
            }
            chat.show();
            chat.setHistoryLoading(false);
            for (int i = 0; i < 3; ++i) {
                QTRY_VERIFY(chat.itemWidget(i));
                auto *preview = chat.itemWidget(i)->findChild<MessagePreview *>("mamForwardedQuote");
                QVERIFY(preview);
                auto *doc = preview->findChild<QTextEdit *>("previewText")->document();
                const auto bold = doc->find("bold");
                QVERIFY(!bold.isNull());
                QCOMPARE(bold.charFormat().fontWeight() >= QFont::Bold, i == 0);
                if (i == 2) {
                    QVERIFY(doc->find("b").charFormat().fontItalic());
                    QVERIFY(chat.itemWidget(i)->findChild<MessagePreview *>("mamReplyPreview"));
                }
                QVERIFY(!doc->find("https").charFormat().isAnchor());
                QVERIFY(doc->toPlainText().contains("<img src='file:///private'>"));
                QVERIFY(doc->toPlainText().contains("*code*"));
            }
            chat.selectMessageRange(0, 2);
            chat.copySelectedMessages();
            const auto expected = QString(quote.text).replace(QLatin1Char('\n'), QStringLiteral("\n> "));
            QCOMPARE(QApplication::clipboard()->text().count(expected), 3);
        }
    }

    void passiveAttachmentPreviewNeverOpensMedia()
    {
        FileSharingDeviceOpener opener;
        MamChatWidget chat;
        chat.resize(600, 320);
        chat.setMediaOpener(&opener);
        chat.show();
        ChatReply quote;
        quote.author = "Forwarded message";
        quote.unstyled = true;
        quote.text = "voice.ogg · audio/ogg · 1:04 (download unavailable)\n<share id='voice'/>";
        for (int pass = 0; pass < 2; ++pass) {
            chat.clearMessages();
            chat.setHistoryLoading(true);
            for (int i = 0; i < 40; ++i) {
                auto row = message(QString::number(i), "comment", i + 1);
                row.setForwardedQuote(quote);
                chat.appendMessage(row);
            }
            chat.setHistoryLoading(false);
            chat.scrollToIndex(0, MamChatWidget::Alignment::Top);
            QTRY_VERIFY(chat.itemWidget(0));
            auto *preview = chat.itemWidget(0)->findChild<MessagePreview *>("mamForwardedQuote");
            QVERIFY(preview);
            QVERIFY(preview->findChild<QTextEdit *>("previewText")->toPlainText().contains("<share id='voice'/>"));
            chat.selectMessageRange(0, 1);
            chat.copySelectedMessages();
            QCOMPARE(QApplication::clipboard()->text().count("voice.ogg"), 2);
            QVERIFY(chat.loadedMediaItems().isEmpty());
            QCOMPARE(opener.opens, 0);
            QCOMPARE(opener.saves, 0);
        }
    }

    void forwardedQuoteIsInertEvenIfAnInnerIdMatchesAnotherRow()
    {
        MamChatWidget chat;
        chat.resize(550, 460);
        chat.setHistoryLoading(true);
        chat.appendMessage(message("collision", "Unrelated local text"));
        const auto when = QDateTime::fromString(QStringLiteral("2024-01-01T10:00:00Z"), Qt::ISODate);
        const ChatReply quote { "collision", {}, "Forwarded from Alex", "<b>literal</b>", when };
        auto bare = message("outer", {}, 1);
        bare.setForwardedQuote(quote);
        chat.appendMessage(bare);
        auto annotated = message("annotated", "My comment", 2, true);
        annotated.setForwardedQuote(quote);
        chat.appendMessage(annotated);
        chat.show();
        chat.setHistoryLoading(false);

        for (int i : { 1, 2 }) {
            QTRY_VERIFY(chat.itemWidget(i));
            auto *preview = chat.itemWidget(i)->findChild<MessagePreview *>("mamForwardedQuote");
            QVERIFY(preview);
            QCOMPARE(preview->findChild<QLabel *>("previewTitle")->text(), quote.author);
            QCOMPARE(preview->findChild<QTextEdit *>("previewText")->toPlainText(), quote.text);
            QCOMPARE(preview->property("_psiQuotedAt").toDateTime(), when);
            QVERIFY(!chat.itemWidget(i)->findChild<MessagePreview *>("mamReplyPreview"));
        }
        QCOMPARE(chat.itemWidget(2)->findChild<QTextEdit *>("mamBody")->toPlainText(), QString("My comment"));
        chat.selectMessageRange(1, 2);
        chat.copySelectedMessages();
        const auto copied = QApplication::clipboard()->text();
        QCOMPARE(copied.count(quote.text), 2);
        QVERIFY(copied.contains("My comment"));
        QVERIFY(!copied.contains("Unrelated local text"));

        MessageView retract(MessageView::MessageRetraction);
        retract.setRetractionId("outer");
        chat.appendMessage(retract);
        QTRY_VERIFY(chat.itemWidget(1) && !chat.itemWidget(1)->findChild<MessagePreview *>("mamForwardedQuote"));
        QVERIFY(chat.itemWidget(2)->findChild<MessagePreview *>("mamForwardedQuote"));
    }

    void plainTextQuoteIsNotResolvedToAnIdLessRoomRow()
    {
        // In a room without stanza-ids every row's reaction target is empty;
        // an id-less quote must keep its own author and text, not "resolve"
        // to whichever row happens to be the only candidate.
        MamChatWidget room;
        room.setGroupChat(true);
        room.resize(500, 300);
        room.setHistoryLoading(true);
        auto other = message("m1", "unrelated message", 1);
        other.setUserId(QStringLiteral("room@example.org/Peer"));
        room.appendMessage(other);
        auto answer = message("m2", "> Vitozz:\n> quoted\nanswer", 2);
        answer.setUserId(QStringLiteral("room@example.org/Me"));
        answer.setReply({ {}, {}, "Vitozz", "quoted" }, "answer", true);
        room.appendMessage(answer);
        room.show();
        QTRY_VERIFY(room.itemWidget(1));
        auto *preview = room.itemWidget(1)->findChild<MessagePreview *>("mamReplyPreview");
        QVERIFY(preview);
        QCOMPARE(preview->property("replyResolved").toBool(), false);
        QCOMPARE(room.itemWidget(1)->findChild<ChatMessageText *>()->toPlainText(), QString("answer"));
        auto *title = preview->findChild<QLabel *>("previewTitle");
        QVERIFY(title);
        QCOMPARE(title->text(), QString("Vitozz"));
        QVERIFY(!title->isHidden());

        // A quote without an author shows no placeholder heading at all.
        auto anonymous = message("m3", "> quoted\nanswer", 3);
        anonymous.setUserId(QStringLiteral("room@example.org/Me"));
        anonymous.setReply({ {}, {}, {}, "quoted" }, "answer", true);
        room.appendMessage(anonymous);
        QTRY_VERIFY(room.itemWidget(2));
        auto *bare = room.itemWidget(2)->findChild<MessagePreview *>("mamReplyPreview");
        QVERIFY(bare);
        auto *bareTitle = bare->findChild<QLabel *>("previewTitle");
        QVERIFY(bareTitle);
        QVERIFY(bareTitle->text().isEmpty());
        QVERIFY(bareTitle->isHidden());
    }

    void legacyMucReactionsUseBoundedMessageIdWindow()
    {
        // A room without stanza-ids (old ejabberd, no MAM). Twelve messages;
        // rows 9 and 10 reuse the same message@id.
        MamChatWidget room;
        room.setGroupChat(true);
        room.resize(500, 1800);
        room.setHistoryLoading(true);
        const auto base = QDateTime::fromString(QStringLiteral("2026-10-18T10:00:00Z"), Qt::ISODate);
        for (int i = 0; i < 12; ++i) {
            const QString id = (i == 9 || i == 10) ? QStringLiteral("dup") : QStringLiteral("m%1").arg(i);
            auto row = message(id, QStringLiteral("body %1").arg(i), i);
            row.setUserId(QStringLiteral("room@example.org/Peer"));
            room.appendMessage(row);
        }
        room.show();
        for (int i = 0; i < 12; ++i)
            QTRY_VERIFY(room.itemWidget(i));
        const auto legacyKey = [&room](int index) {
            return QStringLiteral("legacy-row:") + room.itemWidget(index)->property("_psiMamRowKey").toString();
        };
        const auto chips = [&room](int index) {
            auto *row = room.itemWidget(index);
            return row ? row->findChildren<QPushButton *>("mamReactionChip").size() : -1;
        };
        const auto incoming = [&](const QString &id, int seconds) {
            MessageView event(MessageView::Reactions);
            event.setReactionsId(id);
            event.setReactions({ QString::fromUtf8("🔥") });
            event.setNick(QStringLiteral("Other"));
            event.setUserId(QStringLiteral("room@example.org/Other"));
            event.setDateTime(base.addSecs(seconds));
            room.appendMessage(event);
        };

        // Sending: message@id goes on the wire, the row key never does.
        QSignalSpy outgoing(&room, &MamChatWidget::outgoingReactions);
        room.toggleReaction(legacyKey(11), QString::fromUtf8("👍"));
        QCOMPARE(outgoing.size(), 1);
        QCOMPARE(outgoing.last().first().toString(), QString("m11"));
        QTRY_COMPARE(chips(11), 1);

        // Row 1 is outside the last ten messages; row 9 is shadowed by the
        // newer row 10 with the same id. Neither may be addressed.
        room.toggleReaction(legacyKey(1), QString::fromUtf8("👍"));
        room.toggleReaction(legacyKey(9), QString::fromUtf8("👍"));
        QCOMPARE(outgoing.size(), 1);
        room.toggleReaction(legacyKey(10), QString::fromUtf8("👍"));
        QCOMPARE(outgoing.size(), 2);
        QCOMPARE(outgoing.last().first().toString(), QString("dup"));

        // Receiving: walk back at most ten messages; the newest match wins.
        incoming(QStringLiteral("m2"), 100);
        QTRY_COMPARE(chips(2), 1);
        incoming(QStringLiteral("m1"), 100);
        incoming(QStringLiteral("dup"), 100);
        QTRY_COMPARE(chips(10), 2); // Our 👍 and their 🔥.
        QCOMPARE(chips(1), 0);
        QCOMPARE(chips(9), 0);

        // Replayed history: messages newer than the reaction do not count.
        incoming(QStringLiteral("m11"), 5);
        incoming(QStringLiteral("m0"), 5);
        QTRY_COMPARE(chips(0), 1);
        QCOMPARE(chips(11), 1);
    }

    void olderArchiveReactionCannotReplaceNewLiveSet()
    {
        MamChatWidget chat;
        chat.resize(400, 250);
        chat.setHistoryLoading(true);
        chat.appendMessage(message("original", "hello"));
        MessageView current(MessageView::Reactions);
        current.setReactionsId("original");
        current.setReactions({ QString::fromUtf8("❤️") });
        chat.appendMessage(current);
        auto old = current;
        old.setReactions({ QString::fromUtf8("👍") });
        old.setDateTime(current.dateTime().addSecs(-60));
        old.setSpooled(true);
        chat.appendMessage(old);
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        const auto chips = chat.itemWidget(0)->findChildren<QPushButton *>("mamReactionChip");
        QCOMPARE(chips.size(), 1);
        QVERIFY(chips.first()->text().contains(QString::fromUtf8("❤️")));
    }

    void retractionRequiresTheOriginalSenderAndDoesNotCreateARow()
    {
        MamChatWidget chat;
        chat.resize(400, 250);
        chat.setHistoryLoading(true);
        chat.appendMessage(message("original", "visible"));
        chat.show();
        MessageView event(MessageView::MessageRetraction);
        event.setRetractionId("original");
        event.setLocal(true); // Our account cannot retract a peer's message.
        chat.appendMessage(event);
        QTRY_VERIFY(chat.itemWidget(0));
        QCOMPARE(chat.itemWidget(0)->findChild<ChatMessageText *>()->toPlainText(), QString("visible"));
        event.setLocal(false);
        chat.appendMessage(event);
        QTRY_COMPARE(chat.itemWidget(0)->findChild<ChatMessageText *>()->toPlainText(), QString("Message retracted"));
        QCOMPARE(chat.messageCount(), 1);
        MessageView receipt(MessageView::DeliveryReceipt);
        receipt.setMessageId("original");
        chat.appendMessage(receipt);
        QCOMPARE(chat.messageCount(), 1);
    }

    void deliveryAndDisplayedMarkersUpdateTimestampChecksAndNeverRegress()
    {
        MamChatWidget chat;
        // A large font separates x-height from cap height by several pixels,
        // so a check sized to the line box fails the alignment check below.
        QFont font = chat.font();
        font.setPixelSize(28);
        chat.setFont(font);
        chat.resize(720, 360);
        chat.setHistoryLoading(true);
        chat.appendMessage(message("out-1", "one", 1, true));
        chat.appendMessage(message("out-2", "two", 2, true));
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0) && chat.itemWidget(1));

        MessageView delivered(MessageView::DeliveryReceipt);
        delivered.setMessageId("out-1");
        chat.appendMessage(delivered);
        QTRY_VERIFY(chat.itemWidget(0) && chat.itemWidget(0)->findChild<QLabel *>("mamDeliveryIndicator"));
        QCOMPARE(chat.itemWidget(0)->findChild<QLabel *>("mamDeliveryIndicator")->property("deliveryState").toString(),
                     QString("delivered"));
        auto *single = chat.itemWidget(0)->findChild<QLabel *>("mamDeliveryIndicator");
        QVERIFY(single->text().isEmpty()); // No font-dependent Unicode ticks.
        const auto *timestamp = chat.itemWidget(0)->findChild<QLabel *>("mamTimestamp");
        const QFontMetrics timestampMetrics(timestamp->font());
        // The icon's widget occupies the complete timestamp line box so the
        // check vertex can be painted at the text baseline inside that box.
        QCOMPARE(single->height(), timestampMetrics.height());
        // Measure the painted ink: the checks stand on the timestamp baseline
        // and reach midway between the x-height and the cap height, so they
        // suit both digit ("22:43") and lowercase ("minutes ago") timestamps.
        const auto inkRows = [](QWidget *widget) {
            const QImage image = widget->grab().toImage().convertToFormat(QImage::Format_ARGB32);
            const qreal  ratio = image.devicePixelRatio();
            int          top = -1, bottom = -1;
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x)
                    if (qAlpha(image.pixel(x, y)) > 64
                        && qGray(image.pixel(x, y)) < qGray(widget->palette().color(QPalette::Window).rgb()) - 40) {
                        if (top < 0)
                            top = y;
                        bottom = y;
                        break;
                    }
            return qMakePair(qRound(top / ratio), qRound(bottom / ratio));
        };
        const int baseline = timestampMetrics.ascent();
        const auto ink = inkRows(single);
        QVERIFY2(ink.first >= 0, "Delivery check painted nothing");
        QVERIFY2(qAbs(ink.second - baseline) <= 1, "Check vertex is not on the timestamp baseline");
        const QFontMetricsF exact(timestamp->font());
        // inkRows reports rounded logical pixel rows, not continuous glyph
        // extents. Round the expected row before applying the one-pixel budget.
        QVERIFY2(qAbs(ink.first - qRound(baseline - (exact.xHeight() + exact.capHeight()) / 2.0)) <= 1,
                 "Check top is not midway between the x-height and the cap height");
        const int singleWidth = single->width();
        QVERIFY(singleWidth > 0);
        QCOMPARE(single->palette().color(QPalette::WindowText),
                 chat.itemWidget(0)->findChild<QLabel *>("mamTimestamp")->palette().color(QPalette::WindowText));
        QVERIFY(!chat.itemWidget(1)->findChild<QLabel *>("mamDeliveryIndicator"));

        MessageView read(MessageView::DisplayedMarker);
        read.setMessageId("out-2");
        chat.appendMessage(read);
        QTRY_VERIFY(chat.itemWidget(0) && chat.itemWidget(0)->findChild<QLabel *>("mamDeliveryIndicator"));
        QCOMPARE(chat.itemWidget(0)->findChild<QLabel *>("mamDeliveryIndicator")->property("deliveryState").toString(),
                     QString("read"));
        QTRY_VERIFY(chat.itemWidget(1) && chat.itemWidget(1)->findChild<QLabel *>("mamDeliveryIndicator"));
        QCOMPARE(chat.itemWidget(1)->findChild<QLabel *>("mamDeliveryIndicator")->toolTip(),
                     QString("Read"));
        auto *doubleChecks = chat.itemWidget(1)->findChild<QLabel *>("mamDeliveryIndicator");
        QVERIFY(doubleChecks->text().isEmpty());
        QCOMPARE(doubleChecks->height(), timestampMetrics.height());
        QCOMPARE(inkRows(doubleChecks), ink); // Both states share one vertical alignment.
        // What the user sees: in the laid-out timestamp group, the checks
        // occupy the same rows as lowercase timestamp text. Psi derives the
        // timestamp font from the chat font in points, whose fractional
        // metrics shifted the checks by a pixel, so try several sizes.
        const auto alignedWithText = [&chat](const QFont &chatFont) {
            chat.setFont(chatFont);
            auto *row   = chat.itemWidget(1);
            auto *time  = row->findChild<QLabel *>("mamTimestamp");
            auto *marks = row->findChild<QLabel *>("mamDeliveryIndicator");
            auto *group = time->parentWidget();
            const auto rows = [group](const QString &text, QWidget *widget) {
                qobject_cast<QLabel *>(group->findChild<QLabel *>("mamTimestamp"))->setText(text);
                group->layout()->activate();
                const QImage image      = group->grab().toImage().convertToFormat(QImage::Format_ARGB32);
                const qreal  ratio      = image.devicePixelRatio();
                const int    background = qGray(image.pixel(0, 0)); // above lowercase text
                const QRect  rect       = widget->geometry();
                int          top = -1, bottom = -1;
                for (int y = 0; y < image.height(); ++y)
                    for (int x = qRound(rect.left() * ratio); x <= qRound(rect.right() * ratio) && x < image.width(); ++x)
                        if (qAbs(qGray(image.pixel(x, y)) - background) > 48) {
                            if (top < 0)
                                top = y;
                            bottom = y;
                            break;
                        }
                return qMakePair(top, bottom);
            };
            const auto lower  = rows(QStringLiteral("xxxx"), time);
            const auto digits = rows(QStringLiteral("0000"), time);
            const auto checks = rows(QStringLiteral("xxxx"), marks);
            // On the baseline, no taller than digits, at least as tall as
            // lowercase. Text hinting and antialiased vector edges can occupy
            // adjacent raster rows, especially at fractional DPR. Keep the
            // same one-device-pixel budget at both ends of the painted mark.
            if (lower.first < 0 || digits.first < 0 || checks.first < 0 || qAbs(checks.second - lower.second) > 1
                || checks.first < digits.first - 1 || checks.first > lower.first + 1) {
                qWarning() << chatFont << "lowercase rows" << lower << "digit rows" << digits << "check rows" << checks;
                return false;
            }
            return true;
        };
        for (const qreal points : { 8.0, 9.0, 10.0, 11.0, 12.5, 14.0 }) {
            QFont pointFont = font;
            pointFont.setPointSizeF(points);
            QVERIFY2(alignedWithText(pointFont), "Checks are not aligned with the timestamp text");
        }
        QVERIFY2(alignedWithText(font), "Checks are not aligned with the timestamp text");
        QVERIFY(doubleChecks->width() > singleWidth);
        QVERIFY(doubleChecks->width() < singleWidth * 2); // Overlap, not two separate glyphs.

        read.setMessageId("out-1"); // A stale marker may not roll back the cursor.
        chat.appendMessage(read);
        QCOMPARE(chat.itemWidget(1)->findChild<QLabel *>("mamDeliveryIndicator")->property("deliveryState").toString(),
                 QString("read"));

        // A history prepend shifts indices, not the semantic read cursor.
        auto older = message("out-0", "older", 0, true);
        older.setHistoryId(10);
        chat.prependArchivePage({ qMakePair(QString("older-archive"), older) });
        QTRY_VERIFY(chat.itemWidget(0) && chat.itemWidget(0)->findChild<QLabel *>("mamDeliveryIndicator"));
        QCOMPARE(chat.itemWidget(0)->findChild<QLabel *>("mamDeliveryIndicator")->property("deliveryState").toString(),
                     QString("read"));
    }

    void archiveReadMarkerIsAppliedWhenTargetArrivesOnAnOlderPage()
    {
        MamChatWidget chat;
        chat.resize(520, 320);
        chat.setHistoryLoading(true);
        MessageView marker(MessageView::DisplayedMarker);
        marker.setMessageId("archived-out");
        chat.appendMessage(marker); // Newest MAM page contains marker, not target.
        QCOMPARE(chat.messageCount(), 0);

        auto original = message("archived-out", "older outgoing", 0, true);
        original.setHistoryId(10);
        chat.prependArchivePage({ qMakePair(QString("older-mam-id"), original) });
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0) && chat.itemWidget(0)->findChild<QLabel *>("mamDeliveryIndicator"));
        QCOMPARE(chat.itemWidget(0)->findChild<QLabel *>("mamDeliveryIndicator")->property("deliveryState").toString(),
                 QString("read"));
        QCOMPARE(chat.messageCount(), 1);
    }

    void visibleMarkableIncomingMessagesAdvanceCursorOnlyOnce()
    {
        MamChatWidget chat;
        chat.resize(520, 320);
        chat.setHistoryLoading(true);
        auto first = message("in-1", "first", 1);
        first.setMarkable(true);
        chat.appendMessage(first);
        auto second = message("in-2", "second", 2);
        second.setMarkable(true);
        chat.appendMessage(second);
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0) && chat.itemWidget(1));
        QCOMPARE(chat.takeVisibleMarkableIncomingId(), QString("in-2"));
        QCOMPARE(chat.takeVisibleMarkableIncomingId(), QString());
        // Receiving a delivery event never affects the outgoing read cursor.
        MessageView receipt(MessageView::DeliveryReceipt);
        receipt.setMessageId("in-1");
        chat.appendMessage(receipt);
        QCOMPARE(chat.takeVisibleMarkableIncomingId(), QString());
    }

    void savedOwnDisplayedMarkerPreventsResendingAfterReopen_data()
    {
        QTest::addColumn<bool>("markerFirst");
        QTest::newRow("marker-before-messages") << true;
        QTest::newRow("marker-after-messages") << false;
    }
    void savedOwnDisplayedMarkerPreventsResendingAfterReopen()
    {
        QFETCH(bool, markerFirst);
        for (int reopening = 0; reopening < 2; ++reopening) {
            MamChatWidget chat;
            chat.resize(520, 320);
            chat.setHistoryLoading(true);
            auto first = message("in-1", "first", 1);
            first.setMarkable(true);
            auto second = message("in-2", "second", 2);
            second.setMarkable(true);
            MessageView marker(MessageView::DisplayedMarker);
            marker.setLocal(true);
            marker.setSpooled(true);
            marker.setMessageId("in-2");
            if (markerFirst)
                chat.appendMessage(marker);
            chat.prependArchivePage({ { "archive-1", first }, { "archive-2", second } });
            if (!markerFirst)
                chat.appendMessage(marker);
            chat.show();
            QTRY_VERIFY(chat.itemWidget(0) && chat.itemWidget(1));
            QCOMPARE(chat.messageCount(), 2); // The marker is never a row.
            QCOMPARE(chat.takeVisibleMarkableIncomingId(), QString());

            auto next = message("in-3", "new unread message", 3);
            next.setMarkable(true);
            chat.appendMessage(next);
            QTRY_VERIFY(chat.itemWidget(2));
            QCOMPARE(chat.takeVisibleMarkableIncomingId(), QString("in-3"));
            marker.setMessageId("in-1"); // Older replay must not move backwards.
            chat.appendMessage(marker);
            QCOMPARE(chat.takeVisibleMarkableIncomingId(), QString());
        }
    }

    void persistentDisplayedCursorCoversPagesBeforeItsUnloadedTarget()
    {
        MamChatWidget chat;
        chat.resize(520, 320);
        chat.setHistoryLoading(true);
        const auto time = message("anchor", "read already", 3).dateTime();
        chat.restoreDisplayedIncoming("anchor", time, 30);
        auto older = message("older", "older page", 1);
        older.setMarkable(true);
        older.setHistoryId(10);
        chat.prependArchivePage({ { "older-uid", older } });
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        QCOMPARE(chat.takeVisibleMarkableIncomingId(), QString());

        auto sameTimeOlder = message("earlier-at-same-time", "same timestamp, older event", 3);
        sameTimeOlder.setMarkable(true);
        sameTimeOlder.setHistoryId(29);
        chat.appendMessage(sameTimeOlder);
        QTRY_VERIFY(chat.itemWidget(1));
        QCOMPARE(chat.takeVisibleMarkableIncomingId(), QString());

        auto newer = message("newer", "same timestamp, newer event", 3);
        newer.setMarkable(true);
        newer.setHistoryId(31);
        chat.appendMessage(newer);
        // The insert sorts before another row at the same timestamp. Its
        // existing neighbour can be materialized before the new row is ready.
        QTRY_VERIFY(chat.itemWidget(1) && chat.itemWidget(1)->property("_psiMamRowKey").toString() == "edb:31");
        QCOMPARE(chat.takeVisibleMarkableIncomingId(), QString("newer"));
        QCOMPARE(chat.takeVisibleMarkableIncomingId(), QString());

        auto next = message("next", "another message at the same time", 3);
        next.setMarkable(true);
        next.setHistoryId(32);
        chat.appendMessage(next);
        QTRY_VERIFY(chat.itemWidget(1) && chat.itemWidget(1)->property("_psiMamRowKey").toString() == "edb:32");
        QCOMPARE(chat.takeVisibleMarkableIncomingId(), QString("next"));
        QCOMPARE(chat.takeVisibleMarkableIncomingId(), QString());

        chat.clearMessages();
        chat.appendMessage(older);
        QTRY_VERIFY(chat.itemWidget(0));
        QCOMPARE(chat.takeVisibleMarkableIncomingId(), QString("older"));
    }

    void storedMessageMaskNeedsNoProtocolEventsInTheVisiblePage()
    {
        MamChatWidget chat;
        chat.resize(520, 320);
        chat.setHistoryLoading(true);
        auto incoming = message("read-incoming", "already read", 1);
        incoming.setMarkable(true);
        incoming.setHistoryId(10);
        incoming.setMessageState(MessageState::Displayed);
        auto outgoing = message("edited-outgoing", "retracted original text", 2, true);
        outgoing.setHistoryId(20);
        outgoing.setMessageState(MessageState::Displayed | MessageState::Delivered | MessageState::Edited | MessageState::Retracted);
        chat.prependArchivePage({ { "incoming-uid", incoming }, { "outgoing-uid", outgoing } });
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0) && chat.itemWidget(1));
        QCOMPARE(chat.takeVisibleMarkableIncomingId(), QString());
        const auto verifyOutgoing = [&chat] {
            auto *row = chat.itemWidget(1);
            QVERIFY(row);
            auto *indicator = row->findChild<QWidget *>("mamDeliveryIndicator");
            QVERIFY(indicator);
            QCOMPARE(indicator->property("deliveryState").toString(), QString("read"));
            QVERIFY(row->findChild<QWidget *>("mamEditedIndicator"));
            QVERIFY(row->findChild<QWidget *>("mamRetractedIndicator"));
            auto *body = row->findChild<ChatMessageText *>();
            QVERIFY(body);
            QCOMPARE(body->toPlainText(), QString("Message retracted"));
        };
        verifyOutgoing();
        chat.selectMessageRange(1, 1);
        chat.copySelectedMessages();
        QVERIFY(!QApplication::clipboard()->text().contains("retracted original text"));
        chat.cancelMessageSelection();

        for (int i = 0; i < 150; ++i)
            chat.appendMessage(message(QString::number(i), "newer message", i + 3));
        chat.scrollToEnd();
        QTRY_VERIFY(!chat.itemWidget(1));
        chat.scrollToIndex(0, Mattermost::LongListWidget::Alignment::Top);
        QTRY_VERIFY(chat.itemWidget(0) && chat.itemWidget(1));
        verifyOutgoing(); // Recreated QWidgets inherit state from the message.
        QCOMPARE(chat.takeVisibleMarkableIncomingId(), QString());
    }

    void staleRevisionCannotResurrectAStoredRetraction()
    {
        MamChatWidget chat;
        chat.resize(520, 320);
        chat.setHistoryLoading(true);
        auto original = message("original", "hidden text", 1);
        original.setHistoryId(10);
        original.setMessageState(MessageState::Retracted);
        chat.prependArchivePage({ { "original-uid", original } });
        auto edit = message("edit", "also hidden", 2);
        edit.setReplaceId("original");
        chat.appendMessage(edit); // Live events have no persisted-state mask.
        chat.show();
        QCOMPARE(chat.messageCount(), 1);
        QTRY_VERIFY(chat.itemWidget(0));
        auto *body = chat.itemWidget(0)->findChild<ChatMessageText *>();
        QVERIFY(body);
        QCOMPARE(body->toPlainText(), QString("Message retracted"));
        QVERIFY(chat.itemWidget(0)->findChild<QWidget *>("mamEditedIndicator"));
    }

    void chatLinkClicksFollowLiveTimelineSetting()
    {
        QWidget timeline;
        QWidget preview(&timeline);
        ChatMessageText body(&preview);
        timeline.resize(450, 80);
        preview.resize(timeline.size());
        body.resize(preview.size());
        const QString href = QStringLiteral("https://example.org/path");
        body.setRichText(QStringLiteral("<a href='https://example.org/path'>click here</a>"));
        timeline.show();
        QTRY_VERIFY(body.viewport()->isVisible());
        QTextCursor cursor(body.document());
        cursor.setPosition(3);
        const auto point = body.cursorRect(cursor).center();
        QCOMPARE(body.anchorAt(point), href);
        QSignalSpy opened(URLObject::getInstance(), &URLObject::openURL);

        QTest::mousePress(body.viewport(), Qt::LeftButton, Qt::NoModifier, point);
        timeline.setProperty(ChatInteraction::OpenLinksOnClick, false);
        QTest::mouseRelease(body.viewport(), Qt::LeftButton, Qt::NoModifier, point);
        QTest::mouseClick(body.viewport(), Qt::LeftButton, Qt::NoModifier, point);
        QCOMPARE(opened.size(), 0);
        QCOMPARE(body.anchorAt(point), href);

        timeline.setProperty(ChatInteraction::OpenLinksOnClick, true);
        QTest::mouseClick(body.viewport(), Qt::LeftButton, Qt::NoModifier, point);
        QCOMPARE(opened.size(), 1);
        QCOMPARE(opened.takeFirst().first().toString(), href);
    }

    void directLinkClickOpensOnceWithoutStealingDragSelection()
    {
        ChatMessageText body;
        body.resize(450, 80);
        body.setRichText(QStringLiteral("Before <a href='https://example.org/path'>click here</a> after"));
        body.show();
        QTRY_VERIFY(body.viewport()->isVisible());

        const QString href = QStringLiteral("https://example.org/path");
        QTextCursor cursor = body.document()->find(QStringLiteral("click here"));
        QVERIFY(!cursor.isNull());
        cursor.setPosition(cursor.selectionStart() + 3); // Inside the anchor, not at its right edge.
        const QPoint link = body.cursorRect(cursor).center();
        QCOMPARE(body.anchorAt(link), href);
        QSignalSpy opened(URLObject::getInstance(), &URLObject::openURL);
        QVERIFY(opened.isValid());

        QTest::mouseClick(body.viewport(), Qt::LeftButton, Qt::NoModifier, link);
        QCOMPARE(opened.size(), 1);
        QCOMPARE(opened.takeFirst().first().toString(), href);

        // An ordinary drag beginning on an anchor selects text, not a URL.
        const QPoint beyond = link + QPoint(QApplication::startDragDistance() + 35, 0);
        QTest::mousePress(body.viewport(), Qt::LeftButton, Qt::NoModifier, link);
        QTest::mouseMove(body.viewport(), beyond);
        QTest::mouseRelease(body.viewport(), Qt::LeftButton, Qt::NoModifier, beyond);
        QCOMPARE(opened.size(), 0);

        // A whole-message selection replaces the text interaction mode.
        body.setWholeMessageSelectionMode(true);
        QTest::mouseClick(body.viewport(), Qt::LeftButton, Qt::NoModifier, link);
        QCOMPARE(opened.size(), 0);
    }

    void linkContextMenuSelectsLinkFillingWholeMessage()
    {
        // A message that is only a link: the anchor touches both ends of the
        // per-message document, where cursor movement stops succeeding.
        ChatMessageText body;
        body.resize(400, 80);
        body.setRichText(QStringLiteral("<a href=\"mailto:user@example.org\">user@example.org</a>"));
        body.show();
        QVERIFY(QTest::qWaitForWindowExposed(&body));
        const QString link = QStringLiteral("user@example.org");
        for (const int at : { 1, int(link.size()) - 1 }) {
            QTextCursor probe(body.document());
            probe.setPosition(at);
            const QPoint position = body.cursorRect(probe).center();
            QVERIFY(!body.anchorAt(position).isEmpty());
            std::unique_ptr<QMenu> menu(body.createStandardContextMenu(position));
            QVERIFY(menu);
            QCOMPARE(body.textCursor().selectedText(), link);
        }
    }

    void largeSimsImageGetsItsOwnParagraphEvenWithCaption()
    {
        FileSharingDeviceOpener opener;
        opener.accounts.insert(QStringLiteral("account-a"), &opener);
        FileSharingItem image(QStringLiteral("image/png"));
        image.preview_ = QImage(240, 140, QImage::Format_RGB32);
        image.preview_.fill(Qt::green);
        opener.items.insert(QStringLiteral("photo"), &image);

        ChatMessageText body;
        body.setMediaOpener(&opener);
        body.setRichText(QStringLiteral("Short comment <share id=\"photo\" account=\"account-a\"/> continued"));
        const auto doc = body.document();
        QCOMPARE(doc->blockCount(), 3);
        QCOMPARE(doc->begin().text(), QStringLiteral("Short comment "));
        const auto media = doc->begin().next();
        QCOMPARE(media.text(), QString(QChar::ObjectReplacementCharacter));
        QVERIFY(media.begin().fragment().charFormat().isImageFormat());
        QCOMPARE(media.begin().fragment().charFormat().toImageFormat().name(), QStringLiteral("share:photo"));
        QCOMPARE(media.next().text(), QStringLiteral(" continued"));
        QVERIFY(body.heightForWidth(500) >= 140 + 2 * body.fontMetrics().height());
    }

    void videoTilesUseViewerAndKeepLinks()
    {
        FileSharingDeviceOpener opener;
        opener.accounts.insert(QStringLiteral("account-a"), &opener);
        FileSharingItem image(QStringLiteral("image/png")), video(QStringLiteral("video/mp4"));
        image.preview_ = QImage(240, 140, QImage::Format_RGB32);
        image.preview_.fill(Qt::green);
        video.source_ = QUrl(QStringLiteral("https://example.org/movie.mp4?sig=a%2Bb"));
        video.cached_ = false;
        opener.items.insert(QStringLiteral("photo"), &image);
        opener.items.insert(QStringLiteral("movie"), &video);

        ChatMessageText body;
        body.setMediaOpener(&opener);
        QUrl opened;
        body.setVideoOpenHandler([&opened](const QUrl &url, qint64, bool) {
            opened = url;
            return true;
        });
        const auto photo = QStringLiteral("<share id=\"photo\" account=\"account-a\"/>");
        const auto movie = QStringLiteral("<share id=\"movie\" account=\"account-a\"/>");
        body.setRichText(photo + QStringLiteral("&nbsp;<br/>") + movie + QStringLiteral(" caption ")
                         + movie + QStringLiteral(" ") + movie);
        auto *doc = body.document();
        QCOMPARE(doc->blockCount(), 3);
        QCOMPARE(doc->begin().text(), QString(QChar::ObjectReplacementCharacter));
        QCOMPARE(doc->begin().next().text().trimmed(), QStringLiteral("caption"));
        QCOMPARE(doc->lastBlock().text(), QString(QChar::ObjectReplacementCharacter));
        body.resize(520, body.heightForWidth(520) + 4);
        body.show();
        QVERIFY(QTest::qWaitForWindowExposed(&body));
        Psi::ImageGridLayout::Options options;
        options.maxWidth = qMin(options.maxWidth, int(doc->textWidth()));
        const auto grid = Psi::ImageGridLayout::calculate({image.preview_.size(), QSize(320, 180)}, options);
        const QPoint origin = body.cursorRect(QTextCursor(doc)).topLeft();
        const QPoint point = origin + grid.items.at(1).center();
        QVERIFY(body.imageAt(origin + grid.items.first().center()));
        QVERIFY(!body.imageAt(point));
        QVERIFY(body.objectAt(point));
        QCOMPARE(body.objectAt(point)->stringProperty(PsiTextView::VideoLink), video.source_.toString(QUrl::FullyEncoded));
        QVERIFY(opened.isEmpty());
        QCOMPARE(opener.opens, 0);
        QTest::mouseClick(body.viewport(), Qt::LeftButton, Qt::NoModifier, point);
        QCOMPARE(opened, QUrl(QStringLiteral("share:movie?account=account-a")));
    }

    void adjacentLargeImagesUseResponsiveGrid()
    {
        FileSharingDeviceOpener opener;
        opener.accounts.insert(QStringLiteral("account-a"), &opener);
        FileSharingItem first(QStringLiteral("image/png"));
        FileSharingItem second(QStringLiteral("image/png"));
        first.preview_ = QImage(240, 140, QImage::Format_RGB32);
        second.preview_ = QImage(180, 120, QImage::Format_RGB32);
        first.preview_.fill(Qt::green);
        second.preview_.fill(Qt::blue);
        opener.items.insert(QStringLiteral("first"), &first);
        opener.items.insert(QStringLiteral("second"), &second);

        ChatMessageText body;
        body.setMediaOpener(&opener);
        body.setRichText(QStringLiteral("Before <share id=\"first\" account=\"account-a\"/>"
                                        "<br/><share id=\"second\" account=\"account-a\"/> after"));
        const QTextDocument *doc = body.document();
        QCOMPARE(doc->blockCount(), 3);
        QCOMPARE(doc->begin().text(), QStringLiteral("Before "));
        const auto gallery = doc->begin().next();
        QCOMPARE(gallery.text(), QString(QChar::ObjectReplacementCharacter));
        QCOMPARE(gallery.next().text(), QStringLiteral(" after"));
        const int wideHeight = body.heightForWidth(520);
        const int narrowHeight = body.heightForWidth(220);
        QVERIFY(narrowHeight > wideHeight);

        body.resize(520, wideHeight + 4);
        body.show();
        QVERIFY(QTest::qWaitForWindowExposed(&body));
        for (int width : { 520, 220, 520 }) {
            const int measured = body.heightForWidth(width);
            body.resize(width, measured + 4);
            QTRY_VERIFY(qAbs(doc->textWidth() - body.viewport()->width()) <= 1);
            QVERIFY(qAbs(int(std::ceil(doc->size().height())) - measured) <= 1);

            Psi::ImageGridLayout::Options options;
            options.maxWidth = qMin(options.maxWidth, int(doc->textWidth()));
            const auto grid = Psi::ImageGridLayout::calculate({first.preview_.size(), second.preview_.size()}, options);
            QCOMPARE(int(grid.items.size()), 2);
            QTextCursor cursor(body.document());
            cursor.setPosition(gallery.position());
            const QPoint origin = body.cursorRect(cursor).topLeft();
            QTRY_VERIFY(body.imageAt(origin + grid.items.at(0).center()));
            QTRY_VERIFY(body.imageAt(origin + grid.items.at(1).center()));
            QCOMPARE(body.imageAt(origin + grid.items.at(0).center())->name(), QStringLiteral("share:first"));
            QCOMPARE(body.imageAt(origin + grid.items.at(1).center())->name(), QStringLiteral("share:second"));

            // Check actual painting (not just geometry/hit calculation).
            const QImage shot = body.viewport()->grab().toImage();
            const qreal dpr = shot.devicePixelRatio();
            for (int i = 0; i < grid.items.size(); ++i) {
                const QPoint at = origin + grid.items.at(i).center();
                const QPoint pixel(qRound(at.x() * dpr), qRound(at.y() * dpr));
                QVERIFY(shot.rect().contains(pixel));
                QCOMPARE(shot.pixelColor(pixel), QColor(i == 0 ? Qt::green : Qt::blue));
            }
            const QRect firstTile = grid.items.at(0);
            const QPoint gap = width == 520
                ? QPoint(firstTile.right() + 2, firstTile.center().y())
                : QPoint(firstTile.center().x(), firstTile.bottom() + 2);
            QVERIFY(!body.imageAt(origin + gap));
            if (width == 520)
                QCOMPARE(firstTile.y(), grid.items.at(1).y());
            else
                QVERIFY(firstTile.bottom() < grid.items.at(1).top());
        }

        body.selectAll();
        body.copy();
        const QString copied = QApplication::clipboard()->text();
        QVERIFY(copied.contains(QStringLiteral("Before")));
        QVERIFY(copied.contains(QStringLiteral("after")));
        QVERIFY(!copied.contains(QChar::ObjectReplacementCharacter));

        // Reply previews still cap image row height and can expand the grid.
        body.setMaximumImageHeight(40);
        QVERIFY(body.heightForWidth(220) < narrowHeight);
        QVERIFY(body.hasImagesTallerThan(40, 220));
        body.setMaximumImageHeight(0);
        QCOMPARE(body.heightForWidth(220), narrowHeight);

        // A caption is a boundary, not part of a gallery. The two images
        // remain independent native image objects in their own paragraphs.
        body.setRichText(QStringLiteral("<share id=\"first\" account=\"account-a\"/> caption "
                                        "<share id=\"second\" account=\"account-a\"/>"));
        QCOMPARE(body.document()->blockCount(), 3);
        auto block = body.document()->begin();
        QVERIFY(block.begin().fragment().charFormat().isImageFormat());
        QCOMPARE(block.next().text(), QStringLiteral(" caption "));
        QVERIFY(block.next().next().begin().fragment().charFormat().isImageFormat());
    }

    void gallerySeparatesImagesMatchingTheChatBackground()
    {
        for (const QColor &background : { QColor(Qt::white), QColor(Qt::black) }) {
            FileSharingDeviceOpener opener;
            FileSharingItem first(QStringLiteral("image/png"));
            FileSharingItem second(QStringLiteral("image/png"));
            first.preview_ = QImage(160, 160, QImage::Format_RGB32);
            second.preview_ = first.preview_;
            first.preview_.fill(background);
            second.preview_.fill(background);
            opener.items.insert(QStringLiteral("first"), &first);
            opener.items.insert(QStringLiteral("second"), &second);

            ChatMessageText body;
            QPalette palette = body.palette();
            palette.setColor(QPalette::Base, background);
            palette.setColor(QPalette::Text, background == Qt::white ? Qt::black : Qt::white);
            body.setPalette(palette);
            body.viewport()->setBackgroundRole(QPalette::Base);
            body.viewport()->setAutoFillBackground(true);
            body.setMediaOpener(&opener);
            body.setRichText(QStringLiteral("<share id=\"first\"/><share id=\"second\"/>"));
            body.resize(520, body.heightForWidth(520) + 4);
            body.show();
            QVERIFY(QTest::qWaitForWindowExposed(&body));

            for (int width : { 520, 180 }) {
                body.resize(width, body.heightForWidth(width) + 4);
                QTRY_VERIFY(qAbs(body.document()->textWidth() - body.viewport()->width()) <= 1);
                Psi::ImageGridLayout::Options options;
                options.maxWidth = qMin(options.maxWidth, int(body.document()->textWidth()));
                const auto grid = Psi::ImageGridLayout::calculate(
                    {first.preview_.size(), second.preview_.size()}, options);
                QCOMPARE(int(grid.items.size()), 2);
                const QPoint origin = body.cursorRect(QTextCursor(body.document())).topLeft();
                const QImage shot = body.viewport()->grab().toImage();
                const auto pixel = [&](QPoint point) {
                    const auto dpr = shot.devicePixelRatio();
                    point += origin;
                    return shot.pixelColor(qRound(point.x() * dpr), qRound(point.y() * dpr));
                };
                const auto tile = grid.items.first();
                const QPoint gap = width == 520
                    ? QPoint(tile.right() + 2, tile.center().y())
                    : QPoint(tile.center().x(), tile.bottom() + 2);
                QCOMPARE(pixel(gap), background);
                QVERIFY(!body.imageAt(origin + gap));
                for (const auto &item : grid.items) {
                    QCOMPARE(pixel(item.center()), background);
                    // Sample the inner border with tolerance for fractional
                    // device-pixel alignment on High DPI displays.
                    bool visibleBorder = false;
                    for (int offset = 0; offset <= 2; ++offset) {
                        const QPoint edge = width == 520
                            ? QPoint(item.left() + offset, item.center().y())
                            : QPoint(item.center().x(), item.top() + offset);
                        visibleBorder |= pixel(edge) != background;
                    }
                    QVERIFY(visibleBorder);
                }
            }
        }
    }

    void repeatedPendingImagesJoinGallery()
    {
        FileSharingDeviceOpener opener;
        FileSharingItem photo(QStringLiteral("image/png"));
        photo.cached_ = false;
        photo.preview_ = QImage(24, 24, QImage::Format_RGB32);
        photo.preview_.fill(Qt::red);
        opener.items.insert(QStringLiteral("photo"), &photo);
        ChatMessageText body;
        body.setMediaOpener(&opener);
        const auto tag = QStringLiteral("<share id=\"photo\" auto=\"1048576\"/>");
        body.setRichText(tag + QStringLiteral("<br/><br/>") + tag);
        QCOMPARE(body.toPlainText().count(QStringLiteral("test.7z")), 2);
        photo.cached_ = true;
        emit photo.downloadFinished();
        QTRY_COMPARE(body.toPlainText(), QString(QChar::ObjectReplacementCharacter));
    }

    void galleryIncludesImagesDecodedLater()
    {
        FileSharingDeviceOpener opener;
        FileSharingItem first(QStringLiteral("image/png"));
        FileSharingItem second(QStringLiteral("image/png"));
        FileSharingItem third(QStringLiteral("image/png"));
        first.preview_ = QImage(240, 160, QImage::Format_RGB32);
        second.preview_ = QImage(200, 160, QImage::Format_RGB32);
        third.preview_ = QImage(160, 160, QImage::Format_RGB32);
        first.preview_.fill(Qt::red);
        second.preview_.fill(Qt::green);
        third.preview_.fill(Qt::blue);
        third.cached_ = false;
        third.downloadsItself_ = true;
        opener.items.insert(QStringLiteral("first"), &first);
        opener.items.insert(QStringLiteral("second"), &second);
        opener.items.insert(QStringLiteral("third"), &third);

        ChatMessageText body;
        body.setMediaOpener(&opener);
        body.setRichText(QStringLiteral("<share id=\"first\"/><share id=\"second\"/>"
                                        "<share id=\"third\" auto=\"1048576\"/> trailing caption"));
        QCOMPARE(third.autoLimits_.size(), 1);
        QVERIFY(body.toPlainText().contains(QStringLiteral("test.7z")));
        body.resize(600, 500);
        body.show();
        QVERIFY(QTest::qWaitForWindowExposed(&body));

        // One gallery and exactly two markers surround the pending share.
        QCOMPARE(body.toPlainText().count(QChar::ObjectReplacementCharacter), 3);
        third.cached_ = true;
        emit third.downloadFinished();
        QTRY_COMPARE(body.document()->blockCount(), 2);
        QTRY_COMPARE(body.document()->begin().text(), QString(QChar::ObjectReplacementCharacter));
        QTRY_COMPARE(body.document()->begin().next().text(), QStringLiteral(" trailing caption"));
        QCOMPARE(third.autoLimits_.size(), 1); // regrouping never restarts a download
        Psi::ImageGridLayout::Options options;
        options.maxWidth = qMin(options.maxWidth, int(body.document()->textWidth()));
        const auto grid = Psi::ImageGridLayout::calculate(
            {first.preview_.size(), second.preview_.size(), third.preview_.size()}, options);
        QCOMPARE(int(grid.items.size()), 3);
        QTextCursor cursor(body.document());
        const QPoint origin = body.cursorRect(cursor).topLeft();
        const QStringList names { QStringLiteral("share:first"), QStringLiteral("share:second"),
                                  QStringLiteral("share:third") };
        for (int i = 0; i < grid.items.size(); ++i) {
            QTRY_VERIFY(body.imageAt(origin + grid.items.at(i).center()));
            QCOMPARE(body.imageAt(origin + grid.items.at(i).center())->name(), names.at(i));
        }
    }

    void galleryImageActionsTargetTheClickedTile()
    {
        FileSharingDeviceOpener opener;
        FileSharingItem first(QStringLiteral("image/png"));
        FileSharingItem second(QStringLiteral("image/png"));
        first.preview_ = QImage(240, 140, QImage::Format_RGB32);
        second.preview_ = QImage(180, 120, QImage::Format_RGB32);
        first.preview_.fill(Qt::green);
        second.preview_.fill(Qt::blue);
        first.source_ = QUrl(QStringLiteral("https://example.org/first"));
        second.source_ = QUrl(QStringLiteral("https://example.org/second"));
        opener.items.insert(QStringLiteral("first"), &first);
        opener.items.insert(QStringLiteral("second"), &second);

        MamChatWidget chat;
        chat.resize(780, 600);
        chat.setMediaOpener(&opener);
        chat.setHistoryLoading(true);
        chat.setTheme(NativeChatThemes::instance()->theme(QStringLiteral("bubble")));
        chat.appendMessage(message(QStringLiteral("gallery"), QStringLiteral("<share id=\"first\"/><share id=\"second\"/>")));
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        auto *body = chat.itemWidget(0)->findChild<ChatMessageText *>(QStringLiteral("mamBody"));
        QVERIFY(body);
        QTRY_VERIFY(body->viewport()->width() > 100);
        QTRY_VERIFY(body->document()->textWidth() > 100);
        QCOMPARE(body->toPlainText(), QString(QChar::ObjectReplacementCharacter));

        Psi::ImageGridLayout::Options options;
        options.maxWidth = qMin(options.maxWidth, int(body->document()->textWidth()));
        const auto grid = Psi::ImageGridLayout::calculate({first.preview_.size(), second.preview_.size()}, options);
        QCOMPARE(int(grid.items.size()), 2);
        QTextCursor cursor(body->document());
        const QPoint click = body->cursorRect(cursor).topLeft() + grid.items.at(1).center();
        QTRY_VERIFY(body->viewport()->rect().contains(click));
        QTRY_VERIFY(body->imageAt(click));
        QCOMPARE(body->imageAt(click)->name(), QStringLiteral("share:second"));

        QContextMenuEvent context(QContextMenuEvent::Mouse, click, body->viewport()->mapToGlobal(click));
        QApplication::sendEvent(body->viewport(), &context);
        auto *menu = chat.findChild<QMenu *>(QStringLiteral("mamMessageContextMenu"));
        QVERIFY(menu);
        auto *copyImage = menu->findChild<QAction *>(QStringLiteral("mamCopyImage"));
        auto *copyLink = menu->findChild<QAction *>(QStringLiteral("mamCopyImageLink"));
        QVERIFY(copyImage && copyLink);
        copyImage->trigger();
        QCOMPARE(QApplication::clipboard()->image().size(), second.preview_.size());
        QCOMPARE(QApplication::clipboard()->image().pixelColor(0, 0), QColor(Qt::blue));
        copyLink->trigger();
        QCOMPARE(QApplication::clipboard()->text(), second.source_.toString());
        menu->close();
    }

    void smallInlineMediaStaysWithTextAtDoubleFontThreshold()
    {
        FileSharingDeviceOpener opener;
        opener.accounts.insert(QStringLiteral("account-a"), &opener);
        FileSharingItem image(QStringLiteral("image/png"));
        image.preview_ = QImage(12, 12, QImage::Format_RGB32);
        image.preview_.fill(Qt::red);
        opener.items.insert(QStringLiteral("tiny"), &image);

        ChatMessageText body;
        body.setMediaOpener(&opener);
        body.setRichText(QStringLiteral("Before <share id=\"tiny\" account=\"account-a\"/> after"));
        QCOMPARE(body.document()->blockCount(), 1);
        const auto text = body.document()->begin().text();
        QVERIFY(text.startsWith(QStringLiteral("Before ")));
        QVERIFY(text.contains(QChar::ObjectReplacementCharacter));
        QVERIFY(text.endsWith(QStringLiteral(" after")));
    }

    void mediaInsertedAfterInitialRenderingAlsoGetsParagraph()
    {
        FileSharingDeviceOpener opener;
        opener.accounts.insert(QStringLiteral("account-a"), &opener);
        FileSharingItem image(QStringLiteral("image/png"));
        image.preview_ = QImage(12, 12, QImage::Format_RGB32);
        image.preview_.fill(Qt::red);
        opener.items.insert(QStringLiteral("tiny"), &image);

        ChatMessageText body;
        body.setMediaOpener(&opener);
        body.setRichText(QStringLiteral("Prefix <share id=\"tiny\" account=\"account-a\"/> suffix"));
        QCOMPARE(body.document()->blockCount(), 1);

        // Like PsiTextView's async download callback, replace an existing inline
        // image object with a bigger decoded preview after initial layout.
        const auto first = body.document()->begin().text();
        const int at = first.indexOf(QChar::ObjectReplacementCharacter);
        QVERIFY(at >= 0);
        QTextCursor cursor(body.document());
        cursor.setPosition(at);
        cursor.setPosition(at + 1, QTextCursor::KeepAnchor);
        QTextImageFormat largeImage;
        largeImage.setName(QStringLiteral("async-large"));
        largeImage.setWidth(260);
        largeImage.setHeight(150);
        cursor.insertImage(largeImage);

        QTRY_COMPARE(body.document()->blockCount(), 3);
        QCOMPARE(body.document()->begin().text(), QStringLiteral("Prefix "));
        QCOMPARE(body.document()->begin().next().text(), QString(QChar::ObjectReplacementCharacter));
        QCOMPARE(body.document()->begin().next().next().text(), QStringLiteral(" suffix"));
    }

    void simsMediaUsesExistingPsiTextViewObjects()
    {
        FileSharingDeviceOpener opener;
        opener.accounts.insert(QStringLiteral("account-a"), &opener);
        FileSharingItem video(QStringLiteral("video/webm"));
        FileSharingItem audio(QStringLiteral("audio/ogg"));
        FileSharingItem image(QStringLiteral("image/png"));
        image.preview_ = QImage(60,40,QImage::Format_RGB32);
        image.preview_.fill(Qt::green);
        opener.items.insert(QStringLiteral("video"),&video);
        opener.items.insert(QStringLiteral("audio"),&audio);
        opener.items.insert(QStringLiteral("image"),&image);
        ChatMessageText body;
        body.setMediaOpener(&opener);
        body.resize(600,450);
        body.setRichText(QStringLiteral("Before <share id=\"video\" account=\"account-a\"/> between "
                                        "<share id=\"audio\" account=\"account-a\"/> "
                                        "<share id=\"image\" account=\"account-a\"/> after"));
        body.show();
        int videoObjects=0,audioObjects=0,imageObjects=0;
        for (auto block=body.document()->begin();block.isValid();block=block.next())
            for (auto it=block.begin();!it.atEnd();++it) {
                const auto format=it.fragment().charFormat();
                if (format.isImageFormat()) {
                    ++imageObjects;
                    continue;
                }
                auto *handler=body.document()->documentLayout()->handlerForObject(format.objectType());
                if (dynamic_cast<ITEVideoController*>(handler)) ++videoObjects;
                else if (dynamic_cast<ITEAudioController*>(handler)) ++audioObjects;
                else continue;
                bool sourceFound=false;
                for (const auto &property:format.properties()) {
                    if (property.userType()!=qMetaTypeId<QUrl>()) continue;
                    const auto url=property.toUrl();
                    QCOMPARE(url.scheme(),QStringLiteral("share"));
                    QCOMPARE(QUrlQuery(url).queryItemValue(QStringLiteral("account")),QStringLiteral("account-a"));
                    sourceFound=true;
                }
                QVERIFY(sourceFound);
            }
        QCOMPARE(videoObjects,1);
        QCOMPARE(audioObjects,1);
        QCOMPARE(imageObjects,1);
        QVERIFY(body.heightForWidth(600)>=220);
        QVERIFY(body.toPlainText().contains(QStringLiteral("Before")));
        QVERIFY(body.toPlainText().contains(QStringLiteral("after")));
        body.setRichText(QStringLiteral("Replaced"));
        QCoreApplication::processEvents(); // Deferred qite cursor/player cleanup.
        QCOMPARE(body.toPlainText(),QStringLiteral("Replaced"));
    }
    void textOnlyShareParserDoesNotInsertObject()
    {
        FileSharingDeviceOpener opener;
        FileSharingItem archive(QStringLiteral("application/x-7z-compressed"));
        opener.items.insert(QStringLiteral("archive"), &archive);
        ChatMessageText body;
        body.setMediaOpener(&opener);
        body.setRichText(QStringLiteral("Before <share id=\"archive\"/> after"));
        QCOMPARE(body.toPlainText(), QStringLiteral("Before test.7z after"));
        body.setRichText(QStringLiteral("Before<share id=\"missing\"/> after"));
        QCOMPARE(body.toPlainText(), QStringLiteral("Before after"));
    }

    void simsGenericFilesUsePreviewActionsWithoutChangingMediaRendering()
    {
        FileSharingDeviceOpener opener;
        opener.accounts.insert(QStringLiteral("account-a"), &opener);
        FileSharingItem archive(QStringLiteral("application/x-7z-compressed"));
        FileSharingItem video(QStringLiteral("video/webm"));
        opener.items.insert(QStringLiteral("archive"), &archive);
        opener.items.insert(QStringLiteral("video"), &video);

        MamChatWidget list;
        list.resize(550, 400);
        list.setHistoryLoading(true);
        list.setMediaOpener(&opener);
        list.appendMessage(message(QStringLiteral("file"), QStringLiteral(
            "Before <share id=\"archive\" account=\"account-a\"/> and "
            "<share id=\"video\" account=\"account-a\"/> after")));
        list.show();
        QTRY_VERIFY(list.itemWidget(0));
        auto *row = list.itemWidget(0);
        auto *file = row->findChild<MessagePreview *>(QStringLiteral("mamFilePreview"));
        QVERIFY(file);
        auto *title = file->findChild<QLabel *>(QStringLiteral("previewTitle"));
        QVERIFY(title);
        QCOMPARE(title->text(), QStringLiteral("test.7z"));
        auto *body = row->findChild<ChatMessageText *>(QStringLiteral("mamBody"));
        QVERIFY(body);
        QVERIFY(body->toPlainText().contains(QStringLiteral("Before")));
        QVERIFY(body->toPlainText().contains(QStringLiteral("after")));
        QVERIFY(body->toPlainText().contains(QChar::ObjectReplacementCharacter)); // Video still inline.
        auto buttons = file->findChildren<QToolButton *>();
        QToolButton *download = nullptr;
        QToolButton *open = nullptr;
        QToolButton *reveal = nullptr;
        for (auto *button : buttons) {
            if (button->toolTip() == QStringLiteral("Download file")) download = button;
            if (button->toolTip() == QStringLiteral("Open file")) open = button;
            if (button->toolTip() == QStringLiteral("Show in file manager")) reveal = button;
        }
        QVERIFY(download);
        QVERIFY(open);
        QVERIFY(reveal);
        QVERIFY(!reveal->isEnabled());
        download->click();
        QCOMPARE(opener.saves, 1);
        QVERIFY(!download->isEnabled());
        auto *status = file->findChild<QLabel *>(QStringLiteral("mamFileStatus"));
        QVERIFY(status);
        QCOMPARE(status->text(), QStringLiteral("Downloading…"));

        NativeChatTheme classic = NativeChatThemes::instance()->theme(QStringLiteral("classic"));
        list.setTheme(classic);
        QTRY_VERIFY(list.itemWidget(0));
        QCOMPARE(list.itemWidget(0)->findChildren<MessagePreview *>(QStringLiteral("mamFilePreview")).size(), 1);
    }

    void sharesFollowTheAutomaticDownloadLimit()
    {
        FileSharingDeviceOpener opener;
        opener.accounts.insert(QStringLiteral("account-a"), &opener);
        FileSharingItem unasked(QStringLiteral("image/png")); // e.g. from a stranger
        unasked.cached_ = false;
        FileSharingItem allowed(QStringLiteral("image/png")); // within the message's limit
        allowed.cached_ = false;
        allowed.downloadsItself_ = true;
        FileSharingItem bare(QStringLiteral("application/pdf")); // a bare OOB URL, not checked yet
        bare.cached_ = false;
        bare.urlOnly_ = true;
        opener.items.insert(QStringLiteral("unasked"), &unasked);
        opener.items.insert(QStringLiteral("allowed"), &allowed);
        opener.items.insert(QStringLiteral("bare"), &bare);

        MamChatWidget list;
        list.resize(550, 700);
        list.setHistoryLoading(true);
        list.setMediaOpener(&opener);
        list.appendMessage(message(QStringLiteral("limits"), QStringLiteral(
            "<share id=\"unasked\" account=\"account-a\"/> "
            "<share id=\"allowed\" account=\"account-a\" auto=\"1048576\"/> "
            "<share id=\"bare\" account=\"account-a\" auto=\"1048576\"/>")));
        list.show();
        QTRY_VERIFY(list.itemWidget(0));
        const auto cards = [&list] {
            return list.itemWidget(0)->findChildren<MessagePreview *>(QStringLiteral("mamFilePreview")).size();
        };
        QCOMPARE(cards(), 2); // The image that downloads by itself stays in the text.
        QCOMPARE(allowed.autoLimits_.size(), 1);
        QCOMPARE(allowed.autoLimits_.first(), quint64(1048576));
        QVERIFY(unasked.autoLimits_.isEmpty());
        QCOMPARE(bare.remoteChecks_, 1);
        int browserButtons = 0;
        for (auto *button : list.itemWidget(0)->findChildren<QToolButton *>())
            browserButtons += button->toolTip() == QStringLiteral("Open in browser");
        QCOMPARE(browserButtons, 2);

        // The server's answer builds the row again, without asking twice.
        QPointer<QWidget> row = list.itemWidget(0);
        bare.remoteChecked_ = true;
        emit bare.remoteChecked();
        QTRY_VERIFY(!row);
        QTRY_VERIFY(list.itemWidget(0));
        QCOMPARE(bare.remoteChecks_, 1);
        QCOMPARE(cards(), 2);

        // An image that fails to download by itself becomes a card.
        row = list.itemWidget(0);
        allowed.downloadsItself_ = false;
        emit allowed.downloadFinished();
        QTRY_VERIFY(!row);
        QTRY_VERIFY(list.itemWidget(0));
        QCOMPARE(cards(), 3);
    }

    void virtualRowsReceiveMediaOpenerAndRecreateAttachments()
    {
        FileSharingDeviceOpener opener;
        opener.accounts.insert(QStringLiteral("account-a"), &opener);
        FileSharingItem video(QStringLiteral("video/webm"));
        opener.items.insert(QStringLiteral("video"),&video);
        MamChatWidget list;
        list.setHistoryLoading(true);
        list.setMediaOpener(&opener);
        list.resize(550,400);
        list.appendMessage(message(QStringLiteral("sims"),QStringLiteral("<share id=\"video\" account=\"account-a\"/>")));
        list.show();
        QTRY_VERIFY(list.itemWidget(0));
        auto *body=list.itemWidget(0)->findChild<ChatMessageText*>();
        QVERIFY(body->document()->toPlainText().contains(QChar::ObjectReplacementCharacter));
        QVERIFY(body->heightForWidth(500)>=220);
        NativeChatTheme theme = NativeChatThemes::instance()->theme(QStringLiteral("classic"));
        list.setTheme(theme); // Recreate materialized row with the same attachment.
        QTRY_VERIFY(list.itemWidget(0));
        body=list.itemWidget(0)->findChild<ChatMessageText*>();
        QVERIFY(body->document()->toPlainText().contains(QChar::ObjectReplacementCharacter));
        QCOMPARE(opener.opens,0); // Merely displaying video never opens a decoder/source.
    }
    void archivePrependKeepsAtEndUntilUserScrollsUp()
    {
        MamChatWidget list;
        list.resize(400, 220);
        list.setHistoryLoading(true);
        list.show();
        QList<QPair<QString, MessageView>> page;
        for (int i = 0; i < 35; ++i) {
            auto entry = message(QString::number(i), QStringLiteral("History"), i);
            entry.setHistoryId(i + 1);
            page.append(qMakePair(QString(), entry));
        }
        QCOMPARE(list.prependArchivePage(page), 35);
        QTRY_VERIFY(list.verticalScrollBar()->maximum() > 0);
        QVERIFY(list.isAtEnd());
        list.appendMessage(message(QStringLiteral("incoming"), QStringLiteral("Live"), 36));
        QVERIFY(list.isAtEnd());
        // A real scrollbar action (unlike geometry restoration) releases the
        // opening-at-end behavior before another MAM page arrives.
        list.verticalScrollBar()->triggerAction(QAbstractSlider::SliderToMinimum);
        QVERIFY(!list.isAtEnd());
        auto older = message(QStringLiteral("old"), QStringLiteral("Older"), -10);
        older.setHistoryId(101);
        list.prependArchivePage({qMakePair(QString(), older)});
        QVERIFY(!list.isAtEnd());
    }

    void openingRoomWhileHiddenFollowsTailUntilUserScroll()
    {
        MamChatWidget room;
        room.setGroupChat(true);
        room.setHistoryLoading(true);
        room.resize(400, 210);
        // MUC presence/status events and local history can arrive BEFORE show().
        for (int i = 0; i < 42; ++i)
            room.appendMessage(message(QStringLiteral("status-%1").arg(i),
                                       QStringLiteral("Room message"), i));
        room.show();
        QTRY_VERIFY(room.verticalScrollBar()->maximum() > 0);
        QTRY_VERIFY(room.isAtEnd());
        room.resize(480, 180); // Initial splitter and font geometry settle.
        QTRY_VERIFY(room.isAtEnd());

        QList<QPair<QString, MessageView>> page;
        for (int i = 0; i < 20; ++i) {
            auto historical = message(QStringLiteral("arch-%1").arg(i),
                                      QStringLiteral("Archived"), -100 + i);
            page.append(qMakePair(QStringLiteral("mam-%1").arg(i), historical));
        }
        QCOMPARE(room.prependArchivePage(page), 20);
        QTRY_VERIFY(room.isAtEnd());

        QSignalSpy userScroll(&room, &Mattermost::LongListWidget::userScrollStarted);
        room.verticalScrollBar()->triggerAction(QAbstractSlider::SliderToMinimum);
        QTRY_VERIFY(userScroll.count() > 0);
        QVERIFY(!room.isAtEnd());
        room.appendMessage(message(QStringLiteral("live-after-scroll"),
                                   QStringLiteral("Do not steal the viewport"), 100));
        QVERIFY(!room.isAtEnd());

        room.clearMessages();
        for (int i = 0; i < 25; ++i)
            room.appendMessage(message(QStringLiteral("new-%1").arg(i),
                                       QStringLiteral("Second conversation"), i));
        QTRY_VERIFY(room.isAtEnd());
        room.scrollToIndex(0, Mattermost::LongListWidget::Alignment::Top);
        QTRY_VERIFY(!room.isAtEnd());
        room.appendMessage(message(QStringLiteral("new-tail"),
                                   QStringLiteral("Explicit navigation remains in place"), 50));
        QVERIFY(!room.isAtEnd());
    }

    void timeFontColorAndClassicNicknamePaletteAreStable()
    {
        MamChatWidget list;
        list.setGroupChat(true);
        QFont configured = list.font();
        configured.setPointSize(12);
        list.setFont(configured);
        list.resize(500, 280);
        list.setHistoryLoading(true);
        list.setNicknameColorResolver([](const MessageView &) { return QColor(60, 95, 150); });
        list.appendMessage(message(QStringLiteral("time"), QStringLiteral("Time style")));
        list.show();
        QTRY_VERIFY(list.itemWidget(0));
        auto timestamp = [&]() -> QLabel * {
            return list.itemWidget(0)->findChild<QLabel *>(QStringLiteral("mamTimestamp"));
        };
        QCOMPARE(timestamp()->font().pointSizeF(), 11.0);
        QCOMPARE(timestamp()->palette().color(QPalette::Text).alpha(), 188);

        NativeChatTheme classic = NativeChatThemes::instance()->theme(QStringLiteral("classic"));
        classic.avatarSize = 0;
        list.setTheme(classic);
        // Classic has the time in the message text, at the chat font size and
        // in the nickname colour in group chats.
        const auto classicTime = [&]() -> QTextCharFormat {
            auto *body = list.itemWidget(0)->findChild<ChatMessageText *>(QStringLiteral("mamBody"));
            for (auto it = body->document()->begin().begin(); !it.atEnd(); ++it)
                if (it.fragment().charFormat().anchorNames().contains(QStringLiteral("psi-time")))
                    return it.fragment().charFormat();
            return {};
        };
        QTRY_VERIFY(list.itemWidget(0) && !timestamp() && classicTime().isValid());
        QCOMPARE(classicTime().font().pointSizeF(), 12.0);
        QCOMPARE(classicTime().foreground().color(), QColor(60, 95, 150));
        NativeChatTheme modern = NativeChatThemes::instance()->theme(QStringLiteral("modern"));
        modern.avatarSize = 40;
        list.setTheme(modern);
        QTRY_VERIFY(timestamp() && qFuzzyCompare(timestamp()->font().pointSizeF(), 11.0));
        QCOMPARE(timestamp()->palette().color(QPalette::Text).alpha(), 188);
        list.setTheme(classic);
        QTRY_VERIFY(list.itemWidget(0) && !timestamp() && classicTime().isValid());
        list.setTheme(modern);
        QTRY_VERIFY(timestamp() && qFuzzyCompare(timestamp()->font().pointSizeF(), 11.0));
    }

    void pluginRendererArrangesPsiParts()
    {
        FramedRenderer renderer;
        MamChatWidget  list;
        list.resize(700, 500);
        list.setHistoryLoading(true);
        list.setTimestampMode(ChatTimestamp::Mode::Clock);
        list.setTheme(testRendererTheme(NativeChatTheme(QStringLiteral("org.example.framed"), QStringLiteral("Framed"), 40, 10), &renderer));
        auto incoming = message(QStringLiteral("in"), QStringLiteral("Incoming text"));
        incoming.setReactionTargetId(QStringLiteral("in-origin"));
        list.appendMessage(incoming);
        list.appendMessage(message(QStringLiteral("out"), QStringLiteral("Own text"), 1, true));
        list.show();
        QTRY_VERIFY(list.itemWidget(0) && list.itemWidget(1));

        auto *row    = list.itemWidget(0);
        auto *frame  = row->findChild<QFrame *>(QStringLiteral("pluginFrame"));
        auto *body   = row->findChild<ChatMessageText *>(QStringLiteral("mamBody"));
        auto *author = row->findChild<QLabel *>(QStringLiteral("mamAuthor"));
        QVERIFY(frame && body && author);
        QVERIFY(frame->isAncestorOf(body) && frame->isAncestorOf(author));
        QCOMPARE(author->text(), QStringLiteral("Peer says"));
        QVERIFY(!author->font().bold());
        QVERIFY(body->mapTo(row, QPoint()).y() < author->mapTo(row, QPoint()).y());
        // Parts the renderer left out exist but stay hidden.
        auto *time   = row->findChild<QLabel *>(QStringLiteral("mamTimestamp"));
        auto *avatar = row->findChild<QLabel *>(QStringLiteral("mamAvatar"));
        QVERIFY(time && avatar);
        QVERIFY(time->isHidden() && avatar->isHidden());
        QCOMPARE(avatar->width(), 24);
        const QString clock = incoming.dateTime().toLocalTime().toString(QStringLiteral("HH:mm"));
        QCOMPARE(time->text(), clock);
        // A clock time needs no relative-time refresh.
        QVERIFY(!list.findChild<QTimer *>(QStringLiteral("mamTimestampRefresh"))->isActive());

        // Body colour override for our own message only.
        QCOMPARE(list.itemWidget(1)->findChild<ChatMessageText *>()->palette().color(QPalette::Text), QColor(200, 0, 0));
        QVERIFY(body->palette().color(QPalette::Text) != QColor(200, 0, 0));

        // Hover actions float at the top-right corner of the anchor.
        QEvent enter(QEvent::Enter);
        QApplication::sendEvent(row, &enter);
        auto *bar = list.findChild<QFrame *>(QStringLiteral("mamMessageActions"));
        QTRY_VERIFY(bar->isVisible());
        const QPoint frameTopRight = frame->mapTo(list.viewport(), QPoint(frame->width(), 0));
        QCOMPARE(bar->x() + bar->width() + 8, frameTopRight.x());
        QVERIFY(frameTopRight.x() < row->width() - 100);

        // Palette changes restyle rows in place and give the renderer its turn.
        const int restyledBefore = renderer.restyled;
        QPalette  palette        = list.palette();
        palette.setColor(QPalette::Text, QColor(10, 20, 30));
        list.setPalette(palette);
        QTRY_VERIFY(renderer.restyled > restyledBefore);
        QCOMPARE(list.itemWidget(0), row);
        QVERIFY(row->property("restyled").toInt() > 0);
        QCOMPARE(author->palette().color(QPalette::Text), QColor(10, 20, 30));

        // Switching to a description theme drops the renderer for new rows.
        list.setTheme(NativeChatThemes::instance()->theme(QStringLiteral("modern")));
        QTRY_VERIFY(list.itemWidget(0) && !list.itemWidget(0)->findChild<QFrame *>(QStringLiteral("pluginFrame")));
        const int restyledAfterSwitch = renderer.restyled;
        palette.setColor(QPalette::Text, QColor(30, 20, 10));
        list.setPalette(palette);
        QCoreApplication::processEvents();
        QCOMPARE(renderer.restyled, restyledAfterSwitch);
    }

private:
    static int proseWidth(QWidget *bubble, int columns)
    {
        const QString sample = QStringLiteral(
            "The quick brown fox jumps over the lazy dog. Съешь ещё этих мягких французских булок.");
        return qCeil(QFontMetricsF(bubble->font(), bubble).horizontalAdvance(sample) * columns / sample.size());
    }

private slots:
    void bubbleThemeFollowsRowWidthAndPreference()
    {
        MamChatWidget list;
        list.resize(500, 600);
        list.setHistoryLoading(true);
        list.setTheme(NativeChatBuiltins::bubble({ 50, true }));
        list.appendMessage(message(QStringLiteral("own"), QStringLiteral("Hi"), 1, true));
        list.appendMessage(message(QStringLiteral("peer"), QStringLiteral("Long message ").repeated(30), 2));
        list.show();
        QTRY_VERIFY(list.itemWidget(0) && list.itemWidget(1));
        const auto bubble = [&list](int i) {
            return list.itemWidget(i)->findChild<QWidget *>(QStringLiteral("mamBubble"));
        };
        const auto tail = [&bubble] { return bubble(0)->property("tailSide").toString(); };
        const auto avatarOnRight = [&list, &bubble] {
            auto *row = list.itemWidget(0);
            return row->findChild<QLabel *>(QStringLiteral("mamAvatar"))->mapTo(row, QPoint()).x()
                > bubble(0)->mapTo(row, QPoint()).x();
        };
        const auto margins = bubble(0)->layout()->contentsMargins();
        const int maximum = proseWidth(bubble(0), 50) + margins.left() + margins.right();
        const int chrome = list.width() - list.itemWidget(0)->width();
        list.resize(2 * maximum + chrome, 600);
        QTRY_COMPARE(tail(), QStringLiteral("right"));
        QTRY_VERIFY(avatarOnRight());
        list.resize(2 * maximum + chrome + 1, 600);
        QTRY_COMPARE(tail(), QStringLiteral("left"));
        QTRY_VERIFY(!avatarOnRight());
        QCOMPARE(bubble(0)->property("tone").toString(), QStringLiteral("own"));
        QCOMPARE(bubble(1)->maximumWidth(), maximum);

        list.resize(maximum + chrome, 600);
        QTRY_COMPARE(tail(), QStringLiteral("right"));
        QTRY_COMPARE(bubble(1)->maximumWidth(), list.itemWidget(1)->width() * 85 / 100);
        list.setTheme(NativeChatBuiltins::bubble({ 50, false }));
        QTRY_COMPARE(tail(), QStringLiteral("left"));
        QTRY_VERIFY(!avatarOnRight());
        list.setLayoutDirection(Qt::RightToLeft);
        QTRY_COMPARE(tail(), QStringLiteral("right"));
        QTRY_VERIFY(avatarOnRight());
        QCOMPARE(bubble(1)->property("tailSide").toString(), QStringLiteral("right"));
    }

    void bubbleThemeUnlimitedWidth()
    {
        MamChatWidget list;
        list.resize(1800, 600);
        list.setHistoryLoading(true);
        list.setTheme(NativeChatBuiltins::bubble({ 0, true }));
        list.appendMessage(message(QStringLiteral("own"), QStringLiteral("Hi"), 1, true));
        list.appendMessage(message(QStringLiteral("peer"), QStringLiteral("Long message ").repeated(100), 2));
        list.show();
        QTRY_VERIFY(list.itemWidget(0) && list.itemWidget(1));
        auto *own = list.itemWidget(0)->findChild<QWidget *>(QStringLiteral("mamBubble"));
        auto *row = list.itemWidget(1);
        auto *peer = row->findChild<QWidget *>(QStringLiteral("mamBubble"));
        QVERIFY(own && peer);
        QCOMPARE(own->property("tailSide").toString(), QStringLiteral("right"));
        QVERIFY(own->width() < list.width() / 3);
        QCOMPARE(peer->property("textColumns").toInt(), 0);
        QTRY_VERIFY(peer->width() > row->width() * 85 / 100);
        list.resize(750, 600);
        QTRY_VERIFY(peer->width() <= row->width());
        QTRY_VERIFY(peer->width() > row->width() * 85 / 100);
    }

    void bubbleThemeAlignsOwnMessagesAndLimitsWidth()
    {
        MamChatWidget list;
        auto font = list.font();
        font.setPixelSize(16);
        list.setFont(font);
        list.resize(950, 700);
        list.setHistoryLoading(true);
        list.setTheme(NativeChatThemes::instance()->theme(QStringLiteral("bubble")));
        auto incoming = message(QStringLiteral("short-in"), QStringLiteral("Hi"));
        incoming.setReactionTargetId(QStringLiteral("short-in-origin"));
        list.appendMessage(incoming);
        auto own = message(QStringLiteral("short-out"), QStringLiteral("Hello"), 1, true);
        own.setReactionTargetId(QStringLiteral("short-out-origin"));
        list.appendMessage(own);
        list.appendMessage(message(QStringLiteral("long"), QStringLiteral("A long line of text. ").repeated(30), 2));
        MessageView notice(MessageView::Status);
        notice.setPlainText(QStringLiteral("Peer is away"));
        list.appendMessage(notice);
        list.show();
        QTRY_VERIFY(list.itemWidget(0) && list.itemWidget(1) && list.itemWidget(2) && list.itemWidget(3));

        const auto parts = [&list](int index) {
            auto *row = list.itemWidget(index);
            return std::make_tuple(row, row->findChild<QWidget *>(QStringLiteral("mamBubble")),
                                   row->findChild<QLabel *>(QStringLiteral("mamAvatar")));
        };
        auto [inRow, inBubble, inAvatar] = parts(0);
        QVERIFY(inBubble && inAvatar);
        QCOMPARE(inBubble->property("tailSide").toString(), QStringLiteral("left"));
        QVERIFY(inAvatar->mapTo(inRow, QPoint()).x() < inBubble->mapTo(inRow, QPoint()).x());
        QVERIFY(inBubble->mapTo(inRow, QPoint()).x() < inRow->width() / 4);
        QCOMPARE(inBubble->mapTo(inRow, QPoint()).y(), inAvatar->mapTo(inRow, QPoint()).y());
        // A short message gets a small bubble, not a full-width one.
        QVERIFY(inBubble->width() < inRow->width() / 3);

        auto [outRow, outBubble, outAvatar] = parts(1);
        QVERIFY(outBubble && outAvatar);
        QCOMPARE(outBubble->property("tailSide").toString(), QStringLiteral("right"));
        QVERIFY(outAvatar->mapTo(outRow, QPoint()).x() > outBubble->mapTo(outRow, QPoint()).x());
        QVERIFY(outBubble->mapTo(outRow, QPoint(outBubble->width(), 0)).x() > outRow->width() * 3 / 4);
        QVERIFY(outBubble->width() < outRow->width() / 3);

        // Measure the default 80 columns in the chat font.
        auto [longRow, longBubble, longAvatar] = parts(2);
        QVERIFY(longBubble);
        const int textLimit = proseWidth(longBubble, 80);
        const QMargins margins = longBubble->layout()->contentsMargins();
        QCOMPARE(longBubble->maximumWidth(), textLimit + margins.left() + margins.right());
        QCOMPARE(longBubble->width(), longBubble->maximumWidth());
        QVERIFY(longBubble->width() <= longRow->width() * 85 / 100);
        auto *longBody = longRow->findChild<ChatMessageText *>();
        QVERIFY(longBody->width() <= textLimit);
        QVERIFY(longBody->height() > 2 * longBody->fontMetrics().height()); // Wrapped.
        list.resize(1600, 700);
        QTRY_COMPARE(list.itemWidget(2)->findChild<QWidget *>(QStringLiteral("mamBubble"))->width(),
                     longBubble->maximumWidth());

        // Notices are centred bubbles without a tail, shrunk to their text.
        auto *noticeRow    = list.itemWidget(3);
        auto *noticeBubble = noticeRow->findChild<QWidget *>(QStringLiteral("mamBubble"));
        QVERIFY(noticeBubble);
        QCOMPARE(noticeBubble->property("tailSide").toString(), QStringLiteral("none"));
        QVERIFY(!noticeRow->findChild<QLabel *>(QStringLiteral("mamAvatar")));
        const int noticeCentre = noticeBubble->mapTo(noticeRow, QPoint(noticeBubble->width() / 2, 0)).x();
        QVERIFY(qAbs(noticeCentre - noticeRow->width() / 2) <= 2);
        QVERIFY(noticeBubble->width() < noticeRow->width() / 3);

        // The hover actions sit on the bubble, not on the far end of the row.
        QEvent enter(QEvent::Enter);
        QApplication::sendEvent(inRow, &enter);
        auto *bar = list.findChild<QFrame *>(QStringLiteral("mamMessageActions"));
        QTRY_VERIFY(bar->isVisible());
        QCOMPARE(bar->x() + bar->width() + 8, inBubble->mapTo(list.viewport(), QPoint(inBubble->width(), 0)).x());

        // A larger chat font widens the limit with it.
        const int before = longBubble->maximumWidth();
        QFont     larger = list.font();
        larger.setPointSizeF(larger.pointSizeF() > 0 ? larger.pointSizeF() + 4 : 16);
        list.setFont(larger);
        QTRY_VERIFY(list.itemWidget(2)->findChild<QWidget *>(QStringLiteral("mamBubble"))->maximumWidth() > before);
    }

    void styleSheetColoursOverridePsiColours_data()
    {
        QTest::addColumn<bool>("bubble");
        QTest::addColumn<bool>("themeSheet");
        QTest::newRow("modern, chat window sheet") << false << false;
        QTest::newRow("modern, theme sheet") << false << true;
        QTest::newRow("bubble, chat window sheet") << true << false;
        QTest::newRow("bubble, theme sheet") << true << true;
    }
    void styleSheetColoursOverridePsiColours()
    {
        // options.ui.chat.css is the chat window's style sheet; a theme's
        // style sheet is set on each row. Either kind of rule must win over
        // the colours Psi computes, whatever makes Psi recompute them.
        QFETCH(bool, bubble);
        QFETCH(bool, themeSheet);
        const QString sheet = QStringLiteral(
            "QLabel#mamAuthor { color: #cc0000; font-style: italic; }"
            "QLabel#mamTimestamp { color: #0000cc; }"
            "QLabel#mamDeliveryIndicator { color: #00aaff; }"
            "QTextEdit#mamBody { color: #008800; padding: 6px; border: 1px solid #999999; }"
            "#mamBubble[tone=\"own\"] { qproperty-fillColor: #dcf8c6; qproperty-textColumns: 25; }"
            "#mamBubble[tone=\"own\"] QTextEdit#mamBody { color: #004400; }");
        QWidget window;
        auto   *layout = new QVBoxLayout(&window);
        auto   *list   = new MamChatWidget(&window);
        layout->addWidget(list);
        if (!themeSheet)
            window.setStyleSheet(sheet);
        list->setHistoryLoading(true);
        NativeChatTheme chosen = NativeChatThemes::instance()->theme(
            bubble ? QStringLiteral("bubble") : QStringLiteral("modern"));
        chosen.id = QStringLiteral("test");
        chosen.name = QStringLiteral("Test");
        // This fixture explicitly tests hover tint even with Bubble's renderer.
        chosen.hoverHighlight = true;
        if (themeSheet)
            chosen.styleSheet = sheet;
        list->setTheme(chosen);
        list->setNicknameColorResolver([](const MessageView &) { return QColor(0x88, 0x44, 0x00); });
        list->appendMessage(message(QStringLiteral("in"), QStringLiteral("Hi")));
        auto own = message(QStringLiteral("own"), QStringLiteral("A longer reply that wraps in a narrow bubble"), 1,
                           true);
        own.setMessageState(MessageState::Delivered);
        list->appendMessage(own);
        window.resize(900, 500);
        window.show();
        QTRY_VERIFY(list->itemWidget(0) && list->itemWidget(1));

        const auto check = [&](const char *step) {
            for (int index : { 0, 1 }) {
                auto *row  = list->itemWidget(index);
                auto *body = row->findChild<ChatMessageText *>(QStringLiteral("mamBody"));
                const QByteArray where = QByteArray(step) + " row " + QByteArray::number(index);
                QVERIFY2(row->findChild<QLabel *>(QStringLiteral("mamAuthor"))->palette().color(QPalette::WindowText)
                             == QColor(0xcc, 0x00, 0x00),
                         where);
                QVERIFY2(row->findChild<QLabel *>(QStringLiteral("mamAuthor"))->font().italic(), where);
                QVERIFY2(row->findChild<QLabel *>(QStringLiteral("mamTimestamp"))
                                 ->palette()
                                 .color(QPalette::WindowText)
                             == QColor(0x00, 0x00, 0xcc),
                         where);
                const QColor bodyColor = bubble && index == 1 ? QColor(0x00, 0x44, 0x00) : QColor(0x00, 0x88, 0x00);
                QVERIFY2(body->palette().color(QPalette::Text) == bodyColor, where);
                // Border and padding are measured: the whole text is shown.
                QVERIFY2(body->viewport()->height() >= qCeil(body->document()->size().height()), where);
                QVERIFY2(body->contentsMargins().top() >= 7, where);
                // The surface stays Psi's: hover and selection tint it.
                QVERIFY2(body->palette().color(QPalette::Base) == row->palette().color(QPalette::Base), where);
            }
            auto *checks = list->itemWidget(1)->findChild<QLabel *>(QStringLiteral("mamDeliveryIndicator"));
            QVERIFY2(checks && checks->palette().color(QPalette::Text) == QColor(0x00, 0xaa, 0xff), step);
        };
        check("shown");
        list->setNicknameColorResolver([](const MessageView &) { return QColor(0x00, 0x66, 0x66); });
        check("nickname colours");
        QPalette colors = list->palette();
        colors.setColor(QPalette::Base, QColor(0xf0, 0xf0, 0xf0));
        colors.setColor(QPalette::Text, QColor(0x22, 0x22, 0x22));
        list->setPalette(colors);
        QCoreApplication::processEvents();
        QCOMPARE(list->itemWidget(0)->palette().color(QPalette::Base), QColor(0xf0, 0xf0, 0xf0));
        check("palette");
        QEvent enter(QEvent::Enter);
        QApplication::sendEvent(list->itemWidget(1), &enter);
        QTRY_VERIFY(list->itemWidget(1)->palette().color(QPalette::Base) != QColor(0xf0, 0xf0, 0xf0));
        check("hover");
        window.setStyleSheet(window.styleSheet()); // As when options.ui.chat.css is edited.
        QCoreApplication::processEvents();
        check("repolish");
        list->setMessageSelected(0, true);
        check("selection");

        if (bubble) {
            auto *own   = list->itemWidget(1)->findChild<QWidget *>(QStringLiteral("mamBubble"));
            auto *other = list->itemWidget(0)->findChild<QWidget *>(QStringLiteral("mamBubble"));
            QCOMPARE(own->property("tone").toString(), QStringLiteral("own"));
            QCOMPARE(other->property("tone").toString(), QStringLiteral("incoming"));
            QCOMPARE(own->property("fillColor").value<QColor>(), QColor(0xdc, 0xf8, 0xc6));
            QVERIFY(!other->property("fillColor").value<QColor>().isValid()); // Follows the palette.
            const QMargins margins = own->layout()->contentsMargins();
            QCOMPARE(own->maximumWidth(),
                     proseWidth(own, 25) + margins.left() + margins.right());
            QCOMPARE(own->width(), own->maximumWidth());
            // The row is as tall as the narrower, wrapped bubble.
            QVERIFY(own->mapTo(list->itemWidget(1), QPoint(0, own->height())).y() <= list->itemWidget(1)->height());
        }

        if (!themeSheet) {
            // Without the rules, the parts take Psi's colours again.
            window.setStyleSheet(QString());
            QCoreApplication::processEvents();
            auto *row = list->itemWidget(0);
            QTRY_COMPARE(row->findChild<QLabel *>(QStringLiteral("mamAuthor"))->palette().color(QPalette::WindowText),
                         QColor(0x00, 0x66, 0x66));
            // Qt restores the log's own palette as it was before the sheet;
            // Psi reapplies its chat colours to the log on paletteChanged().
            QCOMPARE(row->findChild<ChatMessageText *>(QStringLiteral("mamBody"))->palette().color(QPalette::Text),
                     list->palette().color(QPalette::Text));
        }
    }

    void themeSetsHoverHighlightAndLogBackground()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        // Tiles: a red column and a blue column. Wide: red left, blue right.
        QImage tile(2, 2, QImage::Format_RGB32);
        tile.setPixel(0, 0, qRgb(255, 0, 0));
        tile.setPixel(0, 1, qRgb(255, 0, 0));
        tile.setPixel(1, 0, qRgb(0, 0, 255));
        tile.setPixel(1, 1, qRgb(0, 0, 255));
        const QString tilePath = dir.filePath(QStringLiteral("tile.png"));
        QVERIFY(tile.save(tilePath));
        QImage wide(4, 2, QImage::Format_RGB32);
        for (int x = 0; x < 4; ++x)
            for (int y = 0; y < 2; ++y)
                wide.setPixel(x, y, x < 2 ? qRgb(255, 0, 0) : qRgb(0, 0, 255));
        const QString widePath = dir.filePath(QStringLiteral("wide.png"));
        QVERIFY(wide.save(widePath));

        QWidget window;
        auto   *layout = new QVBoxLayout(&window);
        layout->setContentsMargins(0, 0, 0, 0);
        auto *list = new MamChatWidget(&window);
        layout->addWidget(list);
        list->setHistoryLoading(true);
        window.resize(400, 300);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto pixel = [list](int x, int y) {
            return list->viewport()->grab().toImage().pixelColor(x, y);
        };

        // A theme colour replaces the chat background, for rows too.
        NativeChatTheme theme { QStringLiteral("t"), QStringLiteral("T"), 40, 10, {}, {} };
        theme.background = QColor(0x20, 0x40, 0x60);
        list->setTheme(theme);
        QCOMPARE(list->viewport()->palette().color(QPalette::Base), theme.background);
        QCOMPARE(pixel(200, 150), theme.background);

        // A scaled image covers the log and keeps its aspect ratio: 4x2
        // becomes 600x300, centred, so red ends in the middle.
        theme.backgroundImage     = widePath;
        theme.backgroundImageMode = NativeChatTheme::Scale;
        list->setTheme(theme);
        QCOMPARE(pixel(20, 150), QColor(255, 0, 0));
        QCOMPARE(pixel(380, 150), QColor(0, 0, 255));
        QCOMPARE(list->property("backgroundImageMode").toString(), QStringLiteral("scale"));

        // Tiled, the pattern repeats from the top left.
        theme.backgroundImage     = tilePath;
        theme.backgroundImageMode = NativeChatTheme::Tile;
        list->setTheme(theme);
        QCOMPARE(pixel(10, 11), QColor(255, 0, 0));
        QCOMPARE(pixel(11, 11), QColor(0, 0, 255));

        // Rows leave the image visible. The row under the pointer is tinted
        // with the text colour, nearly transparent, so the image still shows
        // through; only a selected row paints its surface.
        list->appendMessage(message(QStringLiteral("one"), QStringLiteral("Hello")));
        list->appendMessage(message(QStringLiteral("two"), QStringLiteral("World"), 1));
        QTRY_VERIFY(list->itemWidget(0) && list->itemWidget(1) && list->itemWidget(1)->isVisible());
        auto *row = list->itemWidget(0);
        QVERIFY(!row->autoFillBackground());
        QVERIFY(list->isHoverHighlightEnabled());
        const QPoint margin = row->geometry().topLeft() + QPoint(2, 2); // An even column: red.
        QCOMPARE(pixel(margin.x(), margin.y()), QColor(255, 0, 0));
        QEvent enter(QEvent::Enter);
        QApplication::sendEvent(row, &enter);
        QTRY_VERIFY(pixel(margin.x(), margin.y()) != QColor(255, 0, 0));
        QVERIFY(!row->autoFillBackground());
        const QColor text   = list->viewport()->palette().color(QPalette::Text);
        const QColor tinted = pixel(margin.x(), margin.y());
        QVERIFY2(qAbs(tinted.red() - qRound(255 * 0.88 + text.red() * 0.12)) <= 2
                     && qAbs(tinted.blue() - qRound(text.blue() * 0.12)) <= 2,
                 qPrintable(tinted.name()));
        QEvent leave(QEvent::Leave);
        QApplication::sendEvent(row, &leave);
        QApplication::sendEvent(list->itemWidget(1), &enter);
        QTRY_COMPARE(pixel(margin.x(), margin.y()), QColor(255, 0, 0));
        list->setMessageSelected(0, true);
        QVERIFY(row->autoFillBackground());
        list->setMessageSelected(0, false);

        // A theme without hover highlight keeps the hover actions.
        theme.hoverHighlight = false;
        list->setTheme(theme);
        QVERIFY(!list->isHoverHighlightEnabled());
        QTRY_VERIFY(list->itemWidget(0));
        row = list->itemWidget(0);
        const QColor surface = row->palette().color(QPalette::Base);
        QApplication::sendEvent(row, &enter);
        auto *actions = list->findChild<QFrame *>(QStringLiteral("mamMessageActions"));
        QTRY_VERIFY(actions->isVisible());
        QCOMPARE(row->palette().color(QPalette::Base), surface);
        QVERIFY(!row->autoFillBackground());

        // The chat window's style sheet overrides the theme.
        window.setStyleSheet(QStringLiteral("MamChatWidget { qproperty-hoverHighlight: true;"
                                            " qproperty-backgroundColor: #102030;"
                                            " qproperty-backgroundImage: \"none\"; }"));
        QCoreApplication::processEvents();
        QVERIFY(list->isHoverHighlightEnabled());
        QCOMPARE(list->viewport()->palette().color(QPalette::Base), QColor(0x10, 0x20, 0x30));
        QVERIFY2(list->property("backgroundImage").toString().isEmpty(), qPrintable(list->property("backgroundImage").toString()));
        list->setTheme(theme); // Still overridden after a theme change.
        QVERIFY(list->isHoverHighlightEnabled());
        QTRY_VERIFY(list->itemWidget(0) && list->itemWidget(1));
        const QPoint corner = list->itemWidget(1)->geometry().topLeft() + QPoint(2, 2);
        QTRY_COMPARE(pixel(corner.x(), corner.y()), QColor(0x10, 0x20, 0x30));
        window.setStyleSheet(QStringLiteral("MamChatWidget { qproperty-backgroundImage: url(%1);"
                                            " qproperty-backgroundImageMode: scale; }")
                                 .arg(widePath));
        QCoreApplication::processEvents();
        QCOMPARE(list->property("backgroundImage").toString(), widePath);
        QCOMPARE(list->property("backgroundImageMode").toString(), QStringLiteral("scale"));
    }

    void bubbleDefaultWallpaperFollowsPaletteAndUserOverride()
    {
        const QPalette original = QApplication::palette();
        const auto restore = qScopeGuard([&] { QApplication::setPalette(original); });
        QPalette desktop = original;
        desktop.setColor(QPalette::Base, Qt::white);
        desktop.setColor(QPalette::Text, Qt::black);
        QApplication::setPalette(desktop);
        QWidget window;
        auto *layout = new QVBoxLayout(&window);
        auto *list = new MamChatWidget(&window);
        layout->addWidget(list);
        list->setHistoryLoading(true);
        window.resize(320, 320);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        const auto bubble = NativeChatThemes::instance()->theme(QStringLiteral("bubble"));
        list->setTheme(bubble);
        QCOMPARE(list->backgroundImage(), bubble.backgroundImage);
        const auto sample = [list](const QColor &base, const QColor &text, const QColor &paper) {
            QPalette palette = list->palette();
            palette.setColor(QPalette::Base, base);
            palette.setColor(QPalette::Window, base);
            palette.setColor(QPalette::Text, text);
            list->setPalette(palette);
            QCoreApplication::processEvents();
            const QImage image = list->viewport()->grab().toImage();
            int lighter = 0, darker = 0;
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x) {
                    const int value = qGray(image.pixel(x, y));
                    lighter += value > qGray(paper.rgb()) + 4;
                    darker += value < qGray(paper.rgb()) - 4;
                }
            return qMakePair(lighter, darker);
        };
        const auto light = sample(Qt::white, Qt::black, QColor(228, 239, 217));
        QVERIFY(light.second > 100 && light.first == 0);
        // The tint is a wallpaper effect, not a change to the message palette.
        QCOMPARE(list->viewport()->palette().color(QPalette::Base), QColor(Qt::white));
        const QColor custom(235, 240, 250);
        const auto customLight = sample(custom, Qt::black, custom);
        QVERIFY(customLight.second > 100 && customLight.first == 0);
        const QColor darkBase(32, 32, 32);
        desktop.setColor(QPalette::Base, darkBase);
        desktop.setColor(QPalette::Text, Qt::white);
        QApplication::setPalette(desktop);
        const auto dark = sample(darkBase, Qt::white, darkBase);
        QVERIFY(dark.first > 100 && dark.second == 0);
        window.setStyleSheet(QStringLiteral("MamChatWidget { qproperty-backgroundColor: #123456; }"));
        QTRY_VERIFY(list->backgroundImage().isEmpty());
        QTRY_COMPARE(list->viewport()->grab().toImage().pixelColor(100, 100), QColor(0x12, 0x34, 0x56));
        window.setStyleSheet(QStringLiteral("MamChatWidget { qproperty-backgroundImage: \"none\"; }"));
        QCoreApplication::processEvents();
        QVERIFY(list->backgroundImage().isEmpty());
        QVERIFY(!list->backgroundColor().isValid());
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QImage tile(4, 4, QImage::Format_RGB32);
        tile.fill(Qt::red);
        const QString path = dir.filePath(QStringLiteral("custom.png"));
        QVERIFY(tile.save(path));
        window.setStyleSheet(QStringLiteral("MamChatWidget { qproperty-backgroundImage: url(%1); }").arg(path));
        QTRY_COMPARE(list->backgroundImage(), path);
        QTRY_COMPARE(list->viewport()->grab().toImage().pixelColor(100, 100), QColor(Qt::red));
        window.setStyleSheet(QStringLiteral("QLabel { color: red; }"));
        QTRY_COMPARE(list->backgroundImage(), bubble.backgroundImage);
        const auto restored = sample(darkBase, Qt::white, darkBase);
        QVERIFY(restored.first > 100 && restored.second == 0);
        list->setTheme(NativeChatThemes::instance()->theme(QStringLiteral("modern")));
        QVERIFY(list->backgroundImage().isEmpty());
    }

    void oversizedImagesScaleToTheMessageWidth()
    {
        FileSharingDeviceOpener opener;
        FileSharingDeviceOpener account;
        opener.accounts.insert(QStringLiteral("account-a"), &account);
        FileSharingItem image(QStringLiteral("image/png"));
        image.preview_ = QImage(900, 300, QImage::Format_RGB32);
        image.preview_.fill(QColor(0, 170, 0));
        account.items.insert(QStringLiteral("wide"), &image);

        for (bool bubble : { false, true }) {
            MamChatWidget list;
            list.resize(520, 600);
            list.setHistoryLoading(true);
            list.setMediaOpener(&opener);
            if (bubble)
                list.setTheme(NativeChatThemes::instance()->theme(QStringLiteral("bubble")));
            list.appendMessage(
                message(QStringLiteral("wide"), QStringLiteral("<share id=\"wide\" account=\"account-a\"/>"), 0, true));
            list.show();
            QTRY_VERIFY(list.itemWidget(0));
            auto *body = list.itemWidget(0)->findChild<ChatMessageText *>();
            QVERIFY(body);
            QTRY_VERIFY(body->width() > 100);
            QVERIFY(body->width() < 900);
            // The whole picture fits the text: no overflow into a view that
            // cannot scroll sideways.
            QTRY_VERIFY(body->document()->size().width() <= body->viewport()->width() + 1);
            QCOMPARE(body->horizontalScrollBar()->value(), 0);
            const int scaled = qRound(300.0 * body->viewport()->width() / 900.0);
            const int height = body->heightForWidth(body->width());
            QVERIFY2(height >= scaled - 1 && height <= scaled + body->fontMetrics().height(),
                     qPrintable(QStringLiteral("height %1, scaled image %2").arg(height).arg(scaled)));
            // And it is painted where it is laid out.
            const QImage shot = body->viewport()->grab().toImage();
            const QPoint centre(qRound(body->viewport()->width() / 2.0 * shot.devicePixelRatio()),
                                qRound(scaled / 2.0 * shot.devicePixelRatio()));
            QCOMPARE(shot.pixelColor(centre), QColor(0, 170, 0));
            // The row is as tall as the scaled picture, not as the picture at
            // its full size: no gap below it.
            auto *row = list.itemWidget(0);
            QTRY_COMPARE(row->height(), row->heightForWidth(row->width()));
            const int bodyBottom = body->mapTo(row, QPoint(0, body->height())).y();
            QVERIFY2(row->height() - bodyBottom <= 16,
                     qPrintable(QStringLiteral("row %1, text ends at %2").arg(row->height()).arg(bodyBottom)));
        }
    }

    void messageTextNeverScrollsItsOwnContent()
    {
        // The sequence seen on Qt 6.10: laid out at width 0 and scrolled to
        // the end, then given its real width together with a height that fits
        // the document. QTextEdit's layout-loop guard then skips adjusting the
        // scroll bars, which used to keep the picture scrolled out of view.
        QWidget window;
        window.resize(700, 600);
        auto  *body = new ChatMessageText(&window);
        QImage picture(1148, 898, QImage::Format_RGB32);
        picture.fill(QColor(0, 170, 0));
        body->setRichText(QStringLiteral("<img src=\"share:wide\" width=\"1148\" height=\"898\"/>"));
        // After the text: setting it clears the document's resources.
        body->document()->addResource(QTextDocument::ImageResource, QUrl(QStringLiteral("share:wide")), picture);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        body->resize(0, 148);
        QCoreApplication::processEvents();
        body->moveCursor(QTextCursor::End);
        body->ensureCursorVisible();
        body->resize(520, body->heightForWidth(520));
        QCoreApplication::processEvents();
        QCOMPARE(body->horizontalScrollBar()->value(), 0);
        QCOMPARE(body->verticalScrollBar()->value(), 0);
        QVERIFY(body->document()->size().width() <= body->viewport()->width() + 1);
        const auto onScreen = [&window, body] {
            const QPoint at = body->viewport()->mapTo(&window, QPoint(body->viewport()->width() / 2, 100));
            const QImage screen = QGuiApplication::primaryScreen()->grabWindow(window.winId()).toImage();
            return screen.pixelColor(QPoint(qRound(at.x() * screen.devicePixelRatio()),
                                            qRound(at.y() * screen.devicePixelRatio())));
        };
        QTRY_COMPARE(onScreen(), QColor(0, 170, 0));
        // Nothing scrolls it later either, e.g. a selection drag past its edge.
        body->horizontalScrollBar()->setValue(body->horizontalScrollBar()->maximum());
        body->verticalScrollBar()->setValue(body->verticalScrollBar()->maximum());
        QCOMPARE(body->horizontalScrollBar()->value(), 0);
        QCOMPARE(body->verticalScrollBar()->value(), 0);
    }

    void scaledImagesAreOnScreenWithoutAResize_data()
    {
        QTest::addColumn<QString>("flow");
        QTest::newRow("cached-before-show") << QStringLiteral("cached-before-show");
        QTest::newRow("cached-after-show") << QStringLiteral("cached-after-show");
        QTest::newRow("downloaded") << QStringLiteral("downloaded");
        QTest::newRow("rebuilt") << QStringLiteral("rebuilt");
    }

    void scaledImagesAreOnScreenWithoutAResize()
    {
        // A picture wider than the bubble must be visible as soon as its row
        // is, not only after a resize relays out the text. Check what is on
        // the screen (the backing store), not a fresh rendering of the widget.
        QFETCH(QString, flow);
        FileSharingDeviceOpener opener;
        FileSharingDeviceOpener account;
        opener.accounts.insert(QStringLiteral("account-a"), &account);
        FileSharingItem image(QStringLiteral("image/png"));
        image.preview_ = QImage(640, 480, QImage::Format_RGB32);
        image.preview_.fill(QColor(0, 170, 0));
        image.cached_          = flow != QLatin1String("downloaded");
        image.downloadsItself_ = true;
        account.items.insert(QStringLiteral("picture"), &image);

        MamChatWidget list;
        QFont         small = list.font();
        small.setPointSizeF(8); // Keeps the bubble narrower than the picture.
        list.setFont(small);
        list.resize(900, 700);
        list.setHistoryLoading(true);
        list.setMediaOpener(&opener);
        list.setTheme(NativeChatThemes::instance()->theme(QStringLiteral("bubble")));
        for (int i = 0; i < 5; ++i)
            list.appendMessage(message(QString::number(i), QStringLiteral("Earlier message"), i, i % 2));
        const auto picture = message(QStringLiteral("picture"),
                                     QStringLiteral("<share id=\"picture\" account=\"account-a\" auto=\"1048576\"/>"),
                                     100, true);
        if (flow == QLatin1String("cached-before-show"))
            list.appendMessage(picture);
        list.show();
        QVERIFY(QTest::qWaitForWindowExposed(&list));
        if (flow != QLatin1String("cached-before-show"))
            list.appendMessage(picture);
        const int index = list.messageCount() - 1;
        QTRY_VERIFY(list.itemWidget(index) && list.itemWidget(index)->isVisible());
        if (flow == QLatin1String("downloaded")) {
            QTest::qWait(100);
            image.cached_ = true;
            emit image.downloadFinished();
        } else if (flow == QLatin1String("rebuilt")) {
            QTest::qWait(100);
            list.setTheme(NativeChatThemes::instance()->theme(QStringLiteral("bubble")));
        }
        const auto onScreen = [&list, index]() -> QColor {
            auto *row  = list.itemWidget(index);
            auto *body = row ? row->findChild<ChatMessageText *>() : nullptr;
            if (!body || !body->isVisible() || body->viewport()->height() < 20)
                return {};
            const QPoint at = body->viewport()->mapTo(
                list.window(), QPoint(body->viewport()->width() / 2, qMin(body->viewport()->height() / 2, 100)));
            const QImage screen = QGuiApplication::primaryScreen()->grabWindow(list.window()->winId()).toImage();
            const QPoint pixel(qRound(at.x() * screen.devicePixelRatio()), qRound(at.y() * screen.devicePixelRatio()));
            return screen.rect().contains(pixel) ? screen.pixelColor(pixel) : QColor();
        };
        const auto state = [&list, index]() {
            auto *body = list.itemWidget(index)->findChild<ChatMessageText *>();
            return QStringLiteral("viewport %1x%2, text width %3, document %4x%5, scroll %6/%7 %8/%9")
                .arg(body->viewport()->width())
                .arg(body->viewport()->height())
                .arg(body->document()->textWidth())
                .arg(body->document()->size().width())
                .arg(body->document()->size().height())
                .arg(body->horizontalScrollBar()->value())
                .arg(body->horizontalScrollBar()->maximum())
                .arg(body->verticalScrollBar()->value())
                .arg(body->verticalScrollBar()->maximum());
        };
        QTRY_VERIFY2(onScreen() == QColor(0, 170, 0), qPrintable(state()));
        auto *body = list.itemWidget(index)->findChild<ChatMessageText *>();
        QVERIFY2(body->document()->size().width() <= body->viewport()->width() + 1, qPrintable(state()));
        QVERIFY2(qAbs(body->document()->textWidth() - body->viewport()->width()) <= 1, qPrintable(state()));
    }

    void nativeModernClassicAndPluginPlacement()
    {
        MamChatWidget list;
        list.setHistoryLoading(true);
        list.resize(620, 360);
        list.appendMessage(message(QStringLiteral("layout"), QStringLiteral("Message body")));
        list.show();
        QTRY_VERIFY(list.itemWidget(0) != nullptr);
        auto *modern = list.itemWidget(0);
        auto *modernNick = modern->findChild<QLabel *>(QStringLiteral("mamAuthor"));
        auto *modernBody = modern->findChild<ChatMessageText *>(QStringLiteral("mamBody"));
        QCOMPARE(modernNick->text(), QStringLiteral("Peer"));
        QVERIFY(modernBody->mapTo(modern, QPoint()).y() > modernNick->mapTo(modern, QPoint()).y());

        NativeChatTheme classic = NativeChatThemes::instance()->theme(QStringLiteral("classic"));
        classic.avatarSize = 0;
        list.setTimestampMode(ChatTimestamp::Mode::Clock);
        list.setTheme(classic);
        // Virtual rows stage replacement until Qt's rich-text height settles.
        // Classic is the legacy text log: icon, time and nickname in the text.
        QTRY_VERIFY(list.itemWidget(0) && !list.itemWidget(0)->findChild<QLabel *>(QStringLiteral("mamAuthor")));
        auto *row = list.itemWidget(0);
        QVERIFY(!row->findChild<QLabel *>(QStringLiteral("mamTimestamp")));
        auto *body = row->findChild<ChatMessageText *>(QStringLiteral("mamBody"));
        const QString hhmm = QDateTime::fromString(QStringLiteral("2026-10-18T10:00:00Z"),
                                                      Qt::ISODate).toLocalTime().toString(QStringLiteral("HH:mm:ss"));
        QCOMPARE(body->toPlainText(), QString(QChar::ObjectReplacementCharacter) + QStringLiteral(" [") + hhmm
                     + QStringLiteral("] <Peer> Message body"));

        NativeChatTheme plugin;

        plugin.avatarSize = 0;
        plugin.layoutSpec = QStringLiteral(R"({"direction":"vertical","items":["body",{"direction":"horizontal","items":["timestamp","author"]}]})");
        list.setTheme(plugin);
        QTRY_VERIFY(list.itemWidget(0) && list.itemWidget(0)->findChild<QLabel *>(QStringLiteral("mamAuthor")));
        QTRY_VERIFY(list.itemWidget(0)->findChild<ChatMessageText *>(QStringLiteral("mamBody"))
                        ->mapTo(list.itemWidget(0), QPoint()).y()
                    <= list.itemWidget(0)->findChild<QLabel *>(QStringLiteral("mamAuthor"))
                        ->mapTo(list.itemWidget(0), QPoint()).y());
        row        = list.itemWidget(0);
        auto *nick = row->findChild<QLabel *>(QStringLiteral("mamAuthor"));
        auto *time = row->findChild<QLabel *>(QStringLiteral("mamTimestamp"));
        body       = row->findChild<ChatMessageText *>(QStringLiteral("mamBody"));
        QVERIFY(body->mapTo(row, QPoint()).y() <= nick->mapTo(row, QPoint()).y());
        QVERIFY(time->mapTo(row, QPoint()).x() < nick->mapTo(row, QPoint()).x());
        list.setNicknameColorResolver([](const MessageView &) { return QColor(Qt::red); });
        QCOMPARE(nick->palette().color(QPalette::Text), QColor(Qt::red));
        list.setTheme(classic);
        QTRY_VERIFY(list.itemWidget(0) && !list.itemWidget(0)->findChild<QLabel *>(QStringLiteral("mamAuthor")));
        body = list.itemWidget(0)->findChild<ChatMessageText *>(QStringLiteral("mamBody"));
        QCOMPARE(body->document()->find(QStringLiteral("<Peer>")).charFormat().foreground().color(), QColor(Qt::red));
    }

    void classicTextLogFlowsLikeTheLegacyLog()
    {
        MamChatWidget list;
        list.setGroupChat(true);
        list.setHistoryLoading(true);
        list.resize(420, 600);
        NativeChatTheme classic = NativeChatThemes::instance()->theme(QStringLiteral("classic"));
        classic.avatarSize = 0;
        list.setTheme(classic);
        list.setNicknameColorResolver([](const MessageView &) { return QColor(60, 95, 150); });
        auto incoming = message(QStringLiteral("in"), QStringLiteral("A long message ").repeated(12));
        incoming.setNick(QStringLiteral("a rather long nickname"));
        list.appendMessage(incoming);
        auto own = message(QStringLiteral("own"), QStringLiteral("Mine"), 1, true);
        own.setEncrypted(true);
        list.appendMessage(own);
        auto spooled = message(QStringLiteral("old"), QStringLiteral("From history"), 2);
        spooled.setSpooled(true);
        list.appendMessage(spooled);
        MessageView status(MessageView::Status);
        status.setPlainText(QStringLiteral("Peer is away"));
        list.appendMessage(status);
        list.show();
        QTRY_VERIFY(list.itemWidget(0) && list.itemWidget(1) && list.itemWidget(2) && list.itemWidget(3));
        const auto bodyOf = [&list](int index) {
            return list.itemWidget(index)->findChild<ChatMessageText *>(QStringLiteral("mamBody"));
        };
        const auto icons = [&](int index) {
            QStringList names;
            for (auto block = bodyOf(index)->document()->begin(); block.isValid(); block = block.next())
                for (auto it = block.begin(); !it.atEnd(); ++it)
                    if (it.fragment().charFormat().isImageFormat())
                        names << it.fragment().charFormat().toImageFormat().name();
            return names;
        };
        // The message icon before the time, as in the legacy chat view.
        QCOMPARE(icons(0), QStringList { QStringLiteral("psi-icon:psi/notification_chat_receive") });
        QCOMPARE(icons(1), QStringList { QStringLiteral("psi-icon:psi/notification_chat_delivery_ok_encrypted") });
        QCOMPARE(icons(2), QStringList { QStringLiteral("psi-icon:psi/history") });
        QCOMPARE(icons(3), QStringList { QStringLiteral("psi-icon:psi/notification_chat_info") });
        // No lock or check marks beside it.
        QVERIFY(!list.itemWidget(1)->findChild<QLabel *>(QStringLiteral("mamEncryptionIndicator")));

        // Wrapped lines start at the left edge, not under the nickname's end.
        auto *body = bodyOf(0);
        QTRY_VERIFY(body->document()->begin().layout()->lineCount() > 2);
        QTextLayout *layout = body->document()->begin().layout();
        QCOMPARE(layout->lineAt(1).x(), layout->lineAt(0).x());
        // The nickname is in its colour and inserts it when clicked.
        const QTextCursor nick = body->document()->find(QStringLiteral("<a rather long nickname>"));
        QCOMPARE(nick.charFormat().foreground().color(), QColor(60, 95, 150));
        QSignalSpy clicked(&list, &MamChatWidget::nicknameClicked);
        QTextCursor middle(nick);
        middle.setPosition(nick.selectionStart() + 3);
        const QPoint point = body->cursorRect(middle).center();
        QTest::mouseClick(body->viewport(), Qt::LeftButton, Qt::NoModifier, point);
        QTRY_COMPARE(clicked.size(), 1);
        QCOMPARE(clicked.first().first().toString(), QStringLiteral("a rather long nickname"));
        // Nickname colours change in place.
        auto *row = list.itemWidget(0);
        list.setNicknameColorResolver([](const MessageView &) { return QColor(150, 60, 60); });
        QCOMPARE(list.itemWidget(0), row);
        QCOMPARE(body->document()->find(QStringLiteral("<a rather long nickname>")).charFormat().foreground().color(),
                 QColor(150, 60, 60));
        QCOMPARE(body->document()->find(QStringLiteral("[")).charFormat().foreground().color(), QColor(150, 60, 60));
        // Without message icons, as with the legacy option off.
        list.setMessageIconsEnabled(false);
        QTRY_VERIFY(list.itemWidget(1) && icons(1).isEmpty());
    }

    void conversationHeadersUseSentAndReceivedColours()
    {
        MamChatWidget list;
        list.setHistoryLoading(true);
        list.resize(420, 400);
        NativeChatTheme classic = NativeChatThemes::instance()->theme(QStringLiteral("classic"));
        classic.avatarSize = 0;
        list.setTheme(classic);
        list.setDirectionColors(QColor("#ff0000"), QColor("#0000ff"));
        list.appendMessage(message(QStringLiteral("in"), QStringLiteral("Hello")));
        list.appendMessage(message(QStringLiteral("out"), QStringLiteral("Hi"), 1, true));
        list.show();
        QTRY_VERIFY(list.itemWidget(0) && list.itemWidget(1));
        // As in the legacy text log: time and nickname in the colour of
        // received or sent messages, the text in the text colour.
        const auto colourOf = [&list](int index, const QString &text) {
            return list.itemWidget(index)
                ->findChild<ChatMessageText *>(QStringLiteral("mamBody"))
                ->document()
                ->find(text)
                .charFormat()
                .foreground()
                .color();
        };
        QCOMPARE(colourOf(0, QStringLiteral("<Peer>")), QColor("#0000ff"));
        QCOMPARE(colourOf(0, QStringLiteral("[")), QColor("#0000ff"));
        QCOMPARE(colourOf(1, QStringLiteral("[")), QColor("#ff0000"));
        QVERIFY(colourOf(0, QStringLiteral("Hello")) != QColor("#0000ff"));
        // The colours follow the options, in place.
        auto *row = list.itemWidget(0);
        list.setDirectionColors(QColor("#aa0000"), QColor("#0000aa"));
        QCOMPARE(list.itemWidget(0), row);
        QCOMPARE(colourOf(0, QStringLiteral("<Peer>")), QColor("#0000aa"));

        // Modern colours the nickname the same way; Bubble, whose bubbles
        // already tell sent from received, does not.
        list.setTheme(NativeChatThemes::instance()->theme(QStringLiteral("modern")));
        const auto author = [&list](int index) {
            auto *row = list.itemWidget(index);
            return row ? row->findChild<QLabel *>(QStringLiteral("mamAuthor")) : nullptr;
        };
        QTRY_VERIFY(author(0) && author(1));
        QCOMPARE(author(0)->palette().color(QPalette::WindowText), QColor("#0000aa"));
        QCOMPARE(author(1)->palette().color(QPalette::WindowText), QColor("#aa0000"));
        list.setTheme(NativeChatThemes::instance()->theme(QStringLiteral("bubble")));
        QTRY_VERIFY(list.itemWidget(0) && list.itemWidget(0)->findChild<QWidget *>(QStringLiteral("mamBubble"))
                    && author(0));
        QCOMPARE(author(0)->palette().color(QPalette::WindowText), list.palette().color(QPalette::Text));
    }

    void localIdentityMergesWithoutClientStanzaId()
    {
        MamChatWidget list;
        list.setHistoryLoading(true);
        list.resize(500,500);
        auto local=message({},QStringLiteral("Original local body"));
        local.setHistoryId(42);
        list.appendMessage(local);
        list.show();
        QTRY_VERIFY(list.itemWidget(0));
        list.setMessageSelected(0,true);
        auto archived=local;
        archived.setArchiveId(QStringLiteral("server-uid"));
        list.prependArchivePage({qMakePair(archived.archiveId(),archived)});
        QCOMPARE(list.messageCount(),1);
        QCOMPARE(list.selectedMessageCount(),1);
        // A source UID aliases the original EDB row, preserving semantic
        // selection anchors instead of replacing them on archive adoption.
        QCOMPARE(list.itemWidget(0)->property("_psiMamRowKey").toString(),QStringLiteral("edb:42"));
        list.appendMessage(archived);
        QCOMPARE(list.messageCount(),1);
    }
    void localOnlyRowsStayInChronologicalPosition()
    {
        MamChatWidget list;
        list.setHistoryLoading(true);
        list.resize(500,600);
        auto local=message({},QStringLiteral("Only in local history"),20);
        local.setHistoryId(42);
        list.appendMessage(local);
        auto old=message(QStringLiteral("old"),QStringLiteral("Old server message"),10);
        auto recent=message(QStringLiteral("recent"),QStringLiteral("Recent server message"),30);
        list.prependArchivePage({qMakePair(QStringLiteral("a"),old),qMakePair(QStringLiteral("b"),recent)});
        QCOMPARE(list.messageCount(),3);
        list.show();
        QTRY_VERIFY(list.itemWidget(2));
        QCOMPARE(list.itemWidget(0)->findChild<ChatMessageText*>()->toPlainText(),QStringLiteral("Old server message"));
        QCOMPARE(list.itemWidget(1)->findChild<ChatMessageText*>()->toPlainText(),QStringLiteral("Only in local history"));
        QCOMPARE(list.itemWidget(2)->findChild<ChatMessageText*>()->toPlainText(),QStringLiteral("Recent server message"));
    }
    void equalTimestampsKeepServerPageOrder()
    {
        MamChatWidget list;
        list.setHistoryLoading(true);
        list.resize(500,600);
        auto old=message(QStringLiteral("old"),QStringLiteral("First"));
        auto recent=message(QStringLiteral("new"),QStringLiteral("Second"));
        list.prependArchivePage({qMakePair(QStringLiteral("z"),old),qMakePair(QStringLiteral("a"),recent)});
        list.show();
        QTRY_VERIFY(list.itemWidget(1));
        QCOMPARE(list.itemWidget(0)->findChild<ChatMessageText*>()->toPlainText(),QStringLiteral("First"));
        QCOMPARE(list.itemWidget(1)->findChild<ChatMessageText*>()->toPlainText(),QStringLiteral("Second"));
    }
    void overlappingEqualTimestampPagesUseArchiveOrder()
    {
        MamChatWidget list;
        list.setHistoryLoading(true);
        list.resize(500,600);
        const auto first=message(QStringLiteral("first"),QStringLiteral("First"));
        const auto second=message(QStringLiteral("second"),QStringLiteral("Second"));
        const auto third=message(QStringLiteral("third"),QStringLiteral("Third"));
        list.prependArchivePage({qMakePair(QStringLiteral("first"),first),qMakePair(QStringLiteral("second"),second)});
        list.prependArchivePage({qMakePair(QStringLiteral("second"),second),qMakePair(QStringLiteral("third"),third)});
        list.show();
        QCOMPARE(list.messageCount(),3);
        QTRY_VERIFY(list.itemWidget(2));
        QCOMPARE(list.itemWidget(0)->findChild<ChatMessageText*>()->toPlainText(),QStringLiteral("First"));
        QCOMPARE(list.itemWidget(1)->findChild<ChatMessageText*>()->toPlainText(),QStringLiteral("Second"));
        QCOMPARE(list.itemWidget(2)->findChild<ChatMessageText*>()->toPlainText(),QStringLiteral("Third"));
    }
    void chatFontUpdatesExistingAndNewDocuments()
    {
        MamChatWidget list;
        QFont small = list.font();
        small.setPointSize(9);
        list.setFont(small);
        list.resize(550, 450);
        list.setHistoryLoading(true);
        list.appendMessage(message(QStringLiteral("old"), QStringLiteral("<b>Bold</b> plain text")));
        list.show();
        QTRY_VERIFY(list.itemWidget(0));
        auto *original = list.itemWidget(0);
        auto *body = original->findChild<ChatMessageText *>();
        auto cursor = body->document()->find(QStringLiteral("Bold"));
        QCOMPARE(cursor.charFormat().fontPointSize(), 9.0);
        const auto weight = cursor.charFormat().fontWeight();
        QFont large = small;
        large.setPointSize(18);
        list.setFont(large);
        list.appendMessage(message(QStringLiteral("new"), QStringLiteral("New message")));
        QTRY_VERIFY(list.itemWidget(1));
        QCOMPARE(list.itemWidget(0), original); // Formatting changes do not replace the row/model.
        for (int i = 0; i < 2; ++i) {
            auto *row = list.itemWidget(i);
            QCOMPARE(row->findChild<QLabel *>(QStringLiteral("mamAuthor"))->font().pointSize(), 18);
            auto *text = row->findChild<ChatMessageText *>();
            for (auto block = text->document()->begin(); block.isValid(); block = block.next())
                for (auto it = block.begin(); !it.atEnd(); ++it)
                    QCOMPARE(it.fragment().charFormat().fontPointSize(), 18.0);
        }
        QCOMPARE(body->document()->find(QStringLiteral("Bold")).charFormat().fontWeight(), weight);
    }

    void groupNicknameClickUsesPlainNickname()
    {
        MamChatWidget list;
        list.setGroupChat(true);
        list.resize(550, 450);
        list.setHistoryLoading(true);
        auto view = message(QStringLiteral("nick"), QStringLiteral("Message"));
        view.setNick(QStringLiteral("Alice <&> /"));
        list.appendMessage(view);
        list.show();
        QTRY_VERIFY(list.itemWidget(0));
        auto *author = list.itemWidget(0)->findChild<QLabel *>(QStringLiteral("mamAuthor"));
        QSignalSpy clicked(&list, &MamChatWidget::nicknameClicked);
        QTest::mouseClick(author, Qt::LeftButton);
        QCOMPARE(clicked.count(), 1);
        QCOMPARE(clicked.first().first().toString(), view.nick());
        QTest::mouseClick(author, Qt::LeftButton, Qt::ControlModifier);
        QCOMPARE(list.selectedMessageCount(), 1);
        QCOMPARE(clicked.count(), 1);
        list.cancelMessageSelection();
        list.setGroupChat(false);
        QTest::mouseClick(author, Qt::LeftButton);
        QCOMPARE(clicked.count(), 1);
    }

    void paletteUpdatesExistingDocumentLinks()
    {
        ChatMessageText body;
        QPalette light = body.palette();
        light.setColor(QPalette::Link, QColor(0, 50, 120));
        body.setPalette(light);
        body.setRichText(QStringLiteral("<a href=\"https://example.org\" style=\"color:#000080\">Link</a>"));
        auto link = body.document()->find(QStringLiteral("Link"));
        QCOMPARE(link.charFormat().foreground().color(), light.color(QPalette::Link));
        QPalette dark = light;
        dark.setColor(QPalette::Link, QColor(128, 184, 255));
        body.setPalette(dark);
        link = body.document()->find(QStringLiteral("Link"));
        QCOMPARE(link.charFormat().foreground().color(), dark.color(QPalette::Link));
        QCOMPARE(link.charFormat().anchorHref(), QStringLiteral("https://example.org"));
    }

    void desktopPaletteStorageAndPreview()
    {
        QPalette light;
        light.setColor(QPalette::Base, Qt::white);
        light.setColor(QPalette::Text, Qt::black);
        const auto dark = DesktopColorPalette::preview(QStringLiteral("dark"), light);
        QCOMPARE(DesktopColorPalette::name(light), QStringLiteral("light"));
        QCOMPARE(DesktopColorPalette::name(dark), QStringLiteral("dark"));
        const QString logical = QStringLiteral("options.ui.look.colors.chat.background");
        QCOMPARE(DesktopColorPalette::optionPath(logical, QStringLiteral("dark")),
                 QStringLiteral("options.ui.look.palettes.dark.chat.background"));
        QVERIFY(DesktopColorPalette::optionPath(logical, QStringLiteral("light"))
            != DesktopColorPalette::optionPath(logical, QStringLiteral("dark")));
        QCOMPARE(DesktopColorPalette::preview(QStringLiteral("dark"), dark), dark);
        QCOMPARE(DesktopColorPalette::preview(QStringLiteral("light"), dark).color(QPalette::Base), QColor(Qt::white));
        MamChatWidget list;
        list.setHoverHighlightEnabled(false); // Assert the unhovered palette regardless of cursor position.
        list.resize(550, 450);
        list.setPalette(light);
        list.setHistoryLoading(true);
        list.appendMessage(message(QStringLiteral("one"), QStringLiteral("Message")));
        list.show();
        QTRY_VERIFY(list.itemWidget(0));
        auto *row = list.itemWidget(0);
        list.setPalette(dark);
        QCOMPARE(list.itemWidget(0), row);
        QCOMPARE(row->palette().color(QPalette::Base), dark.color(QPalette::Base));
        QCOMPARE(row->findChild<ChatMessageText *>()->palette().color(QPalette::Text), dark.color(QPalette::Text));
        list.setPalette(light);
        QCOMPARE(row->palette().color(QPalette::Base), QColor(Qt::white));
    }

    void applicationPaletteUpdatesExistingRows_data()
    {
        QTest::addColumn<bool>("classic");
        QTest::addColumn<bool>("groupChat");
        QTest::newRow("modern-chat") << false << false;
        QTest::newRow("classic-chat") << true << false;
        QTest::newRow("modern-muc") << false << true;
        QTest::newRow("classic-muc") << true << true;
    }

    void applicationPaletteUpdatesExistingRows()
    {
        QFETCH(bool, classic);
        QFETCH(bool, groupChat);
        const QPalette original = QApplication::palette();
        const auto     restore  = qScopeGuard([&] { QApplication::setPalette(original); });
        QPalette       light    = DesktopColorPalette::preview(QStringLiteral("light"),
                                                               DesktopColorPalette::preview(QStringLiteral("dark"), original));
        const QPalette dark     = DesktopColorPalette::preview(QStringLiteral("dark"), light);
        QApplication::setPalette(light);
        QWidget window;
        // Chat windows have a stylesheet, even when it only styles correction
        // mode in the composer. Qt then changes palette propagation for all
        // of the window's children, including unrelated message widgets.
        window.setStyleSheet(QStringLiteral("QTextEdit[correction=\"true\"] { background-color: rgb(160,160,0); }"));
        window.resize(550, 450);
        MamChatWidget list(&window);
        list.setHoverHighlightEnabled(false); // Hover/palette interaction is covered separately.
        list.setGroupChat(groupChat);
        const QColor nickColor(0, 170, 170);
        if (groupChat)
            list.setNicknameColorResolver([nickColor](const MessageView &) { return nickColor; });
        if (classic)
            list.setTheme(NativeChatThemes::instance()->theme(QStringLiteral("classic")));
        list.resize(550, 450);
        list.setHistoryLoading(true);
        auto apply = [&] {
            QPalette palette = QApplication::palette();
            palette.setColor(QPalette::Base, palette.color(QPalette::Base));
            palette.setColor(QPalette::Window, palette.color(QPalette::Base));
            palette.setColor(QPalette::Text, palette.color(QPalette::Text));
            const QSignalBlocker blocker(&list);
            list.setPalette(palette);
            list.viewport()->setPalette(list.palette());
            list.setInformationalColor(palette.color(QPalette::Base).lightness() < 128 ? QColor("#8bd58b")
                                                                                       : QColor("#008000"));
        };
        connect(&list, &MamChatWidget::paletteChanged, &list, apply);
        apply();
        auto existing = message("existing",
                                "<b>Existing text</b> <a href='https://example.org'>link</a> "
                                "<span style='color:#ff0000'>red</span>");
        existing.setReactionTargetId("existing");
        list.appendMessage(existing);
        MessageView reaction(MessageView::Reactions);
        reaction.setReactionsId("existing");
        reaction.setNick(QStringLiteral("Peer"));
        reaction.setUserId(QStringLiteral("peer@example.org"));
        reaction.setReactions({ QString::fromUtf8("👍"), QString::fromUtf8("❤️") });
        list.appendMessage(reaction);
        list.toggleReaction("existing", QString::fromUtf8("👍"));
        MessageView subject(MessageView::Subject);
        subject.setPlainText("Room subject");
        list.appendMessage(subject);
        window.show();
        list.show();
        QTRY_VERIFY(list.itemWidget(0) && list.itemWidget(1));
        auto *row      = list.itemWidget(0);
        auto *body     = row->findChild<ChatMessageText *>();
        auto *document = body->document();
        const auto chips = row->findChildren<QPushButton *>("mamReactionChip");
        QCOMPARE(chips.size(), 2);
        QPushButton *checked = nullptr;
        QPushButton *unchecked = nullptr;
        for (auto *chip : chips) {
            if (chip->isChecked())
                checked = chip;
            else
                unchecked = chip;
            QCOMPARE(chip->palette().color(QPalette::Active, QPalette::ButtonText),
                     light.color(QPalette::Active, QPalette::Text));
        }
        QVERIFY(checked && unchecked);
        body->selectAll();
        for (const auto &palette : { dark, light }) {
            QApplication::setPalette(palette);
            apply();
            window.setStyleSheet(window.styleSheet()); // KDE/Psi repolishes after the palette update.
            QCoreApplication::processEvents();
            QCOMPARE(list.itemWidget(0), row);
            QCOMPARE(row->findChildren<QPushButton *>("mamReactionChip"), chips);
            QVERIFY(checked->isChecked() && !unchecked->isChecked());
            for (auto *chip : chips)
                for (auto group : { QPalette::Active, QPalette::Inactive, QPalette::Disabled })
                    QCOMPARE(chip->palette().color(group, QPalette::ButtonText),
                             palette.color(group, QPalette::Text));
            QCOMPARE(row->palette().color(QPalette::Base), palette.color(QPalette::Base));
            QCOMPARE(body->palette().color(QPalette::Text), palette.color(QPalette::Text));
            QCOMPARE(body->viewport()->palette().color(QPalette::Base), palette.color(QPalette::Base));
            QCOMPARE(body->viewport()->palette().color(QPalette::Text), palette.color(QPalette::Text));
            QColor timeColor = classic && groupChat ? nickColor : palette.color(QPalette::Text);
            if (!classic)
                timeColor.setAlpha(188);
            if (classic) {
                // The legacy text log has the time and nickname in the text.
                QCOMPARE(document->find(QStringLiteral("<Peer>")).charFormat().foreground().color(),
                         groupChat ? nickColor : palette.color(QPalette::Text));
                QCOMPARE(document->find(QStringLiteral("[")).charFormat().foreground().color(), timeColor);
            } else {
                QCOMPARE(row->findChild<QLabel *>("mamAuthor")->palette().color(QPalette::Text),
                         groupChat ? nickColor : palette.color(QPalette::Text));
                QCOMPARE(row->findChild<QLabel *>("mamTimestamp")->palette().color(QPalette::Text), timeColor);
            }
            auto *subjectBody = list.itemWidget(1)->findChild<ChatMessageText *>();
            QCOMPARE(subjectBody->palette().color(QPalette::Base), palette.color(QPalette::Base));
            QCOMPARE(subjectBody->palette().color(QPalette::Text),
                     palette.color(QPalette::Base).lightness() < 128 ? QColor("#8bd58b") : QColor("#008000"));
            QCOMPARE(body->document(), document);
            QVERIFY(body->textCursor().selectedText().endsWith(QString("Existing text link red")));
            QCOMPARE(document->find("link").charFormat().foreground().color(), palette.color(QPalette::Link));
            QCOMPARE(document->find("red").charFormat().foreground().color(), QColor(Qt::red));
            QCOMPARE(document->find("Existing").charFormat().fontWeight(), int(QFont::Bold));
        }
    }

    void wholeMessageSelectionColorsAndText_data()
    {
        QTest::addColumn<bool>("dark");
        QTest::newRow("light") << false;
        QTest::newRow("dark") << true;
    }
    void wholeMessageSelectionColorsAndText()
    {
        QFETCH(bool, dark);
        MamChatWidget list;
        list.setHoverHighlightEnabled(false); // Cancellation should restore the unhovered surface here.
        QPalette palette = list.palette();
        const QColor base = dark ? QColor(25, 25, 25) : QColor(Qt::white);
        palette.setColor(QPalette::Base, base);
        palette.setColor(QPalette::Window, base);
        palette.setColor(QPalette::Text, dark ? Qt::white : Qt::black);
        palette.setColor(QPalette::Highlight, QColor(0, 120, 230));
        list.setPalette(palette);
        list.resize(550, 450);
        list.setHistoryLoading(true);
        for (int i = 0; i < 3; ++i)
            list.appendMessage(message(QString::number(i), QStringLiteral("Selectable message text"), i));
        list.show();
        QTRY_VERIFY(list.itemWidget(0) && list.itemWidget(1) && list.itemWidget(2));
        auto *first = list.itemWidget(0)->findChild<ChatMessageText *>();
        auto *other = list.itemWidget(2)->findChild<ChatMessageText *>();
        first->selectAll();
        other->selectAll();
        QVERIFY(first->textCursor().hasSelection() && other->textCursor().hasSelection());
        list.selectMessageRange(0, 1);
        QVERIFY(!first->textCursor().hasSelection());
        QVERIFY(!other->textCursor().hasSelection());
        QCOMPARE(first->textInteractionFlags(), Qt::TextInteractionFlags(Qt::NoTextInteraction));
        const QColor selected = list.itemWidget(0)->palette().color(QPalette::Base);
        QVERIFY(selected != base);
        auto bodyPixel = [&list](int index) {
            auto *body = list.itemWidget(index)->findChild<ChatMessageText *>();
            const auto point = body->viewport()->mapTo(&list, QPoint(body->viewport()->width() - 3,
                                                                     body->viewport()->height() - 3));
            const auto image = list.grab().toImage();
            return image.pixelColor(qRound(point.x() * image.devicePixelRatio()),
                                    qRound(point.y() * image.devicePixelRatio()));
        };
        QTRY_COMPARE(bodyPixel(0), selected);
        QTRY_COMPARE(bodyPixel(1), selected);
        QTRY_COMPARE(bodyPixel(2), base);
        list.cancelMessageSelection();
        QTRY_COMPARE(bodyPixel(0), base);
        QVERIFY(first->textInteractionFlags().testFlag(Qt::TextSelectableByMouse));
        first->selectAll();
        QVERIFY(first->textCursor().hasSelection());
    }

    void draggingFromTextClearsThePartialSelection()
    {
        MamChatWidget list;
        list.resize(550, 450);
        list.setHistoryLoading(true);
        for (int i = 0; i < 3; ++i)
            list.appendMessage(message(QString::number(i), QStringLiteral("Selectable message text"), i));
        list.show();
        QTRY_VERIFY(list.itemWidget(0) && list.itemWidget(2));
        auto *body = list.itemWidget(0)->findChild<ChatMessageText *>();
        auto *target = body->viewport();
        const QPointF start(2, 7);
        QMouseEvent press(QEvent::MouseButtonPress, start,
                          target->mapTo(target->window(), (start).toPoint()), target->mapToGlobal((start).toPoint()),
                          Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(target, &press);
        QMouseEvent inside(QEvent::MouseMove, QPointF(60, 7),
                          target->mapTo(target->window(), (QPointF(60, 7)).toPoint()), target->mapToGlobal((QPointF(60, 7)).toPoint()),
                          Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(target, &inside);
        QVERIFY(body->textCursor().hasSelection());
        const auto third = target->mapFromGlobal(list.itemWidget(2)->mapToGlobal(QPoint(60, 20)));
        QMouseEvent outside(QEvent::MouseMove, QPointF(third),
                          target->mapTo(target->window(), (QPointF(third)).toPoint()), target->mapToGlobal((QPointF(third)).toPoint()),
                          Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(target, &outside);
        QCOMPARE(list.selectedMessageCount(), 3);
        QVERIFY(!body->textCursor().hasSelection());
        QMouseEvent release(QEvent::MouseButtonRelease, QPointF(third),
                          target->mapTo(target->window(), (QPointF(third)).toPoint()), target->mapToGlobal((QPointF(third)).toPoint()),
                          Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(target, &release);
        QVERIFY(!body->textCursor().hasSelection());
        list.cancelMessageSelection();
        QApplication::sendEvent(target, &press);
        QApplication::sendEvent(target, &inside);
        QVERIFY(body->textCursor().hasSelection());
    }

    void informationalRowsHaveSemanticPresentation()
    {
        for (bool classic : {false, true}) {
            MamChatWidget list;
            if (classic)
                list.setTheme(NativeChatThemes::instance()->theme(QStringLiteral("classic")));
            list.setInformationalColor(QColor(0, 128, 0));
            list.resize(650, 550);
            list.setHistoryLoading(true);
            const auto ordinary = message(QStringLiteral("ordinary"), QStringLiteral("Ordinary message"));
            list.appendMessage(ordinary);
            const QList<MessageView::Type> types {MessageView::System, MessageView::Subject, MessageView::Status,
                MessageView::MUCJoin, MessageView::MUCPart, MessageView::NickChange, MessageView::Urls,
                MessageView::FileTransferRequest, MessageView::FileTransferFinished};
            for (auto type : types) {
                MessageView view(type);
                view.setPlainText(type == MessageView::Subject ? QStringLiteral("Room subject") : QStringLiteral("System notice"));
                view.setDateTime(ordinary.dateTime());
                list.appendMessage(view);
            }
            list.show();
            QTRY_VERIFY(list.itemWidget(types.size()));
            if (!classic) {
                auto *stamp = list.itemWidget(0)->findChild<QLabel *>(QStringLiteral("mamTimestamp"));
                QVERIFY(stamp);
                QCOMPARE(stamp->toolTip(), MamChatWidget::fullTimestamp(ordinary.dateTime()));
            }
            for (int i = 1; i <= types.size(); ++i) {
                auto *row = list.itemWidget(i);
                auto *body = row->findChild<ChatMessageText *>();
                QVERIFY(body);
                QVERIFY(!row->findChild<QLabel *>(QStringLiteral("mamTimestamp")));
                QVERIFY(!row->findChild<QLabel *>(QStringLiteral("mamAuthor")));
                QCOMPARE(body->palette().color(QPalette::Text), QColor(0, 128, 0));
                QVERIFY(body->viewport()->toolTip().isEmpty());
                QVERIFY(row->toolTip().isEmpty());
                QCOMPARE(body->document()->begin().blockFormat().alignment() & Qt::AlignHorizontal_Mask,
                         Qt::Alignment(types.at(i - 1) == MessageView::Subject || classic ? Qt::AlignLeft
                                                                                          : Qt::AlignHCenter));
            }
            if (!classic && !qEnvironmentVariableIsEmpty("PSI_NATIVE_CHAT_SYSTEM_SCREENSHOT"))
                list.grab().save(qEnvironmentVariable("PSI_NATIVE_CHAT_SYSTEM_SCREENSHOT"));
            list.setInformationalColor(QColor(100, 0, 140));
            QCOMPARE(list.itemWidget(1)->findChild<ChatMessageText *>()->palette().color(QPalette::Text), QColor(100, 0, 140));
        }
    }

    void escapeCancelsSelectionBeforeEnclosingCloseAction()
    {
        QWidget window;
        auto *layout = new QVBoxLayout(&window);
        auto *list = new MamChatWidget(&window);
        auto *composer = new QPlainTextEdit(&window);
        layout->addWidget(list, 1);
        layout->addWidget(composer);
        QAction closeAction(&window);
        closeAction.setShortcut(QKeySequence(Qt::Key_Escape));
        window.addAction(&closeAction);
        QSignalSpy closed(&closeAction, &QAction::triggered);

        window.resize(550, 480);
        list->setHistoryLoading(true);
        list->appendMessage(message("first", "First message"));
        list->appendMessage(message("second", "Second message", 1));
        window.show();
        QApplication::setActiveWindow(&window);
        QTRY_VERIFY(list->itemWidget(0) && list->itemWidget(1));

        composer->setFocus();
        QTRY_VERIFY(composer->hasFocus());
        QTest::keyClick(composer, Qt::Key_Escape);
        QCOMPARE(closed.count(), 1);

        auto *body = list->itemWidget(0)->findChild<ChatMessageText *>();
        QVERIFY(body);
        QTest::mouseClick(body->viewport(), Qt::LeftButton);
        QTRY_VERIFY(list->hasFocus() || list->isAncestorOf(QApplication::focusWidget()));
        QTest::keyClick(QApplication::focusWidget(), Qt::Key_Escape);
        QCOMPARE(closed.count(), 2);

        list->selectMessageRange(0, 1);
        QCOMPARE(list->selectedMessageCount(), 2);
        list->setFocus();
        QTRY_VERIFY(list->hasFocus());
        QTest::keyClick(list, Qt::Key_Escape);
        QCOMPARE(list->selectedMessageCount(), 0);
        QCOMPARE(closed.count(), 2);
        QTest::keyClick(list, Qt::Key_Escape);
        QCOMPARE(closed.count(), 3);

        // Regression: selecting messages from the context menu does not
        // guarantee that the list owns keyboard focus.
        list->selectMessageRange(0, 1);
        composer->setFocus();
        QTRY_VERIFY(composer->hasFocus());
        QTest::keyClick(composer, Qt::Key_Escape);
        QCOMPARE(list->selectedMessageCount(), 0);
        QCOMPARE(closed.count(), 3);

        // The most specific mode wins: selection, then find, then close.
        QSignalSpy findClosed(list, &MamChatWidget::closeFindBarRequested);
        connect(list, &MamChatWidget::closeFindBarRequested, list, [list] { list->setFindBarOpen(false); });
        list->setFindBarOpen(true);
        list->selectMessageRange(0, 1);
        QTest::keyClick(composer, Qt::Key_Escape);
        QCOMPARE(list->selectedMessageCount(), 0);
        QCOMPARE(findClosed.count(), 0);
        QCOMPARE(closed.count(), 3);
        QTest::keyClick(composer, Qt::Key_Escape);
        QCOMPARE(findClosed.count(), 1);
        QCOMPARE(closed.count(), 3);
        QTest::keyClick(composer, Qt::Key_Escape);
        QCOMPARE(closed.count(), 4);

        // A selected but hidden timeline (another tab) must not consume
        // Escape from the currently visible chat.
        list->selectMessageRange(0, 1);
        list->hide();
        composer->setFocus();
        QTest::keyClick(composer, Qt::Key_Escape);
        QCOMPARE(list->selectedMessageCount(), 2);
        QCOMPARE(closed.count(), 5);
        list->show();
        composer->setFocus();
        QTest::keyClick(composer, Qt::Key_Escape);
        QCOMPARE(list->selectedMessageCount(), 0);
        QCOMPARE(closed.count(), 5);
    }

    void selectionFollowsLayoutDirection()
    {
        for (const auto &theme : { NativeChatBuiltins::classic(), NativeChatBuiltins::modern(),
                                   NativeChatBuiltins::bubble({ 50, true }) }) {
            for (auto direction : { Qt::LeftToRight, Qt::RightToLeft }) {
                MamChatWidget chat;
                chat.setLayoutDirection(direction);
                chat.resize(500, 420);
                chat.setHistoryLoading(true);
                chat.setTheme(theme);
                chat.appendMessage(message(QStringLiteral("own"), QStringLiteral("Alpha"), 1, true));
                chat.appendMessage(message(QStringLiteral("peer"), QStringLiteral("Beta"), 2));
                chat.show();
                QTRY_VERIFY(chat.itemWidget(0) && chat.itemWidget(1));
                chat.selectMessageRange(0, 1);
                for (int width : { 500, 2600, 500 }) {
                    chat.resize(width, 420);
                    for (int i : { 0, 1 }) {
                        auto *row = chat.itemWidget(i);
                        auto *check = row->findChild<QCheckBox *>(QStringLiteral("mamMessageSelection"));
                        QVERIFY(check && check->isVisible());
                        QTRY_VERIFY(direction == Qt::LeftToRight
                                        ? check->mapTo(row, QPoint()).x() > row->width() * 3 / 4
                                        : check->mapTo(row, QPoint()).x() < row->width() / 4);
                    }
                }
            }
        }
    }

    void messageSelectionChecks_data()
    {
        QTest::addColumn<bool>("classic");
        QTest::newRow("modern") << false;
        QTest::newRow("classic") << true;
    }
    void messageSelectionChecks()
    {
        QFETCH(bool, classic);
        MamChatWidget list;
        if (classic)
            list.setTheme(NativeChatThemes::instance()->theme(QStringLiteral("classic")));
        list.resize(550, 480);
        list.setHistoryLoading(true);
        for (int i = 0; i < 3; ++i)
            list.appendMessage(message(QString::number(i), QStringLiteral("Message text"), i));
        list.show();
        QTRY_VERIFY(list.itemWidget(0) && list.itemWidget(1) && list.itemWidget(2));
        auto *first = list.itemWidget(0)->findChild<QCheckBox *>();
        auto *second = list.itemWidget(1)->findChild<QCheckBox *>();
        auto *third = list.itemWidget(2)->findChild<QCheckBox *>();
        QVERIFY(first && second && third);
        QVERIFY(first->isHidden() && second->isHidden() && third->isHidden());
        list.selectMessageRange(0, 1);
        QCOMPARE(list.selectedMessageCount(), 2);
        QVERIFY(first->isVisible() && first->isChecked());
        QVERIFY(second->isVisible() && second->isChecked());
        QVERIFY(third->isVisible() && !third->isChecked());
        QTest::mouseClick(third, Qt::LeftButton);
        QCOMPARE(list.selectedMessageCount(), 3);
        QVERIFY(third->isChecked());
        QTest::mouseClick(first, Qt::LeftButton);
        QCOMPARE(list.selectedMessageCount(), 2);
        QVERIFY(!first->isChecked());
        list.cancelMessageSelection();
        QCOMPARE(list.selectedMessageCount(), 0);
        QVERIFY(first->isHidden() && second->isHidden() && third->isHidden());
        list.selectMessageRange(0, 2);
        list.clearMessages(); // Cancel while rows still have valid model entries.
        QCOMPARE(list.selectedMessageCount(), 0);
        QCOMPARE(list.messageCount(), 0);
    }

    void selectionCheckUsesCurrentRowIdentity()
    {
        MamChatWidget list;
        list.resize(550, 480);
        list.setHistoryLoading(true);
        const auto live = message(QStringLiteral("live"), QStringLiteral("Live message"));
        list.appendMessage(live);
        list.show();
        QTRY_VERIFY(list.itemWidget(0));
        list.setMessageSelected(0, true);
        // Adopt an archive UID without replacing the visible row.
        QCOMPARE(list.prependArchivePage({qMakePair(QStringLiteral("adopted"), live)}), 0);
        QCOMPARE(list.prependArchivePage({qMakePair(QStringLiteral("older"),
            message(QStringLiteral("old"), QStringLiteral("Older message"), -10))}), 1);
        QTRY_VERIFY(list.itemWidget(1));
        auto *check = list.itemWidget(1)->findChild<QCheckBox *>();
        QVERIFY(check && check->isChecked());
        QTest::mouseClick(check, Qt::LeftButton);
        QCOMPARE(list.selectedMessageCount(), 0);
        QVERIFY(check->isHidden());
    }

    void rowsUseDocumentHeightAtActualWidth_data()
    {
        QTest::addColumn<bool>("modern");
        QTest::newRow("modern") << true;
        QTest::newRow("classic") << false;
    }
    void rowsUseDocumentHeightAtActualWidth()
    {
        QFETCH(bool, modern);
        MamChatWidget list;
        if (!modern)
            list.setTheme(NativeChatThemes::instance()->theme(QStringLiteral("classic")));
        list.resize(750, 700);
        list.setHistoryLoading(true);
        list.appendMessage(message(QStringLiteral("short"), QStringLiteral("Short message")));
        list.appendMessage(message(QStringLiteral("long"), QStringLiteral("Wrapping message text with several words. ").repeated(12)));
        list.show();
        QTRY_VERIFY(list.itemWidget(0) && list.itemWidget(1));
        auto *row = list.itemWidget(0);
        auto *body = row->findChild<ChatMessageText *>();
        auto *author = row->findChild<QLabel *>(QStringLiteral("mamAuthor"));
        // Classic has the nickname in the text.
        QVERIFY(body && (author || !modern));
        if (modern) {
            const int authorBottom = author->mapTo(row, QPoint(0, author->height())).y();
            const int bodyTop      = body->mapTo(row, QPoint()).y();
            QVERIFY2(bodyTop - authorBottom <= 6, "Header/body spacing must not absorb excess row height");
        }
        const int authorHeight = author ? author->height() : 0;
        // Rich QTextDocument height-for-width settles after materialization.
        // Also count the avatar: on Qt6 a 40px avatar can be taller than the
        // combined author/body text, and determines the minimum row height.
        auto *avatar = row->findChild<QLabel *>(QStringLiteral("mamAvatar"));
        const int avatarHeight = avatar ? avatar->height() : 0;
        auto *dateDivider = row->findChild<QWidget *>(QStringLiteral("mamDateDivider"));
        const int dateHeight = dateDivider ? dateDivider->height() : 0;
        QTRY_VERIFY2(row->height() <= qMax(avatarHeight,
                                           authorHeight + body->heightForWidth(body->width()) + 3)
                                            + 18 + dateHeight,
                     qPrintable(QStringLiteral("row=%1 avatar=%2 author=%3 body=%4 width=%5")
                                    .arg(row->height()).arg(avatarHeight).arg(authorHeight)
                                    .arg(body->heightForWidth(body->width())).arg(body->width())));
        auto *wrapped = list.itemWidget(1)->findChild<ChatMessageText *>();
        QVERIFY(wrapped);
        QTRY_VERIFY(qAbs(wrapped->height() - wrapped->heightForWidth(wrapped->width())) <= 1);
        const int wideHeight = list.itemWidget(1)->height();
        list.resize(340, 700);
        QTRY_VERIFY(list.itemWidget(1)->height() > wideHeight);
        list.resize(750, 700);
        QTRY_COMPARE(list.itemWidget(1)->height(), wideHeight);
        if (modern && !qEnvironmentVariableIsEmpty("PSI_NATIVE_CHAT_GEOMETRY_SCREENSHOT"))
            list.grab().save(qEnvironmentVariable("PSI_NATIVE_CHAT_GEOMETRY_SCREENSHOT"));
    }

    void psiIconsRenderAndCopyAsEmoticons()
    {
        MamChatWidget list;
        list.resize(500, 220);
        list.setHistoryLoading(true);
        const QString rich = QStringLiteral("Hello <icon name=\"test/smile\" text=\":)\"> world");
        list.appendMessage(message(QStringLiteral("icon"), rich));
        list.show();
        QTRY_VERIFY(list.itemWidget(0));
        auto *body = list.itemWidget(0)->findChild<ChatMessageText *>();
        QVERIFY(body);
        QVERIFY(body->document()->documentLayout()->handlerForObject(QTextFormat::UserObject));
        QVERIFY(body->toPlainText().contains(QChar::ObjectReplacementCharacter));
        const auto pixels = body->viewport()->grab().toImage();
        int iconPixels = 0;
        for (int y = 0; y < pixels.height(); ++y)
            for (int x = 0; x < pixels.width(); ++x)
                if (pixels.pixelColor(x, y) == QColor(245, 10, 220))
                    ++iconPixels;
        QVERIFY2(iconPixels >= 100, "PsiRichText's actual object handler must paint the icon asset");
        body->selectAll();
        body->copy();
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("Hello :) world"));
        QTest::mouseClick(body->viewport(), Qt::LeftButton, Qt::ControlModifier, QPoint(2, 2));
        QCOMPARE(list.selectedMessageCount(), 1);
        QVERIFY(!body->textCursor().hasSelection());
        list.copySelectedMessages();
        QVERIFY(QApplication::clipboard()->text().contains(QStringLiteral("Hello :) world")));
    }

    void wheelOverLongRoomSubjectUsesChatFont()
    {
        const int lines = QApplication::wheelScrollLines();
        const auto restore = qScopeGuard([lines] { QApplication::setWheelScrollLines(lines); });
        QApplication::setWheelScrollLines(3);
        MamChatWidget list;
        list.resize(500, 360);
        list.setHistoryLoading(true);
        list.setSmoothScrollingEnabled(false);
        list.setGroupChat(true);
        MessageView subject(MessageView::Subject);
        subject.setPlainText(QStringLiteral("Long conference topic ").repeated(300));
        list.appendMessage(subject);
        list.show();
        list.scrollToIndex(0, MamChatWidget::Alignment::Top);
        QTRY_VERIFY(list.itemWidget(0));
        QTRY_VERIFY(list.verticalScrollBar()->maximum() > 300);
        QTRY_COMPARE(list.verticalScrollBar()->value(), 0);
        for (int estimate : { 72, 600 }) {
            list.setDefaultItemHeight(estimate);
            auto *body = list.itemWidget(0)->findChild<ChatMessageText *>();
            QVERIFY(body);
            const int before = list.verticalScrollBar()->value();
            QWheelEvent wheel(QPointF(4, 4), QPointF(body->viewport()->mapToGlobal(QPoint(4, 4))),
                              QPoint(), QPoint(0, -120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QApplication::sendEvent(body->viewport(), &wheel);
            QCOMPARE(list.verticalScrollBar()->value() - before, 3 * list.fontMetrics().lineSpacing());
            QCOMPARE(list.defaultItemHeight(), estimate);
        }
    }

    void wheelOverTextScrollsTimeline()
    {
        MamChatWidget list;
        list.resize(500, 220);
        list.setHistoryLoading(true);
        for (int i = 0; i < 30; ++i)
            list.appendMessage(message(QString::number(i), QStringLiteral("Message text"), i));
        list.show();
        list.scrollToIndex(0, MamChatWidget::Alignment::Top);
        QTRY_VERIFY(list.verticalScrollBar()->maximum() > 0);
        QTRY_COMPARE(list.verticalScrollBar()->value(), 0);
        QTRY_VERIFY(list.itemWidget(0));
        auto *body = list.itemWidget(0)->findChild<ChatMessageText *>();
        QVERIFY(body);
        QWheelEvent wheel(QPointF(4, 4), QPointF(body->viewport()->mapToGlobal(QPoint(4, 4))),
                          QPoint(), QPoint(0, -120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(body->viewport(), &wheel);
        QTRY_VERIFY(list.verticalScrollBar()->value() > 0);
        QCOMPARE(body->verticalScrollBar()->value(), 0);
    }

    void sharedTimestampSettingFollowsAllThemesAndQuotes()
    {
        MamChatWidget list;
        list.resize(650, 420);
        list.setHistoryLoading(true);
        auto original = message(QStringLiteral("original"), QStringLiteral("Source text"));
        original.setDateTime(QDateTime::currentDateTime().addSecs(-125));
        original.setUserId(QStringLiteral("peer@example.org/phone"));
        original.setReactionTargetId(QStringLiteral("original-target"));
        auto reply = message(QStringLiteral("answer"), QStringLiteral("Reply"), 1);
        reply.setDateTime(original.dateTime().addSecs(30));
        reply.setReply({ QStringLiteral("original-target"), QStringLiteral("peer@example.org/phone"),
                         QStringLiteral("Peer"), QStringLiteral("Source text") });
        list.appendMessage(original);
        list.appendMessage(reply);
        list.show();
        QTRY_VERIFY(list.itemWidget(0) && list.itemWidget(1));
        const QString clock = ChatTimestamp::format(original.dateTime(), ChatTimestamp::Mode::Clock);
        auto quoteLabel = [&list]() -> QLabel * {
            auto *row = list.itemWidget(1);
            return row ? row->findChild<QLabel *>(QStringLiteral("previewTimestamp")) : nullptr;
        };
        auto sourceTime = [&list](bool inText) {
            auto *row = list.itemWidget(0);
            if (!row)
                return QString();
            if (inText) {
                auto *body = row->findChild<ChatMessageText *>(QStringLiteral("mamBody"));
                return body ? body->toPlainText() : QString();
            }
            auto *label = row->findChild<QLabel *>(QStringLiteral("mamTimestamp"));
            return label ? label->text() : QString();
        };
        for (const QString &id : { QStringLiteral("modern"), QStringLiteral("bubble"),
                                   QStringLiteral("classic") }) {
            const bool classic = id == QLatin1String("classic");
            const QString themeClock = classic ? original.dateTime().toLocalTime().toString(QStringLiteral("HH:mm:ss"))
                                               : clock;
            // Set the preference before recreating the theme rows: the new
            // renderer then materializes the preferred presentation directly.
            list.setTimestampMode(ChatTimestamp::Mode::Clock);
            list.setTheme(NativeChatThemes::instance()->theme(id));
            // Native row replacement settles asynchronously when the theme
            // changes layout height. First confirm the requested theme landed.
            if (classic)
                QTRY_VERIFY(list.itemWidget(0)
                            && !list.itemWidget(0)->findChild<QLabel *>(QStringLiteral("mamTimestamp")));
            else if (id == QLatin1String("bubble"))
                QTRY_VERIFY(list.itemWidget(0)
                            && list.itemWidget(0)->findChild<QWidget *>(QStringLiteral("mamBubble")));
            else
                QTRY_VERIFY(list.itemWidget(0)
                            && !list.itemWidget(0)->findChild<QWidget *>(QStringLiteral("mamBubble")));
            QTRY_VERIFY(quoteLabel() && quoteLabel()->text() == themeClock);
            QCOMPARE(quoteLabel()->toolTip(), ChatTimestamp::full(original.dateTime()));
            QTRY_VERIFY(sourceTime(classic).contains(themeClock));

            list.setTimestampMode(ChatTimestamp::Mode::Relative);
            const QString themeRelative = classic ? themeClock : ChatTimestamp::relative(original.dateTime());
            QTRY_VERIFY(quoteLabel() && quoteLabel()->text() == themeRelative);
            QTRY_VERIFY(sourceTime(classic).contains(themeRelative));
        }
    }

    void semanticTimestampBoundaries()
    {
        const auto now = QDateTime::fromString(QStringLiteral("2026-10-18T12:34:56+03:00"), Qt::ISODate);
        QCOMPARE(MamChatWidget::displayTime({}, now), QString());
        QCOMPARE(MamChatWidget::displayTime(now, now), QStringLiteral("just now"));
        QCOMPARE(MamChatWidget::displayTime(now.addSecs(-59), now), QStringLiteral("just now"));
        QVERIFY(MamChatWidget::displayTime(now.addSecs(-60), now).contains(QStringLiteral("1")));
        QVERIFY(MamChatWidget::displayTime(now.addSecs(-3600), now).contains(QStringLiteral("1")));
        QVERIFY(MamChatWidget::displayTime(now.addSecs(-86399), now).contains(QStringLiteral("23")));
        QCOMPARE(MamChatWidget::displayTime(now.addSecs(-86400), now), QStringLiteral("1 day ago"));
        QCOMPARE(MamChatWidget::displayTime(now.addSecs(60), now), QStringLiteral("just now"));
        QCOMPARE(ChatTimestamp::format(now, ChatTimestamp::Mode::Clock, now),
                 now.toLocalTime().toString(QStringLiteral("HH:mm")));
        QCOMPARE(ChatTimestamp::format(now.addDays(-2), ChatTimestamp::Mode::Relative, now),
                 QStringLiteral("2 days ago"));
        QVERIFY(ChatTimestamp::nextChangeMs(now.addSecs(-61), now) > 0);
        QVERIFY(!ChatTimestamp::usesRelative(QStringLiteral("HH:mm:ss"), ChatTimestamp::Mode::Relative));
        QVERIFY(ChatTimestamp::usesRelative(QStringLiteral("HH:mm:ss {relative}"), ChatTimestamp::Mode::Clock));
        QVERIFY(ChatTimestamp::usesRelative({}, ChatTimestamp::Mode::Relative));
        const QString mixed = ChatTimestamp::formatPattern(now.addSecs(-120),
                                                           QStringLiteral("HH:mm:ss {relative}"),
                                                           ChatTimestamp::Mode::Clock, now);
        QVERIFY(mixed.startsWith(now.addSecs(-120).toLocalTime().toString(QStringLiteral("HH:mm:ss"))));
        QVERIFY(mixed.contains(QStringLiteral("2 minutes ago")));
        QCOMPARE(ChatTimestamp::formatPattern(now, QStringLiteral("HH:mm:ss"),
                                              ChatTimestamp::Mode::Relative, now),
                 now.toLocalTime().toString(QStringLiteral("HH:mm:ss")));
        QVERIFY(MamChatWidget::fullTimestamp(now).contains(now.toLocalTime().toString(QStringLiteral("HH:mm:ss"))));
    }

    void timestampUpdatesOnlyWhileVisibleAndOnlyAtBoundaries()
    {
        MamChatWidget list;
        auto *clock = list.findChild<QTimer *>(QStringLiteral("mamTimestampRefresh"));
        QVERIFY(clock);
        QVERIFY(clock->isSingleShot());
        QVERIFY(!clock->isActive());
        list.resize(460, 180);
        auto recent = message(QStringLiteral("recent"), QStringLiteral("Now"));
        recent.setDateTime(QDateTime::currentDateTime());
        list.appendMessage(recent);
        QVERIFY(!clock->isActive()); // Creation while hidden does no polling.
        list.show();
        QTRY_VERIFY(list.itemWidget(0));
        QTRY_VERIFY(clock->isActive());
        QVERIFY(clock->remainingTime() > 1000); // No more per-second wakeups.
        auto *row = list.itemWidget(0);
        auto *time = row->findChild<QLabel *>(QStringLiteral("mamTimestamp"));
        auto *body = row->findChild<ChatMessageText *>();
        QVERIFY(time && body);
        QCOMPARE(time->text(), QStringLiteral("just now"));
        QVERIFY(!time->toolTip().isEmpty());
        QVERIFY(row->toolTip().isEmpty());
        QVERIFY(body->toolTip().isEmpty());
        QVERIFY(body->viewport()->toolTip().isEmpty());
        list.hide();
        QVERIFY(!clock->isActive());
        list.show();
        QTRY_VERIFY(clock->isActive());
        NativeChatTheme classic = NativeChatThemes::instance()->theme(QStringLiteral("classic"));
        classic.avatarSize = 0;
        list.setTheme(classic);
        // Classic has absolute time, so no periodic relative-time polling.
        QTRY_VERIFY(!clock->isActive());
        list.setTimestampMode(ChatTimestamp::Mode::Clock);
        QVERIFY(!clock->isActive());
        // Switching back from a fixed theme restores relative refresh.
        list.setTimestampMode(ChatTimestamp::Mode::Relative);
        list.setTheme(NativeChatThemes::instance()->theme(QStringLiteral("modern")));
        QTRY_VERIFY(clock->isActive());
    }

    void avatarClickRequestsContactCard()
    {
        MamChatWidget list;
        list.resize(480, 200);
        list.setGroupChat(true);
        list.setHistoryLoading(true);
        QSignalSpy requested(&list, &MamChatWidget::avatarClicked);
        auto sender = message(QStringLiteral("avatar"), QStringLiteral("Hello"));
        sender.setNick(QStringLiteral("Alice"));
        list.appendMessage(sender);
        list.show();
        QTRY_VERIFY(list.itemWidget(0));
        auto *avatar = list.itemWidget(0)->findChild<QLabel *>(QStringLiteral("mamAvatar"));
        QVERIFY(avatar);
        QTest::mouseClick(avatar, Qt::LeftButton);
        QCOMPARE(requested.count(), 1);
        QCOMPARE(requested.at(0).at(0).toString(), QStringLiteral("Alice"));
        QCOMPARE(requested.at(0).at(1).toBool(), false);
        QCOMPARE(list.selectedMessageCount(), 0);
    }

    void localAvatarUsesStablePaletteAndAccountInitial()
    {
        MamChatWidget list;
        list.resize(480, 260);
        list.setHistoryLoading(true);
        QPalette colors = list.palette();
        colors.setColor(QPalette::Active, QPalette::Highlight, Qt::blue);
        colors.setColor(QPalette::Inactive, QPalette::Highlight, Qt::white);
        colors.setColor(QPalette::Disabled, QPalette::Highlight, Qt::white);
        colors.setColor(QPalette::Active, QPalette::HighlightedText, Qt::yellow);
        list.setPalette(colors);
        list.setAvatarResolver({}, [] { return QStringLiteral("Alice"); });
        auto local = message("local", "One", 0, true);
        local.setNick(QString());
        list.appendMessage(local);
        auto other = message("other", "Two", 1);
        other.setNick(QStringLiteral("Alice"));
        list.appendMessage(other);
        list.show();
        QTRY_VERIFY(list.itemWidget(0) && list.itemWidget(1));
        auto *mine = list.itemWidget(0)->findChild<QLabel *>("mamAvatar");
        auto *peer = list.itemWidget(1)->findChild<QLabel *>("mamAvatar");
        QVERIFY(mine && peer);
        const auto expected = peer->pixmap(Qt::ReturnByValue).toImage();
        QVERIFY(!expected.isNull());
        QCOMPARE(mine->pixmap(Qt::ReturnByValue).toImage(), expected);
        list.setEnabled(false);
        list.refreshAvatars();
        QCOMPARE(mine->pixmap(Qt::ReturnByValue).toImage(), expected);
        list.setAvatarResolver({}, [] { return QStringLiteral("Bob"); });
        QVERIFY(mine->pixmap(Qt::ReturnByValue).toImage() != expected);
        QCOMPARE(peer->pixmap(Qt::ReturnByValue).toImage(), expected);
    }

    void layoutsAvatarsAndThemeSwitch()
    {
        MamChatWidget list;
        QPalette light;
        light.setColor(QPalette::Base, Qt::white);
        light.setColor(QPalette::Text, QColor(24, 24, 24));
        list.setPalette(light);
        list.resize(640, 300);
        list.setHistoryLoading(true);
        QPixmap avatar(64, 64);
        avatar.fill(Qt::blue);
        list.setAvatarResolver([avatar](const MessageView &) { return avatar; });
        auto view = message(QStringLiteral("one"), QStringLiteral("A readable message with an avatar."));
        view.setNick(QStringLiteral("Alice <admin>"));
        view.setDateTime(QDateTime::currentDateTime().addSecs(-61));
        list.appendMessage(view);
        list.show();
        QTRY_VERIFY(list.itemWidget(0));
        auto *row = list.itemWidget(0);
        auto *author = row->findChild<QLabel *>(QStringLiteral("mamAuthor"));
        QVERIFY(author);
        QCOMPARE(author->textFormat(), Qt::PlainText);
        QCOMPARE(author->text(), view.nick());
        QVERIFY(author->font().bold());
        QCOMPARE(author->palette().color(author->foregroundRole()), light.color(QPalette::Text));
        auto *time = row->findChild<QLabel *>(QStringLiteral("mamTimestamp"));
        QCOMPARE(time->toolTip(), MamChatWidget::fullTimestamp(view.dateTime()));
        QVERIFY(row->findChild<QLabel *>(QStringLiteral("mamAvatar")));
        if (!qEnvironmentVariableIsEmpty("PSI_NATIVE_CHAT_SCREENSHOT"))
            list.grab().save(qEnvironmentVariable("PSI_NATIVE_CHAT_SCREENSHOT"));
        list.setMessageSelected(0, true);
        list.setTheme(NativeChatThemes::instance()->theme(QStringLiteral("classic")));
        QTRY_VERIFY(list.itemWidget(0));
        QTRY_VERIFY(!list.itemWidget(0)->findChild<QLabel *>(QStringLiteral("mamAvatar")));
        QCOMPARE(list.selectedMessageCount(), 1);
        QCOMPARE(list.messageCount(), 1);
        list.setTheme(NativeChatThemes::instance()->theme(QStringLiteral("modern")));
        QTRY_VERIFY(list.itemWidget(0)->findChild<QLabel *>(QStringLiteral("mamAvatar")));
    }

    void clockRefreshKeepsMaterializedRow()
    {
        MamChatWidget list;
        list.resize(500, 220);
        list.setHistoryLoading(true);
        auto view = message(QStringLiteral("clock"), QStringLiteral("Time refresh"));
        // Near the first minute boundary: old 1-second polling is unnecessary,
        // but a single-shot wakeup must still update the existing row.
        view.setDateTime(QDateTime::currentDateTime().addMSecs(-58000));
        list.appendMessage(view);
        list.show();
        QTRY_VERIFY(list.itemWidget(0));
        QWidget *row = list.itemWidget(0);
        auto *time = row->findChild<QLabel *>(QStringLiteral("mamTimestamp"));
        QVERIFY(time);
        QCOMPARE(time->text(), QStringLiteral("just now"));
        QTRY_COMPARE_WITH_TIMEOUT(time->text(), QStringLiteral("1 minute ago"), 6000);
        QCOMPARE(list.itemWidget(0), row);
    }

    void roomOverlapRequiresSameSender()
    {
        MamChatWidget list;
        list.setGroupChat(true);
        auto alice = message(QStringLiteral("shared-id"), QStringLiteral("hello"));
        alice.setNick(QStringLiteral("Alice"));
        auto bob = alice;
        bob.setNick(QStringLiteral("Bob"));
        list.appendMessage(alice);
        QCOMPARE(list.prependArchivePage({qMakePair(QStringLiteral("bob-uid"), bob)}), 1);
        QCOMPARE(list.messageCount(), 2);
        QCOMPARE(list.prependArchivePage({qMakePair(QStringLiteral("alice-uid"), alice)}), 0);
        QCOMPARE(list.messageCount(), 2);
    }

    void encryptionLockShowsHowTheMessageTravelled()
    {
        MamChatWidget chat;
        chat.resize(560, 320);
        chat.setHistoryLoading(true);

        // A received encrypted message knows its state immediately.
        auto incoming = message("in-1", "secret");
        incoming.setEncrypted(true, "OMEMO");
        chat.appendMessage(incoming);
        // A freshly sent message: unknown until its encryption job finishes.
        chat.appendMessage(message("out-1", "pending", 1, true));
        // The plaintext outcome can arrive before the local row exists.
        MessageView plain(MessageView::MessageSecurity);
        plain.setMessageId("out-2");
        plain.setEncrypted(false);
        chat.appendMessage(plain);
        QCOMPARE(chat.messageCount(), 2); // A security event never creates a row.
        auto sent = message("out-2", "plain", 2, true);
        sent.setEdited();
        chat.appendMessage(sent);
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0) && chat.itemWidget(1) && chat.itemWidget(2));

        auto *closed = chat.itemWidget(0)->findChild<QLabel *>("mamEncryptionIndicator");
        QVERIFY(closed);
        QVERIFY(closed->property("encrypted").toBool());
        QCOMPARE(closed->toolTip(), QString("Encrypted with OMEMO"));
        QVERIFY(!chat.itemWidget(1)->findChild<QLabel *>("mamEncryptionIndicator"));

        MessageView secured(MessageView::MessageSecurity);
        secured.setMessageId("out-1");
        secured.setEncrypted(true, "urn:monocles:omemo-pq:1");
        chat.appendMessage(secured);
        QTRY_VERIFY(chat.itemWidget(1) && chat.itemWidget(1)->findChild<QLabel *>("mamEncryptionIndicator"));
        QVERIFY(chat.itemWidget(1)->findChild<QLabel *>("mamEncryptionIndicator")->property("encrypted").toBool());

        auto *pq = chat.itemWidget(1)->findChild<QLabel *>("mamEncryptionIndicator");
        QCOMPARE(pq->toolTip(), QString("Encrypted with PQ-OMEMO"));
        QCOMPARE(pq->accessibleName(), pq->toolTip());

        auto *open = chat.itemWidget(2)->findChild<QLabel *>("mamEncryptionIndicator");
        QVERIFY(open);
        QVERIFY(!open->property("encrypted").toBool());
        QCOMPARE(open->toolTip(), QString("Not encrypted"));

        // Order: time, (checks), lock, pencil; the lock matches the pencil's
        // size and vertical position.
        MessageView delivered(MessageView::DeliveryReceipt);
        delivered.setMessageId("out-2");
        chat.appendMessage(delivered);
        QTRY_VERIFY(chat.itemWidget(2) && chat.itemWidget(2)->findChild<QLabel *>("mamDeliveryIndicator"));
        auto *row    = chat.itemWidget(2);
        auto *checks = row->findChild<QLabel *>("mamDeliveryIndicator");
        auto *lock   = row->findChild<QLabel *>("mamEncryptionIndicator");
        auto *pencil = row->findChild<QLabel *>("mamEditedIndicator");
        QVERIFY(checks && lock && pencil);
        QVERIFY(checks->geometry().right() < lock->geometry().left());
        QVERIFY(lock->geometry().right() < pencil->geometry().left());
        QCOMPARE(lock->size(), pencil->size());
        QCOMPARE(lock->geometry().top(), pencil->geometry().top());
        QCOMPARE(lock->pixmap(Qt::ReturnByValue).size(), pencil->pixmap(Qt::ReturnByValue).size());
    }

    void nativeRowsAndCorrections()
    {
        MamChatWidget list;
        list.resize(400, 250);
        list.setHistoryLoading(true);
        list.show();
        auto first = message(QStringLiteral("m1"), QStringLiteral("first body"));
        list.appendMessage(first);
        QTRY_VERIFY(list.itemWidget(0) != nullptr);
        QWidget *row = list.itemWidget(0);
        auto labels = row->findChildren<QLabel *>();
        QCOMPARE(labels.size(), 4); // Author, timestamp, avatar and date divider.
        QVERIFY(row->findChild<QLabel *>(QStringLiteral("mamDateSeparator")));
        QCOMPARE(row->findChild<ChatMessageText *>()->toPlainText(), QStringLiteral("first body"));

        auto changed = message(QStringLiteral("m2"), QStringLiteral("edited body"), 2);
        changed.setReplaceId(QStringLiteral("m1"));
        list.appendMessage(changed);
        QCOMPARE(list.messageCount(), 1);
        QTRY_VERIFY(list.itemWidget(0) != nullptr);
        QTRY_COMPARE(list.itemWidget(0)->findChild<ChatMessageText *>()->toPlainText(),
                     QStringLiteral("edited body"));
        auto *pencil = list.itemWidget(0)->findChild<QLabel *>(QStringLiteral("mamEditedIndicator"));
        QVERIFY(pencil);
        QCOMPARE(pencil->toolTip(), QStringLiteral("The message was corrected"));
        // The standalone iconset stub returns magenta for Psi assets.
        // No custom resolver is required by the production widget.
        const QPixmap actual = pencil->pixmap(Qt::ReturnByValue);
        QVERIFY(!actual.isNull());
        QCOMPARE(actual.toImage().pixelColor(0, 0), QColor(245, 10, 220));
        auto *timestamp = list.itemWidget(0)->findChild<QLabel *>(QStringLiteral("mamTimestamp"));
        QVERIFY(timestamp);
        QVERIFY(pencil->mapTo(list.itemWidget(0), QPoint()).x()
                > timestamp->mapTo(list.itemWidget(0), QPoint()).x() + timestamp->width());
        // The pencil is drawn at the timestamp font size (unscaled when
        // within a pixel of the 16 px icon) and centred on the check band:
        // the baseline up to midway between the x-height and cap height.
        // Psi's timestamp font is the chat font minus 1pt (or 1px for pixel
        // fonts). Point-to-pixel conversion depends on the environment, so
        // the near-native cases use pixel fonts.
        const auto pencilPlacement = [&list](const QFont &chatFont, int expectedSize) {
            list.setFont(chatFont);
            const auto timestampFontApplied = [&list, chatFont] {
                auto *row = list.itemWidget(0);
                auto *t   = row ? row->findChild<QLabel *>(QStringLiteral("mamTimestamp")) : nullptr;
                if (!t)
                    return false;
                return chatFont.pixelSize() > 0 ? t->font().pixelSize() == chatFont.pixelSize() - 1
                                                : qAbs(t->font().pointSizeF() - (chatFont.pointSizeF() - 1.0)) < 0.01;
            };
            if (!QTest::qWaitFor(timestampFontApplied) || !timestampFontApplied())
                return false;
            auto *row  = list.itemWidget(0);
            auto *time = row->findChild<QLabel *>(QStringLiteral("mamTimestamp"));
            auto *mark = row->findChild<QLabel *>(QStringLiteral("mamEditedIndicator"));
            if (!mark)
                return false;
            const int size = expectedSize > 0 ? expectedSize : QFontInfo(time->font()).pixelSize();
            if (qAbs(size - 16) <= 1 && expectedSize <= 0)
                return true; // Covered by the explicit unscaled case.
            time->setText(QStringLiteral("xxxx"));
            auto *group = time->parentWidget();
            // Let the recreated row lay out top-down for the new font before
            // measuring; activating only the group keeps its stale size.
            QTest::qWait(50);
            if (row->layout())
                row->layout()->activate();
            QCoreApplication::processEvents();
            const QImage image = group->grab().toImage().convertToFormat(QImage::Format_ARGB32);
            const qreal  ratio = image.devicePixelRatio();
            const QRect  rect  = mark->geometry();
            int          top = -1, bottom = -1;
            for (int y = 0; y < image.height(); ++y)
                for (int x = qRound(rect.left() * ratio); x <= qRound(rect.right() * ratio) && x < image.width(); ++x) {
                    const QColor c = image.pixelColor(x, y);
                    if (c.red() > 180 && c.green() < 90 && c.blue() > 160) { // stub icon is magenta
                        if (top < 0)
                            top = y;
                        bottom = y;
                        break;
                    }
                }
            const QFontMetricsF metrics(time->font());
            const qreal baseline = time->mapTo(group, QPoint()).y() * ratio
                + ((time->contentsRect().height() - (metrics.ascent() + metrics.descent())) / 2.0 + metrics.ascent()
                   + time->contentsRect().top())
                    * ratio;
            const qreal bandCentre = baseline - (metrics.xHeight() + metrics.capHeight()) / 4.0 * ratio;
            const int   height     = bottom - top + 1;
            const qreal centre     = (top + bottom + 1) / 2.0;
            if (top < 0 || qAbs(height - qRound(size * ratio)) > 1 || qAbs(centre - bandCentre) > 1.0) {
                qWarning() << chatFont << "pencil rows" << top << bottom << "expected size" << size << "centre"
                           << centre << "band centre" << bandCentre;
                return false;
            }
            return true;
        };
        const auto pixels = [&list](int px) {
            QFont f = list.font();
            f.setPixelSize(px);
            return f;
        };
        const auto points = [&list](qreal pt) {
            QFont f = list.font();
            f.setPointSizeF(pt);
            return f;
        };
        // Timestamp fonts of 16 and 17 px keep the icon's own 16 px.
        QVERIFY2(pencilPlacement(pixels(17), 16), "Edit pencil near its native size was resized");
        QVERIFY2(pencilPlacement(pixels(18), 16), "Edit pencil near its native size was resized");
        QVERIFY2(pencilPlacement(pixels(23), 22), "Edit pencil is not font-sized and centred on the checks");
        QVERIFY2(pencilPlacement(points(20.0), 0), "Edit pencil is not font-sized and centred on the checks");
        NativeChatTheme classic = NativeChatThemes::instance()->theme(QStringLiteral("classic"));
        classic.avatarSize = 0;
        list.setTheme(classic);
        QTRY_VERIFY(list.itemWidget(0)->findChild<QLabel *>(QStringLiteral("mamEditedIndicator")));
    }

    void scrollOnSend_data()
    {
        QTest::addColumn<bool>("room");
        QTest::newRow("direct") << false;
        QTest::newRow("room") << true;
    }

    void scrollOnSend()
    {
        QFETCH(bool, room);
        MamChatWidget chat;
        chat.setGroupChat(room);
        chat.resize(400, 220);
        chat.setHistoryLoading(true);
        for (int i = 0; i < 44; ++i)
            chat.appendMessage(message(QString::number(i), QStringLiteral("Earlier message"), i));
        chat.show();
        QTRY_VERIFY(chat.verticalScrollBar()->maximum() > 0);
        chat.verticalScrollBar()->triggerAction(QAbstractSlider::SliderToMinimum);
        QTRY_VERIFY(!chat.isAtEnd());

        auto first = message(QStringLiteral("first"), QStringLiteral("Sent"), 99, true);
        if (room)
            first.setMucAuthor(QStringLiteral("o:me"));
        chat.appendMessage(first);
        chat.appendMessage(first); // The echo takes the merge path.
        QCoreApplication::processEvents();
        QCOMPARE(chat.messageCount(), 45);
        QCOMPARE(chat.verticalScrollBar()->value(), 0);
        QVERIFY(!chat.isAtEnd());

        chat.setScrollOnSend(true);
        auto outgoing = message(QStringLiteral("my-new"), QStringLiteral("Sent again"), 100, true);
        outgoing.setMucAuthor(first.mucAuthor());
        chat.appendMessage(outgoing);
        QTRY_VERIFY(chat.isAtEnd());
        QCOMPARE(chat.messageCount(), 46);

        chat.scrollToIndex(0, Mattermost::LongListWidget::Alignment::Top);
        QTRY_VERIFY(!chat.isAtEnd());
        auto corrected = message(QStringLiteral("my-edit"), QStringLiteral("Edited"), 101, true);
        corrected.setMucAuthor(outgoing.mucAuthor());
        corrected.setReplaceId(outgoing.messageId());
        chat.appendMessage(corrected);
        QVERIFY(!chat.isAtEnd());
        QCOMPARE(chat.messageCount(), 46);

        chat.setScrollOnSend(false);
        chat.scrollToEnd();
        QTRY_VERIFY(chat.isAtEnd());
        chat.appendMessage(message(QStringLiteral("at-end"), QStringLiteral("At the bottom"), 102, true));
        QTRY_VERIFY(chat.isAtEnd());
    }

    void archivedCorrectionChainMergesInBothLoadOrders()
    {
        auto scenario = [this](bool archiveFirst) {
            MamChatWidget list;
            list.resize(510, 280);
            list.setHistoryLoading(true);
            list.show();
            auto original = message(QStringLiteral("a476b502-original"), QStringLiteral("6"), 1);
            auto edit7 = message(QStringLiteral("a476b502-edit7"), QStringLiteral("7"), 2);
            edit7.setReplaceId(original.messageId());
            auto edit8 = message(QStringLiteral("3f59b103-edit8"), QStringLiteral("8"), 3);
            edit8.setReplaceId(edit7.messageId());
            edit8.setNick(QStringLiteral("rion"));
            auto archived8 = edit8;
            archived8.setNick(QStringLiteral("rion@jabber.ru")); // A different display name is not a different peer.
            auto archived7 = edit7;
            archived7.setNick(QStringLiteral("rion@jabber.ru"));
            auto archived6 = original;
            archived6.setNick(QStringLiteral("rion@jabber.ru"));
            QList<QPair<QString, MessageView>> page {
                {QStringLiteral("mam-6"), archived6},
                {QStringLiteral("mam-7"), archived7},
                {QStringLiteral("mam-8"), archived8}
            };

            if (archiveFirst) {
                QCOMPARE(list.prependArchivePage(page), 1);
                list.appendMessage(edit8);
            } else {
                list.appendMessage(edit8);
                QCOMPARE(list.prependArchivePage(page), 0);
            }
            QCOMPARE(list.messageCount(), 1);
            QTRY_VERIFY(list.itemWidget(0));
            QCOMPARE(list.itemWidget(0)->findChild<ChatMessageText *>()->toPlainText(),
                     QStringLiteral("8"));
            QVERIFY(list.itemWidget(0)->findChild<QLabel *>(QStringLiteral("mamEditedIndicator")));
            QCOMPARE(list.prependArchivePage(page), 0);
            list.appendMessage(edit8);
            QCOMPARE(list.messageCount(), 1);
        };
        scenario(false);
        scenario(true);
    }

    void archiveCorrectionCanFindEarlierRevisionAcrossPages()
    {
        MamChatWidget list;
        list.resize(420, 260);
        list.setHistoryLoading(true);
        auto original = message(QStringLiteral("id-6"), QStringLiteral("6"), 0);
        auto edited = message(QStringLiteral("id-7"), QStringLiteral("7"), 10);
        edited.setReplaceId(original.messageId());
        list.prependArchivePage({{QStringLiteral("uid-7"), edited}});
        QCOMPARE(list.messageCount(), 1);
        QCOMPARE(list.prependArchivePage({{QStringLiteral("uid-6"), original}}), 0);
        QCOMPARE(list.messageCount(), 1);
        list.show();
        QTRY_VERIFY(list.itemWidget(0));
        QTRY_COMPARE(list.itemWidget(0)->findChild<ChatMessageText *>()->toPlainText(),
                     QStringLiteral("7"));
    }

    void intermediateEditUnifiesPreviouslySeparateEDBAndLiveRows_data()
    {
        QTest::addColumn<bool>("retracted");
        QTest::newRow("ordinary") << false;
        QTest::newRow("stored-retraction") << true;
    }
    void intermediateEditUnifiesPreviouslySeparateEDBAndLiveRows()
    {
        QFETCH(bool, retracted);
        MamChatWidget list;
        list.resize(480, 260);
        list.setHistoryLoading(true);
        list.show();
        auto original = message(QStringLiteral("id-6"), QStringLiteral("6"), 1);
        original.setHistoryId(42);
        if (retracted)
            original.setMessageState(MessageState::Retracted);
        list.appendMessage(original); // Local EDB supplied the older version.
        auto edit8 = message(QStringLiteral("id-8"), QStringLiteral("8"), 3);
        edit8.setReplaceId(QStringLiteral("id-7"));
        list.appendMessage(edit8); // Middle revision is not loaded yet.
        QCOMPARE(list.messageCount(), 2);
        auto archive6 = original;
        archive6.setHistoryId(0);
        auto edit7 = message(QStringLiteral("id-7"), QStringLiteral("7"), 2);
        edit7.setReplaceId(original.messageId());
        QCOMPARE(list.prependArchivePage({
                     {QStringLiteral("mam-6"), archive6},
                     {QStringLiteral("mam-7"), edit7},
                     {QStringLiteral("mam-8"), edit8}}), 0);
        QCOMPARE(list.messageCount(), 1);
        QTRY_VERIFY(list.itemWidget(0));
        QCOMPARE(list.itemWidget(0)->findChild<ChatMessageText *>()->toPlainText(),
                 retracted ? QStringLiteral("Message retracted") : QStringLiteral("8"));
        QCOMPARE(list.itemWidget(0)->property("_psiMamRowKey").toString(),
                 QStringLiteral("edb:42"));
        QVERIFY(list.itemWidget(0)->findChild<QLabel *>(QStringLiteral("mamEditedIndicator")));
    }

    void correctionCannotCrossMucSenderOrDirection()
    {
        MamChatWidget list;
        list.setGroupChat(true);
        auto alice = message(QStringLiteral("base"), QStringLiteral("Alice"), 0);
        alice.setNick(QStringLiteral("Alice"));
        alice.setMucAuthor("o:alice");
        list.appendMessage(alice);
        auto bob = message(QStringLiteral("corrected"), QStringLiteral("Bob"), 2);
        bob.setNick(QStringLiteral("Bob"));
        bob.setMucAuthor(alice.mucAuthor());
        bob.setReplaceId(QStringLiteral("base"));
        list.appendMessage(bob);
        QCOMPARE(list.messageCount(), 2);
        auto outgoing = message(QStringLiteral("another"), QStringLiteral("Outgoing"), 3, true);
        outgoing.setNick(QStringLiteral("Alice"));
        outgoing.setMucAuthor(alice.mucAuthor());
        outgoing.setReplaceId(QStringLiteral("base"));
        list.appendMessage(outgoing);
        QCOMPARE(list.messageCount(), 3);
    }

    void mucCorrectionsRequireTheOriginalAuthor_data()
    {
        QTest::addColumn<QString>("originalAuthor");
        QTest::addColumn<QString>("editor");
        QTest::addColumn<bool>("accepted");
        QTest::newRow("same occupant") << QString("o:alice") << QString("o:alice") << true;
        QTest::newRow("reused nickname") << QString("o:alice") << QString("o:bob") << false;
        QTest::newRow("missing editor") << QString("o:alice") << QString() << false;
        QTest::newRow("missing original") << QString() << QString("o:alice") << false;
        QTest::newRow("unverified") << QString() << QString() << false;
        QTest::newRow("same visit") << QString("s:one") << QString("s:one") << true;
        QTest::newRow("new visit") << QString("s:one") << QString("s:two") << false;
    }

    void mucCorrectionsRequireTheOriginalAuthor()
    {
        QFETCH(QString, originalAuthor);
        QFETCH(QString, editor);
        QFETCH(bool, accepted);
        auto original = message("original", "first");
        original.setUserId("room@example.org/Peer");
        original.setMucAuthor(originalAuthor);
        original.setArchiveId("room-first");
        auto edit = message("edit", "second", 1);
        edit.setUserId(original.userId());
        edit.setMucAuthor(editor);
        edit.setReplaceId(original.messageId());
        edit.setArchiveId("room-second");
        for (bool reverse : { false, true }) {
            MamChatWidget room;
            room.setHistoryLoading(true);
            room.setGroupChat(true);
            if (reverse) {
                room.appendMessage(edit);
                room.prependArchivePage({ { original.archiveId(), original } });
            } else {
                room.appendMessage(original);
                room.appendMessage(edit);
            }
            const auto &rows = room.historySource().rows();
            QCOMPARE(room.messageCount(), accepted ? 1 : 2);
            QCOMPARE(rows.first().message.text(), accepted ? QString("second") : QString("first"));
            QCOMPARE(rows.first().message.mucAuthor(), originalAuthor);
            QCOMPARE(rows.first().message.isEdited(), accepted);
            // Page reconciliation also runs a separate revision coalescing pass.
            room.prependArchivePage({ { original.archiveId(), original }, { edit.archiveId(), edit } });
            QCOMPARE(room.messageCount(), accepted ? 1 : 2);
            if (!accepted) {
                QCOMPARE(rows.last().message.text(), QString("second"));
                QVERIFY(!rows.last().message.isEdited());
                // A cached projection for an already known row still needs authorization.
                room.prependArchivePage({ { original.archiveId(), edit } });
                QCOMPARE(rows.first().message.text(), QString("first"));
                QVERIFY(!rows.first().message.isEdited());
            }
        }
    }

    void mucRetractionRejectsANewOccupantEvenBeforeTheOriginalArrives()
    {
        auto original = message("client-id", "visible");
        original.setUserId("room@example.org/Peer");
        original.setMucAuthor("o:alice");
        original.setRoomStanzaId("room-id");
        original.setRetractionTargetId("room-id");
        MessageView event(MessageView::MessageRetraction);
        event.setNick(original.nick());
        event.setUserId(original.userId());
        event.setRetractionId(original.roomStanzaId());
        for (bool reverse : { false, true }) {
            MamChatWidget room;
            room.resize(420, 250);
            room.setGroupChat(true);
            room.setHistoryLoading(true);
            if (!reverse)
                room.appendMessage(original);
            event.setMucAuthor("o:bob");
            room.appendMessage(event);
            event.setMucAuthor({});
            room.prependArchivePage({ { QString("event"), event } });
            if (reverse)
                room.prependArchivePage({ { QString("room-id"), original } });
            room.show();
            QTRY_VERIFY(room.itemWidget(0));
            QCOMPARE(room.itemWidget(0)->findChild<ChatMessageText *>()->toPlainText(), QString("visible"));
            // The rejected request must not mask a later valid one under the same nickname.
            event.setMucAuthor(original.mucAuthor());
            room.appendMessage(event);
            QTRY_COMPARE(room.itemWidget(0)->findChild<ChatMessageText *>()->toPlainText(), QString("Message retracted"));
            QCOMPARE(room.messageCount(), 1);
        }
    }

    void mucJoinHistoryIncludesLastSecond()
    {
        const auto last = QDateTime::fromString(QStringLiteral("2026-12-24T13:02:03.750+03:00"), Qt::ISODateWithMs);
        const auto now = last.addSecs(10);
        const auto since = MucJoinHistory::irisSince(last, now);
        // Iris adds one second and drops fractional seconds on the wire.
        QCOMPARE(since.addSecs(1).toString(Qt::ISODate), QStringLiteral("2026-12-24T10:02:03Z"));
        QVERIFY(!MucJoinHistory::irisSince({}, now).isValid());
        QVERIFY(!MucJoinHistory::irisSince(now.addSecs(1), now).isValid());
    }

    void mucJoinHistoryMatchesLocalRoomStanza_data()
    {
        QTest::addColumn<bool>("local");
        QTest::addColumn<bool>("historyFirst");
        QTest::addColumn<QString>("clientId");
        for (bool local : { false, true }) {
            for (bool historyFirst : { false, true }) {
                for (bool withId : { false, true }) {
                    const auto name = QString("%1-%2-%3").arg(local ? "self" : "peer",
                        historyFirst ? "sql-first" : "join-first", withId ? "client-id" : "no-client-id");
                    QTest::newRow(qPrintable(name)) << local << historyFirst << (withId ? QString("client") : QString());
                }
            }
        }
    }

    void mucJoinHistoryMatchesLocalRoomStanza()
    {
        QFETCH(bool, local);
        QFETCH(bool, historyFirst);
        QFETCH(QString, clientId);
        MamChatWidget room;
        room.setGroupChat(true);
        room.setHistoryLoading(true);
        auto stored = message(clientId, "same delivery", 2, local);
        stored.setSpooled(true);
        stored.setHistoryId(17);
        stored.setRoomStanzaId("room-id");
        stored.setMucAuthor("o:alice");
        // The local delivery has a room stanza ID but no MAM mapping yet.
        auto join = message(clientId, "same delivery", 1, local);
        join.setSpooled(true);
        join.setRoomStanzaId("room-id");
        join.setArchiveId("room-id");
        if (historyFirst)
            room.prependArchivePage({ { QString(), stored } });
        room.appendMessage(join);
        if (!historyFirst)
            room.prependArchivePage({ { QString(), stored } });
        QCOMPARE(room.messageCount(), 1);
        const auto &row = room.historySource().rows().first();
        QCOMPARE(row.message.mucAuthor(), QString("o:alice"));
        QCOMPARE(row.message.isLocal(), local);
        QVERIFY(!row.message.isEdited());
        room.prependArchivePage({ { QString(), stored } });
        QCOMPARE(room.messageCount(), 1);
    }

    void legacyMucJoinHistory_data()
    {
        QTest::addColumn<bool>("local");
        QTest::addColumn<bool>("historyFirst");
        QTest::newRow("self-sql-first") << true << true;
        QTest::newRow("self-join-first") << true << false;
        QTest::newRow("peer-sql-first") << false << true;
        QTest::newRow("peer-join-first") << false << false;
    }

    void legacyMucJoinHistory()
    {
        QFETCH(bool, local);
        QFETCH(bool, historyFirst);
        MamChatWidget room;
        room.setGroupChat(true);
        auto stored = message("client", "again", 1, local);
        stored.setUserId("room@example.org/" + stored.nick());
        stored.setSpooled(true);
        stored.setHistoryId(17);
        stored.setMucAuthor("v:previous-visit");
        // The delayed copy cannot be bound to the current visit. A previous
        // replay may itself already have been committed to the local DB.
        auto join = stored;
        join.setHistoryId(0);
        join.setMucAuthor({});
        join.setDateTime(stored.dateTime().addMSecs(local ? -850 : 0));
        if (historyFirst)
            room.prependArchivePage({ { {}, stored } });
        room.appendMessage(join);
        if (!historyFirst)
            room.prependArchivePage({ { {}, stored } });
        QCOMPARE(room.messageCount(), 1);
        QCOMPARE(room.historySource().rows().first().message.mucAuthor(), stored.mucAuthor());
        join.setHistoryId(18);
        room.prependArchivePage({ { {}, join } });
        QCOMPARE(room.messageCount(), 1);

        auto next = join;
        next.setHistoryId(0);
        next.setMessageId("another-client-id");
        room.appendMessage(next);
        QCOMPARE(room.messageCount(), 2);
        next.setMessageId("client");
        next.setMucAuthor("v:another-visit");
        room.appendMessage(next);
        QCOMPARE(room.messageCount(), 3);
    }

    void legacyMucRejoinOnlyMatchesDelayedCopies()
    {
        MamChatWidget room;
        room.setGroupChat(true);
        auto live = message("client", "again", 1, true);
        live.setUserId("room@example.org/Me");
        live.setMucAuthor("s:visit");
        room.appendMessage(live);
        auto replay = live;
        replay.setMucAuthor({});
        replay.setSpooled(true);
        room.appendMessage(replay);
        QCOMPARE(room.messageCount(), 1);
        replay.setDateTime(live.dateTime().addSecs(30));
        room.appendMessage(replay);
        QCOMPARE(room.messageCount(), 2);
        replay.setMessageId("edit");
        replay.setReplaceId("client");
        replay.setPlainText("unverified edit");
        room.appendMessage(replay);
        QCOMPARE(room.messageCount(), 3);
        QCOMPARE(room.historySource().rows().first().message.text(), QString("again"));
    }

    void mucJoinHistoryDoesNotMergeSeparateDeliveries()
    {
        MamChatWidget room;
        room.setGroupChat(true);
        room.setHistoryLoading(true);
        auto stored = message("client", "again");
        stored.setSpooled(true);
        stored.setHistoryId(17);
        stored.setRoomStanzaId("first");
        stored.setMucAuthor("o:alice");
        room.prependArchivePage({ { QString(), stored } });
        auto join = stored;
        join.setHistoryId(0);
        join.setRoomStanzaId("second");
        join.setArchiveId("second");
        room.appendMessage(join);
        QCOMPARE(room.messageCount(), 2);
        join.setRoomStanzaId("first");
        join.setArchiveId("first");
        join.setMucAuthor("o:bob");
        room.appendMessage(join);
        QCOMPARE(room.messageCount(), 3);
    }

    void mucArchiveVerifiesJoinHistory_data()
    {
        QTest::addColumn<bool>("resolved");
        QTest::addColumn<bool>("sameAuthor");
        QTest::newRow("successive-pages") << false << true;
        QTest::newRow("different-occupants") << false << false;
        QTest::newRow("stored-revision") << true << true;
        QTest::newRow("unrelated-stored-messages") << true << false;
    }

    void mucArchiveVerifiesJoinHistory()
    {
        QFETCH(bool, resolved);
        QFETCH(bool, sameAuthor);
        MamChatWidget room;
        room.setGroupChat(true);
        room.setHistoryLoading(true);
        auto original = message("original", "first");
        original.setArchiveId("room-first");
        auto edit = message("edit", "second", 1);
        edit.setReplaceId(original.messageId());
        edit.setArchiveId("room-second");
        if (resolved) {
            original.setHistoryId(11);
            edit.setHistoryId(12);
        }
        room.appendMessage(original);
        room.appendMessage(edit);
        const auto &rows = room.historySource().rows();
        QCOMPARE(room.messageCount(), 2);
        QVERIFY(!rows.last().message.isEdited());
        original.setMucAuthor("o:alice");
        edit.setMucAuthor(sameAuthor ? "o:alice" : "o:bob");
        if (resolved && sameAuthor) {
            // SQLite returns the latest revision for each UID of the chain.
            edit.setHistoryId(11);
            edit.setRevisionEventId(12);
            edit.setMessageState(MessageState::Edited);
            original = edit;
            original.setArchiveId("room-first");
        }
        room.prependArchivePage({ { edit.archiveId(), edit } });
        QCOMPARE(room.messageCount(), 2);
        room.prependArchivePage({ { original.archiveId(), original } });
        QCOMPARE(room.messageCount(), sameAuthor ? 1 : 2);
        QCOMPARE(rows.first().message.text(), sameAuthor ? QString("second") : QString("first"));
        QCOMPARE(rows.first().message.mucAuthor(), QString("o:alice"));
        QCOMPARE(rows.first().message.isEdited(), sameAuthor);
    }

    void mucArchiveCanVerifyAnIdenticalDeliveryAndModerateIt()
    {
        MamChatWidget room;
        room.resize(420, 250);
        room.setGroupChat(true);
        room.setHistoryLoading(true);
        auto original = message("client-id", "visible");
        original.setRoomStanzaId("room-id");
        original.setArchiveId("room-id");
        room.appendMessage(original);
        auto archived = original;
        archived.setMucAuthor("o:alice");
        room.prependArchivePage({ { archived.archiveId(), archived } });
        QCOMPARE(room.messageCount(), 1);
        QCOMPARE(room.historySource().rows().first().message.mucAuthor(), archived.mucAuthor());
        auto tombstone = original;
        tombstone.setPlainText({});
        tombstone.setMessageState(MessageState::Retracted);
        room.prependArchivePage({ { tombstone.archiveId(), tombstone } });
        room.show();
        QTRY_VERIFY(room.itemWidget(0));
        QCOMPARE(room.itemWidget(0)->findChild<ChatMessageText *>()->toPlainText(), QString("visible"));
        tombstone.setModeratedRetraction();
        room.prependArchivePage({ { tombstone.archiveId(), tombstone } });
        QTRY_COMPARE(room.itemWidget(0)->findChild<ChatMessageText *>()->toPlainText(), QString("Message retracted"));
        QCOMPARE(room.messageCount(), 1);
    }

    void liveArchiveOverlap()
    {
        MamChatWidget list;
        list.resize(400, 260);
        list.setHistoryLoading(true);
        list.show();
        auto live = message(QStringLiteral("live-1"), QStringLiteral("same body"), 5, true);
        list.appendMessage(live);
        QCOMPARE(list.messageCount(), 1);
        const auto archive = message(QStringLiteral("live-1"),
                                     QStringLiteral("same body"), 7, true);
        QList<QPair<QString, MessageView>> page;
        page.append(qMakePair(QStringLiteral("archive-uid-1"), archive));
        QCOMPARE(list.prependArchivePage(page), 0);
        QCOMPARE(list.messageCount(), 1);
        QCOMPARE(list.prependArchivePage(page), 0);
        QCOMPARE(list.messageCount(), 1);
        // A repeated live echo after MAM adoption must not duplicate the row.
        list.appendMessage(live);
        QCOMPARE(list.messageCount(), 1);

        auto unrelated = message(QStringLiteral("live-1"),
                                 QStringLiteral("same body"), 7, false);
        QCOMPARE(list.prependArchivePage({qMakePair(QStringLiteral("archive-uid-2"), unrelated)}), 1);
        QCOMPARE(list.messageCount(), 2);
    }

    void pagesMaterializeRealWidgetsWithoutAllRows()
    {
        MamChatWidget list;
        list.resize(420, 280);
        list.setHistoryLoading(true);
        list.show();
        for (int i = 0; i != 250; ++i)
            list.appendMessage(message(QStringLiteral("id-%1").arg(i),
                                       QStringLiteral("body-%1").arg(i), i));
        list.scrollToIndex(120, Mattermost::LongListWidget::Alignment::Center);
        QTRY_VERIFY(list.itemWidget(120) != nullptr);
        QVERIFY(list.materializedCount() <= list.materializationLimit());
        QCOMPARE(list.messageCount(), 250);

        QList<QPair<QString, MessageView>> older;
        for (int i = 0; i != 40; ++i)
            older.append(qMakePair(QStringLiteral("uid-%1").arg(i),
                                  message(QStringLiteral("old-%1").arg(i),
                                          QStringLiteral("earlier-%1").arg(i), -100 + i)));
        QCOMPARE(list.prependArchivePage(older), 40);
        QCOMPARE(list.messageCount(), 290);
        QTRY_VERIFY(list.itemWidget(160) != nullptr);
        QCOMPARE(list.materializedCount() <= list.materializationLimit(), true);
    }

    void copySelectionAcrossUnmaterializedRows()
    {
        MamChatWidget list;
        list.resize(440, 260);
        list.setHistoryLoading(true);
        list.show();
        for (int i = 0; i != 240; ++i)
            list.appendMessage(message(QStringLiteral("id-%1").arg(i),
                                       QStringLiteral("body-%1").arg(i), i));
        list.selectMessageRange(12, 10); // Reversed drag also selects chronological order.
        QCOMPARE(list.selectedMessageCount(), 3);
        list.scrollToIndex(200, Mattermost::LongListWidget::Alignment::Center);
        QTRY_VERIFY(list.itemWidget(200) != nullptr);
        QVERIFY(list.itemWidget(11) == nullptr); // The source, not widgets, owns selection.
        list.scrollToIndex(11, Mattermost::LongListWidget::Alignment::Center);
        QTRY_VERIFY(list.itemWidget(11));
        auto *restored = list.itemWidget(11)->findChild<QCheckBox *>();
        QVERIFY(restored && restored->isVisible() && restored->isChecked());
        list.copySelectedMessages();
        const QString clipboard = QApplication::clipboard()->text();
        QVERIFY(clipboard.contains(QStringLiteral("body-10")));
        QVERIFY(clipboard.contains(QStringLiteral("body-11")));
        QVERIFY(clipboard.contains(QStringLiteral("body-12")));
        QVERIFY(clipboard.indexOf(QStringLiteral("body-10"))
                < clipboard.indexOf(QStringLiteral("body-11")));
        QVERIFY(clipboard.indexOf(QStringLiteral("body-11"))
                < clipboard.indexOf(QStringLiteral("body-12")));
        QVERIFY(!clipboard.contains(QStringLiteral("body-13")));
        QCOMPARE(list.selectedMessageCount(), 0);
        list.selectMessageRange(10, 12);
        QCOMPARE(list.prependArchivePage({qMakePair(QStringLiteral("uid-old"),
                          message(QStringLiteral("old"), QStringLiteral("earlier"), -10))}), 1);
        QCOMPARE(list.selectedMessageCount(), 3);
        auto *toolbar = list.findChild<QFrame *>(QStringLiteral("mamSelectionToolbar"));
        QVERIFY(toolbar);
        QVERIFY(!toolbar->isHidden());
        list.copySelectedMessages();
        QCOMPARE(QApplication::clipboard()->text(), clipboard);
        QCOMPARE(list.selectedMessageCount(), 0);
        QVERIFY(toolbar->isHidden());
    }

    void archiveAdoptionPreservesSelectedLiveRow()
    {
        MamChatWidget list;
        list.resize(420, 280);
        list.setHistoryLoading(true);
        list.show();
        const auto live = message(QStringLiteral("same"), QStringLiteral("body"), 1, true);
        list.appendMessage(live);
        list.setMessageSelected(0, true);
        QCOMPARE(list.prependArchivePage({qMakePair(QStringLiteral("archive-uid"),
           message(QStringLiteral("same"), QStringLiteral("body"), 2, true))}), 0);
        QCOMPARE(list.selectedMessageCount(), 1);
        list.copySelectedMessages();
        QVERIFY(QApplication::clipboard()->text().contains(QStringLiteral("body")));
        QCOMPARE(list.selectedMessageCount(), 0);
        list.setMessageSelected(0, true);
        QCOMPARE(list.prependArchivePage({qMakePair(QStringLiteral("archive-uid"),
           message(QStringLiteral("same"), QStringLiteral("body"), 2, true))}), 0);
        QCOMPARE(list.selectedMessageCount(), 1);
    }

    void mouseSelectionAndCopyToolbar()
    {
        MamChatWidget list;
        list.resize(430, 520);
        list.setHistoryLoading(true);
        list.show();
        for (int i = 0; i < 3; ++i)
            list.appendMessage(message(QStringLiteral("m-%1").arg(i),
                                       QStringLiteral("body-%1").arg(i), i));
        QTRY_VERIFY(list.itemWidget(0) && list.itemWidget(1) && list.itemWidget(2));
        QWidget *r0 = list.itemWidget(0);
        QWidget *r1 = list.itemWidget(1);
        QWidget *r2 = list.itemWidget(2);
        QVERIFY(r0);
        QVERIFY(r1);
        QVERIFY(r2);
        const auto labels0 = r0->findChildren<QLabel *>();
        const auto labels1 = r1->findChildren<QLabel *>();
        const auto labels2 = r2->findChildren<QLabel *>();
        QVERIFY(!labels0.isEmpty());
        QVERIFY(!labels1.isEmpty());
        QVERIFY(!labels2.isEmpty());
        auto *first = labels0.first();
        auto *second = labels1.first();
        auto *third = labels2.first();
        // mapTo(QWidget*) requires an ancestor, not a sibling QLabel.
        // Capture the target through global coordinates before virtualization
        // has a chance to recycle either of the row widgets.
        const QPoint dragTarget =
            first->mapFromGlobal(third->mapToGlobal(QPoint(10, 10)));
        QTest::mouseClick(first, Qt::LeftButton, Qt::ControlModifier, QPoint(3, 3));
        QCOMPARE(list.selectedMessageCount(), 1);
        QTest::mouseClick(third, Qt::LeftButton, Qt::ShiftModifier, QPoint(3, 3));
        QCOMPARE(list.selectedMessageCount(), 3);
        QTest::mouseClick(second, Qt::LeftButton, Qt::ControlModifier, QPoint(3, 3));
        QCOMPARE(list.selectedMessageCount(), 2);
        list.copySelectedMessages();
        const QString copied = QApplication::clipboard()->text();
        QVERIFY(copied.contains(QStringLiteral("body-0")));
        QVERIFY(!copied.contains(QStringLiteral("body-1")));
        QVERIFY(copied.contains(QStringLiteral("body-2")));
        list.cancelMessageSelection();
        QCOMPARE(list.selectedMessageCount(), 0);

        // A normal drag wholly within one row remains text selection.
        // Qt5 and Qt6 QTest::mouseMove differ in whether a held mouse button
        // is reflected in the synthetic event. Deliver the same real gesture
        // sequence with explicit button state in both Qt versions.
        QMouseEvent press(QEvent::MouseButtonPress, QPointF(3, 3),
                          first->mapTo(first->window(), (QPointF(3, 3)).toPoint()), first->mapToGlobal((QPointF(3, 3)).toPoint()),
                          Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(first, &press);
        QMouseEvent inside(QEvent::MouseMove, QPointF(30, 3),
                          first->mapTo(first->window(), (QPointF(30, 3)).toPoint()), first->mapToGlobal((QPointF(30, 3)).toPoint()),
                          Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(first, &inside);
        QCOMPARE(list.selectedMessageCount(), 0);

        // Leaving the originating message row switches to whole-post range.
        QMouseEvent outside(QEvent::MouseMove, QPointF(dragTarget),
                          first->mapTo(first->window(), (QPointF(dragTarget)).toPoint()), first->mapToGlobal((QPointF(dragTarget)).toPoint()),
                          Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(first, &outside);
        QMouseEvent release(QEvent::MouseButtonRelease, QPointF(dragTarget),
                          first->mapTo(first->window(), (QPointF(dragTarget)).toPoint()), first->mapToGlobal((QPointF(dragTarget)).toPoint()),
                          Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(first, &release);
        QCOMPARE(list.selectedMessageCount(), 3);
        list.copySelectedMessages();
        const QString full = QApplication::clipboard()->text();
        QVERIFY(full.contains(QStringLiteral("body-0")));
        QVERIFY(full.contains(QStringLiteral("body-1")));
        QVERIFY(full.contains(QStringLiteral("body-2")));
    }

    void wheelScrollingDuringDragExtendsMessageSelection()
    {
        MamChatWidget list;
        list.resize(430, 300);
        list.setHistoryLoading(true);
        for (int i = 0; i < 40; ++i)
            list.appendMessage(message(QString::number(i), QStringLiteral("body-%1").arg(i), i));
        list.show();
        QVERIFY(QTest::qWaitForWindowExposed(&list));
        QTRY_VERIFY(list.itemWidget(39));

        // Press through the window system so QGuiApplication::mouseButtons()
        // reflects the held button, exactly as during a real drag.
        QWidget *row = list.itemWidget(39);
        const QPoint global = row->mapToGlobal(QPoint(row->width() / 3, row->height() / 2));
        QWindow *window = list.window()->windowHandle();
        QVERIFY(window);
        const QPoint local = list.window()->mapFromGlobal(global);
        QCursor::setPos(global);
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, local);
        QCOMPARE(list.selectedMessageCount(), 0);

        // Scroll older rows under the stationary pointer, with no MouseMove.
        QScrollBar *bar = list.verticalScrollBar();
        const int scrolled = 3 * row->height();
        bar->setValue(bar->value() - scrolled);
        QTRY_VERIFY(list.selectedMessageCount() > 1);
        const int selected = list.selectedMessageCount();

        // Scroll far enough that the pressed row is evicted (hidden and
        // deleted). The gesture must survive losing Qt's implicit grab.
        bar->setValue(bar->minimum());
        QCoreApplication::processEvents();
        QTRY_VERIFY(list.selectedMessageCount() > selected);
        QTRY_VERIFY(!list.itemWidget(39));
        const int afterJump = list.selectedMessageCount();

        // Continue the same gesture by moving the pointer further up.
        const QPoint higher(local.x(), qMax(5, local.y() - scrolled));
        QVERIFY(higher.y() < local.y());
        QCursor::setPos(list.window()->mapToGlobal(higher));
        QTest::mouseMove(window, higher);
        QTRY_VERIFY(list.selectedMessageCount() > afterJump);

        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, higher);
        const int finalCount = list.selectedMessageCount();
        QVERIFY(QWidget::mouseGrabber() != list.viewport());

        // Once the button is up, neither scrolling nor hovering extends it.
        bar->setValue(bar->value() + scrolled);
        QCoreApplication::processEvents();
        QCOMPARE(list.selectedMessageCount(), finalCount);
        QCursor::setPos(global);
        QTest::mouseMove(window, local);
        QCoreApplication::processEvents();
        QCOMPARE(list.selectedMessageCount(), finalCount);
    }

    void clearingConversationDiscardsPlainClickSelectionAnchor()
    {
        MamChatWidget list;
        list.resize(430, 500);
        list.setHistoryLoading(true);
        list.show();
        list.appendMessage(message(QStringLiteral("old"),
                                   QStringLiteral("old-body"), 0));
        QTRY_VERIFY(list.itemWidget(0) != nullptr);
        const auto oldLabels = list.itemWidget(0)->findChildren<QLabel *>();
        QVERIFY(!oldLabels.isEmpty());

        // An ordinary click does not select a whole row, but records a
        // Shift-selection anchor. The next chat reuses generated row keys.
        QTest::mouseClick(oldLabels.first(), Qt::LeftButton,
                          Qt::NoModifier, QPoint(3, 3));
        QCOMPARE(list.selectedMessageCount(), 0);
        list.clearMessages();

        list.appendMessage(message(QStringLiteral("new-1"),
                                   QStringLiteral("first-new"), 1));
        list.appendMessage(message(QStringLiteral("new-2"),
                                   QStringLiteral("second-new"), 2));
        QTRY_VERIFY(list.itemWidget(1) != nullptr);
        const auto newLabels = list.itemWidget(1)->findChildren<QLabel *>();
        QVERIFY(!newLabels.isEmpty());
        QTest::mouseClick(newLabels.first(), Qt::LeftButton,
                          Qt::ShiftModifier, QPoint(3, 3));

        // Without clearing the old anchor, this accidentally selects both
        // new messages because live:generated:1 is reused.
        QCOMPARE(list.selectedMessageCount(), 1);
        list.copySelectedMessages();
        const auto copied = QApplication::clipboard()->text();
        QVERIFY(copied.contains(QStringLiteral("second-new")));
        QVERIFY(!copied.contains(QStringLiteral("first-new")));
    }

    void shortArchivePagesDoNotAutoPageAtTheLiveTail()
    {
        MamChatWidget list;
        list.resize(360, 240);
        list.setHistoryLoading(true);
        list.show();
        QSignalSpy requests(&list, &MamChatWidget::olderMessagesRequested);

        // Protocol-only MUC pages can leave the native list short (or empty).
        // Completing a page must not implicitly fetch the entire room archive.
        for (int page = 0; page < 4; ++page) {
            list.setHistoryLoading(false);
            QCoreApplication::processEvents();
            QCOMPARE(requests.count(), 0);
            QVERIFY(list.isAtEnd());
            list.setHistoryLoading(true);
        }

        // Replaying a small real page also must not trigger a background sweep.
        list.prependArchivePage({qMakePair(QStringLiteral("uid-1"),
                                          message(QStringLiteral("id-1"), QStringLiteral("Short reply")))});
        list.setHistoryLoading(false);
        QCoreApplication::processEvents();
        QCOMPARE(requests.count(), 0);
        QVERIFY(list.isAtEnd());
    }

    void initialViewportFillContinuesThroughLongProtocolOnlyRuns()
    {
        MamChatWidget room;
        room.resize(480, 900); // A short MUC backlog leaves ample empty space.
        room.setHistoryLoading(true);
        for (int i = 0; i < 4; ++i)
            room.appendMessage(message(QStringLiteral("live-%1").arg(i),
                                       QStringLiteral("Recent MUC body"), i));
        room.show();
        room.setHistoryLoading(false);
        QSignalSpy requests(&room, &MamChatWidget::olderMessagesRequested);

        QTest::qWait(70);
        QCOMPARE(requests.count(), 0); // A passive layout update grants nothing.

        room.maybeContinueInitialHistoryFill(); // First HistorySync page was handled.
        QTRY_COMPARE(requests.count(), 1);
        QCOMPARE(room.messageCount(), 4); // The already delivered MUC messages survive.

        // More than the previous 8/32-page caps: protocol-only pages advance
        // the source cursor but cannot satisfy the view's real-message demand.
        for (int i = 2; i <= 36; ++i) {
            room.setHistoryLoading(true);
            room.setHistoryLoading(false);
            room.maybeContinueInitialHistoryFill();
            QTRY_COMPARE(requests.count(), i);
        }
        room.setHistoryExhausted(true);
        room.setHistoryLoading(false);
        room.maybeContinueInitialHistoryFill();
        QTest::qWait(50);
        QCOMPARE(requests.count(), 36);
        QCOMPARE(room.messageCount(), 4);
    }

    void scrollFillPreservesAnchorAndContinuesPastProtocolOnlyPages()
    {
        MamChatWidget chat;
        chat.resize(420, 300);
        for (int i = 0; i < 30; ++i)
            chat.appendMessage(message(QString::number(i), "Message body", i));
        chat.show();
        QTRY_VERIFY(chat.itemWidget(29));
        chat.scrollToIndex(0, Mattermost::LongListWidget::Alignment::Top);
        QTRY_VERIFY(chat.itemWidget(0));
        auto       *anchor = chat.itemWidget(0);
        const int   oldY   = anchor->y();
        QSignalSpy  requests(&chat, &MamChatWidget::olderMessagesRequested);
        QWheelEvent wheel(QPointF(5, 5), QPointF(chat.viewport()->mapToGlobal(QPoint(5, 5))), QPoint(), QPoint(0, 120),
                          Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(chat.viewport(), &wheel);
        QTRY_COMPARE(requests.count(), 1);
        for (int page = 2; page <= 4; ++page) {
            chat.setHistoryLoading(true);
            chat.setHistoryLoading(false);
            chat.maybeContinueInitialHistoryFill(); // Distinct progressing source cursors, no visible rows.
            QTRY_COMPARE(requests.count(), page);
        }
        chat.setHistoryLoading(true);
        QList<QPair<QString, MessageView>> older;
        for (int i = 0; i < 6; ++i)
            older.append(qMakePair(QString("old-%1").arg(i), message(QString("old-%1").arg(i), "Older body", i - 20)));
        chat.prependArchivePage(older);
        chat.setHistoryLoading(false);
        chat.maybeContinueInitialHistoryFill();
        QTest::qWait(60);
        QCOMPARE(requests.count(), 4); // Half a screen, rather than an archive sweep.
        QCOMPARE(chat.itemWidget(6), anchor);
        QCOMPARE(anchor->y(), oldY);
    }

    void roomArchiveIdentityMergesJoinHistoryWithDifferentClientIds()
    {
        MamChatWidget chat;
        chat.setGroupChat(true);
        auto joined = message("join-client-id", "Body");
        joined.setArchiveId("room-stanza-id");
        chat.appendMessage(joined);
        auto archived = joined;
        archived.setMessageId("rewritten-client-id");
        QCOMPARE(chat.prependArchivePage({ qMakePair(QString("room-stanza-id"), archived) }), 0);
        QCOMPARE(chat.messageCount(), 1);
    }

    void lateRoomJoinHistoryPrecedesAlreadyLoadedTail()
    {
        MamChatWidget chat;
        chat.setGroupChat(true);
        chat.setHistoryLoading(true);
        chat.resize(500, 600);
        const auto yesterday = QDateTime(QDate(2026, 10, 18), QTime(12, 0));
        auto recent = message("recent", "Recent archived message");
        recent.setDateTime(yesterday.addDays(1));
        chat.prependArchivePage({ qMakePair(QString("recent-uid"), recent) });
        auto live = message("live", "New live message");
        live.setDateTime(recent.dateTime().addSecs(60));
        chat.appendMessage(live);
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0) && chat.itemWidget(1));
        auto *liveRow = chat.itemWidget(1);

        // Simulate delayed join history, including a legacy stanza with no
        // room-assigned archive UID and a later EDB acknowledgement.
        auto older = message("older", "Yesterday");
        older.setDateTime(yesterday);
        older.setSpooled(true);
        quint64 revision = 0;
        const auto key = chat.appendMessage(older, &revision);
        QVERIFY(!key.isEmpty());
        QVERIFY(revision > 0);
        chat.confirmHistoryId(chat.historyGeneration(), key, revision, 41);

        auto delayed = message("delayed", "Earlier today");
        delayed.setDateTime(recent.dateTime().addSecs(-60));
        delayed.setSpooled(true);
        delayed.setArchiveId("delayed-uid");
        chat.appendMessage(delayed);
        QCOMPARE(chat.prependArchivePage({ qMakePair(QString("delayed-uid"), delayed),
                                           qMakePair(QString("recent-uid"), recent) }), 0);
        QCOMPARE(chat.messageCount(), 4);
        QTRY_VERIFY(chat.itemWidget(0) && chat.itemWidget(1) && chat.itemWidget(2) && chat.itemWidget(3));
        QCOMPARE(chat.itemWidget(0)->findChild<ChatMessageText *>()->toPlainText(), QString("Yesterday"));
        QCOMPARE(chat.itemWidget(1)->findChild<ChatMessageText *>()->toPlainText(), QString("Earlier today"));
        QCOMPARE(chat.itemWidget(2)->findChild<ChatMessageText *>()->toPlainText(), QString("Recent archived message"));
        QCOMPARE(chat.itemWidget(3)->findChild<ChatMessageText *>()->toPlainText(), QString("New live message"));
        QCOMPARE(chat.itemWidget(3), liveRow);
        QVERIFY(chat.itemWidget(0)->property("_psiMamDateBoundary").toBool());
        QVERIFY(chat.itemWidget(1)->property("_psiMamDateBoundary").toBool());
        QVERIFY(!chat.itemWidget(2)->property("_psiMamDateBoundary").toBool());
        QVERIFY(!chat.itemWidget(3)->property("_psiMamDateBoundary").toBool());
        QVERIFY(chat.isAtEnd());
    }

    void liveMessageSurvivesInitialFillAndRemainsAtTail()
    {
        MamChatWidget chat;
        chat.resize(420, 600);
        for (int i = 0; i < 4; ++i)
            chat.appendMessage(message(QString("join-%1").arg(i), "MUC history", i));
        chat.show();
        QTRY_VERIFY(chat.itemWidget(3));
        QSignalSpy requests(&chat, &MamChatWidget::olderMessagesRequested);
        chat.maybeContinueInitialHistoryFill();
        QTRY_COMPARE(requests.count(), 1);
        chat.setHistoryLoading(true);
        chat.appendMessage(message("live-in-flight", "New live body", 20));
        QList<QPair<QString, MessageView>> older;
        for (int i = 0; i < 30; ++i)
            older.append(qMakePair(QString("old-%1").arg(i), message(QString("old-%1").arg(i), "Older body", i - 40)));
        chat.prependArchivePage(older);
        chat.setHistoryLoading(false);
        chat.maybeContinueInitialHistoryFill();
        QTRY_VERIFY(chat.itemWidget(34));
        QCOMPARE(chat.messageCount(), 35);
        QCOMPARE(chat.itemWidget(34)->findChild<ChatMessageText *>()->toPlainText(), QString("New live body"));
        QVERIFY(chat.isAtEnd());
        QTest::qWait(60);
        QCOMPARE(requests.count(), 1);
    }

    void sparseScrollbarSeekLoadsRealRowsAndPreservesLiveTail()
    {
        MamChatWidget chat;
        chat.resize(420, 260);
        chat.setGroupChat(true);
        for (int i = 0; i < 4; ++i) {
            auto entry = message(QString("join-%1").arg(i), "MUC body", i);
            entry.setArchiveId(QString("join-uid-%1").arg(i));
            chat.appendMessage(entry);
        }
        QList<QPair<QString, MessageView>> tail;
        QStringList                        tailUids;
        for (int i = 0; i < 10; ++i) {
            const auto uid = QString("tail-%1").arg(i);
            tail.append(qMakePair(uid, message(uid, "Older tail body", i - 20)));
            tailUids << uid;
        }
        chat.prependArchivePage(tail);
        chat.observeArchivePage(tailUids, 1000000, 999986, "join-uid-0");
        chat.show();
        chat.maybeContinueInitialHistoryFill();
        QTRY_VERIFY(chat.historySource().isVirtual());
        QCOMPARE(chat.messageCount(), 14);
        QVERIFY(chat.itemCount() >= 999990);
        QVERIFY(chat.isAtEnd());
        const MamChatWidget::LiveDraft draft { QStringLiteral("peer@example.test/client"), QStringLiteral("Peer"),
                                               QStringLiteral("Typing during archive seek"), false, true };
        const MamChatWidget::LiveDraft ownDraft { QStringLiteral("local"), QStringLiteral("Me"),
                                                  QStringLiteral("My unsent text"), true, true };
        chat.setLiveDrafts({ draft, ownDraft });
        QCOMPARE(chat.itemCount(), chat.historySource().itemCount() + 2);
        QSignalSpy requests(&chat, &MamChatWidget::archiveRangeRequested);
        auto      *bar = chat.verticalScrollBar();
        bar->setSliderDown(true);
        bar->setSliderPosition(bar->maximum() / 2);
        bar->setSliderDown(false);
        QTRY_VERIFY(!requests.isEmpty());
        const auto request = qvariant_cast<MamHistorySource::Request>(requests.last().at(0));
        QCOMPARE(request.kind, MamHistorySource::Request::Index);
        QVERIFY(request.index > 450000 && request.index < 550000);
        QVERIFY(request.limit >= 15 && request.limit <= 40);
        chat.setHistoryLoading(true);
        QList<QPair<QString, MessageView>> middle;
        QStringList                        middleUids;
        for (int i = 0; i < request.limit; ++i) {
            const auto uid = QString("middle-%1").arg(i);
            middle.append(qMakePair(uid, message(uid, "Actual middle body", i - 10000)));
            middleUids << uid;
        }
        chat.prependArchivePage(middle);
        chat.observeArchivePage(middleUids, 1000000, request.index, {}, {}, false);
        chat.completeArchiveRange(request, true);
        QTRY_VERIFY(chat.itemWidget(chat.historySource().indexOfKey(QString("mam:middle-%1").arg(request.limit / 2))));
        QVERIFY(chat.messageCount() <= 54);
        QVERIFY(chat.materializedCount() <= chat.materializationLimit());
        QTRY_VERIFY(chat.itemWidget(chat.viewportCenterIndex()));
        auto *shown = chat.itemWidget(chat.viewportCenterIndex());
        QVERIFY(shown->findChild<ChatMessageText *>()->toPlainText().contains("Actual middle body"));
        chat.appendMessage(message("live-at-tail", "Live while reading middle", 100));
        QVERIFY(!chat.isAtEnd());
        QCOMPARE(chat.historySource().rows().last().message.messageId(), QString("live-at-tail"));
        chat.removeLocallyDeleted({}, { QStringLiteral("live-at-tail") }, {});
        QVERIFY(!chat.isAtEnd());
        chat.appendMessage(message("later-at-tail", "Later message", 101));
        QCOMPARE(chat.historySource().rows().last().message.messageId(), QStringLiteral("later-at-tail"));
        QCOMPARE(chat.itemCount(), chat.historySource().itemCount() + 2);
        chat.scrollToEnd();
        const int draftIndex = chat.historySource().itemCount();
        QTRY_VERIFY(chat.itemWidget(draftIndex) && chat.itemWidget(draftIndex)->property("rttDraft").toBool());
        QTRY_VERIFY(chat.itemWidget(draftIndex + 1) && chat.itemWidget(draftIndex + 1)->property("rttDraft").toBool());
        chat.appendMessage(message("peer-final", draft.text, 102));
        chat.setLiveDrafts({ ownDraft });
        chat.appendMessage(message("own-final", ownDraft.text, 103, true));
        chat.setLiveDrafts({});
        chat.appendMessage(message("after-drafts", "After both drafts", 104));
        QCOMPARE(chat.itemCount(), chat.historySource().itemCount());
        QCOMPARE(chat.historySource().rows().last().message.messageId(), QStringLiteral("after-drafts"));
    }

    void sparseSeekSurvivesDensityShrinkAcrossProtocolOnlyPage()
    {
        MamChatWidget chat;
        chat.resize(420, 260);
        QStringList                        uids;
        QList<QPair<QString, MessageView>> tail;
        for (int i = 0; i < 14; ++i) {
            const auto uid = QString("tail-%1").arg(i);
            uids << uid;
            tail << qMakePair(uid, message(uid, "Tail body", i));
        }
        chat.prependArchivePage(tail);
        chat.observeArchivePage(uids, 1000000, 999986);
        chat.show();
        chat.maybeContinueInitialHistoryFill();
        QTRY_VERIFY(chat.historySource().isVirtual());
        QSignalSpy requests(&chat, &MamChatWidget::archiveRangeRequested);
        auto      *bar = chat.verticalScrollBar();
        bar->setSliderDown(true);
        bar->setSliderPosition(bar->maximum() / 2);
        bar->setSliderDown(false);
        QTRY_VERIFY(!requests.isEmpty());
        auto request = qvariant_cast<MamHistorySource::Request>(requests.last().at(0));
        QVERIFY(request.generation > 0);
        QCOMPARE(request.kind, MamHistorySource::Request::Index);
        const auto generation = request.generation;
        const int  middle     = request.index;
        int        firstEvent = middle;
        for (int page = 0; page < 4; ++page) {
            QStringList receipts;
            for (int i = 0; i < request.limit; ++i)
                receipts << QString("receipt-%1-%2").arg(page).arg(i);
            chat.observeArchivePage(receipts, 1000000, firstEvent, {}, {}, false);
            const int previousRequests = requests.size();
            chat.completeArchiveRange(request, true, {}, false);
            QTRY_VERIFY(requests.size() > previousRequests);
            request = qvariant_cast<MamHistorySource::Request>(requests.last().at(0));
            QCOMPARE(request.generation, generation);
            QCOMPARE(request.kind, MamHistorySource::Request::Before);
            firstEvent -= request.limit;
        }
        QVERIFY(chat.itemCount() < 500000); // Old seek slot is now outside the list.
        const int  physicalRequests = requests.size();
        QSignalSpy cancelled(&chat, &MamChatWidget::archiveRangeCancelled);
        // Generic layout may request a far new logical range after density
        // refinement. It must attach to the same in-flight user navigation.
        chat.rangeRequested(0, 3, Mattermost::LongListWidget::RequestReason::Scroll, 0);
        QCOMPARE(requests.size(), physicalRequests);
        QCOMPARE(cancelled.size(), 0);
        QList<QPair<QString, MessageView>> bodies;
        QStringList                        bodyUids;
        for (int i = 0; i < request.limit; ++i) {
            const auto uid = QString("middle-body-%1").arg(i);
            bodyUids << uid;
            bodies << qMakePair(uid, message(uid, "Middle after receipts", i - 100));
        }
        chat.prependArchivePage(bodies);
        chat.observeArchivePage(bodyUids, 1000000, firstEvent, request.cursor, {}, false);
        chat.completeArchiveRange(request, true);
        QTRY_VERIFY(chat.itemWidget(chat.viewportCenterIndex()));
        QVERIFY(chat.itemWidget(chat.viewportCenterIndex())
                    ->findChild<ChatMessageText *>()
                    ->toPlainText()
                    .contains("Middle after receipts"));
    }

    void rejectedIndexCollapsesToUsableCursorHistory()
    {
        MamChatWidget chat;
        chat.resize(420, 260);
        QStringList                        uids;
        QList<QPair<QString, MessageView>> page;
        for (int i = 0; i < 15; ++i) {
            const auto uid = QString("tail-%1").arg(i);
            uids << uid;
            page << qMakePair(uid, message(uid, "Real cached body", i));
        }
        chat.prependArchivePage(page);
        chat.observeArchivePage(uids, 10000, 9985);
        chat.show();
        chat.maybeContinueInitialHistoryFill();
        QTRY_VERIFY(chat.historySource().isVirtual());
        QSignalSpy requests(&chat, &MamChatWidget::archiveRangeRequested);
        chat.scrollToIndex(5000, Mattermost::LongListWidget::Alignment::Center);
        QTRY_VERIFY(!requests.isEmpty());
        const auto request = qvariant_cast<MamHistorySource::Request>(requests.last().at(0));
        QSignalSpy fallback(&chat, &MamChatWidget::archiveSeekUnavailable);
        chat.completeArchiveRange(request, false, "feature-not-implemented");
        QTRY_COMPARE(chat.itemCount(), 15);
        QCOMPARE(chat.messageCount(), 15);
        QCOMPARE(fallback.count(), 1);
        QVERIFY(!chat.historySource().canSeek());
        chat.scrollToIndex(0, Mattermost::LongListWidget::Alignment::Top);
        QTRY_VERIFY(chat.itemWidget(0));
        QCOMPARE(chat.itemWidget(0)->findChild<ChatMessageText *>()->toPlainText(), QString("Real cached body"));
    }

    void pageSizeUsesVisibleMessageHeightsRatherThanArchiveEventCount()
    {
        MamChatWidget room;
        room.resize(420, 900);
        room.setHistoryLoading(true);
        for (int i = 0; i < 4; ++i)
            room.appendMessage(message(QString::number(i), QStringLiteral("Normal MUC body"), i));
        room.show();
        QTRY_VERIFY(room.itemWidget(0) != nullptr);
        const int ordinarySize = room.suggestedOlderHistoryPageSize();
        QVERIFY(ordinarySize >= 15 && ordinarySize <= 40);

        // The opening request covers the missing screen plus an extra half
        // screen; each message has three estimated protocol events.
        room.maybeContinueInitialHistoryFill();
        const int openingSize = room.suggestedOlderHistoryPageSize();
        QVERIFY(openingSize >= ordinarySize);
        QVERIFY(openingSize <= 40);
        QVERIFY(openingSize == 40 || openingSize % 3 == 0);

        MamChatWidget small;
        small.resize(420, 120);
        QCOMPARE(small.suggestedOlderHistoryPageSize(), 15);
    }

    void initialViewportFillStopsWhenRealRowsFillWindow()
    {
        MamChatWidget room;
        room.resize(420, 220);
        room.setHistoryLoading(true);
        for (int i = 0; i < 24; ++i)
            room.appendMessage(message(QStringLiteral("live-%1").arg(i),
                                       QStringLiteral("Normal MUC body"), i));
        room.show();
        QTRY_VERIFY(room.verticalScrollBar()->maximum() > 0);
        room.setHistoryLoading(false);
        QSignalSpy requests(&room, &MamChatWidget::olderMessagesRequested);

        room.maybeContinueInitialHistoryFill();
        QTest::qWait(90);
        QCOMPARE(requests.count(), 0);
        room.resize(420, 420);
        QTest::qWait(90);
        QCOMPARE(requests.count(), 0); // No resize-triggered archive sweep.
    }

    void localRoomPageCanSatisfyInitialDemandWithoutMam()
    {
        MamChatWidget room;
        room.resize(420, 300);
        room.setGroupChat(true);
        room.show();
        QSignalSpy requests(&room, &MamChatWidget::olderMessagesRequested);
        room.maybeContinueInitialHistoryFill();
        QTRY_COMPARE(requests.count(), 1);

        room.setHistoryLoading(true);
        QList<QPair<QString, MessageView>> local;
        for (int i = 0; i < 30; ++i) {
            const auto id = QStringLiteral("local-%1").arg(i);
            local.append(qMakePair(id, message(id, QStringLiteral("Cached room message"), i)));
        }
        room.prependArchivePage(local);
        room.setHistoryLoading(false);
        // Local storage is exhausted but a remote archive is available.
        room.setHistoryExhausted(false);
        room.maybeContinueInitialHistoryFill();
        QTRY_COMPARE(room.messageCount(), 30);
        QTest::qWait(70);
        QCOMPARE(requests.count(), 1);
    }

    void scrollBarOutwardActionAtOldestBoundaryFetchesHistory()
    {
        MamChatWidget room;
        room.resize(360, 180);
        room.setHistoryLoading(true);
        for (int i = 0; i < 30; ++i)
            room.appendMessage(message(QString::number(i), QStringLiteral("Visible body"), i));
        room.show();
        QTRY_VERIFY(room.verticalScrollBar()->maximum() > 0);
        room.setHistoryLoading(false);
        QSignalSpy requests(&room, &MamChatWidget::olderMessagesRequested);

        auto *bar = room.verticalScrollBar();
        bar->setValue(bar->minimum());
        QCoreApplication::processEvents();
        QCOMPARE(requests.count(), 0); // Programmatic position changes are passive.
        // First showEvent may still finish tail restoration; establish the
        // top boundary *after* those queued layout operations.
        bar->setValue(bar->minimum());
        QCOMPARE(bar->value(), bar->minimum());
        // At zero, QAbstractSlider::triggerAction(SingleStepSub) can be
        // discarded by Qt itself. Send genuine input to exercise the widget's
        // outward-gesture path rather than relying on a valueChanged signal.
        QWheelEvent upward(QPointF(4, 4), QPointF(bar->mapToGlobal(QPoint(4, 4))),
                           QPoint(), QPoint(0, 120), Qt::NoButton, Qt::NoModifier,
                           Qt::NoScrollPhase, false);
        QApplication::sendEvent(bar, &upward);
        QTRY_COMPARE(requests.count(), 1); // The value cannot decrease below zero.
        room.setHistoryLoading(true);
        room.setHistoryLoading(false);
        QCoreApplication::processEvents();
        QCOMPARE(requests.count(), 1);
        QTest::keyClick(bar, Qt::Key_PageUp);
        QTRY_COMPARE(requests.count(), 2); // New, distinct user gesture.
    }

    void scrollingFromTailToOldestRequestsHistory()
    {
        MamChatWidget list;
        list.resize(400, 240);
        list.setHistoryLoading(true);
        for (int i = 0; i < 30; ++i)
            list.appendMessage(message(QString::number(i), QStringLiteral("Visible body"), i));
        list.show();
        QTRY_VERIFY(list.verticalScrollBar()->maximum() > 0);
        list.setHistoryLoading(false);
        QSignalSpy requests(&list, &MamChatWidget::olderMessagesRequested);
        QVERIFY(list.isAtEnd());
        QCoreApplication::processEvents();
        QCOMPARE(requests.count(), 0);

        list.verticalScrollBar()->triggerAction(QAbstractSlider::SliderToMinimum);
        QTRY_VERIFY(!list.isAtEnd());
        QTRY_COMPARE(requests.count(), 1);
    }

    void smallScrollNearTailDoesNotRequestHistoryOrChainOnPrepend()
    {
        MamChatWidget list;
        list.resize(400, 180);
        list.setHistoryLoading(true);
        for (int i = 0; i < 35; ++i)
            list.appendMessage(message(QString::number(i), QStringLiteral("Visible body"), i));
        list.show();
        QTRY_VERIFY(list.verticalScrollBar()->maximum() > 0);
        list.setHistoryLoading(false);
        QSignalSpy requests(&list, &MamChatWidget::olderMessagesRequested);
        QVERIFY(list.isAtEnd());

        const auto wheelUp = [&list] {
            QWheelEvent event(QPointF(4, 4), QPointF(list.viewport()->mapToGlobal(QPoint(4, 4))),
                              QPoint(), QPoint(0, 120), Qt::NoButton, Qt::NoModifier,
                              Qt::NoScrollPhase, false);
            QApplication::sendEvent(list.viewport(), &event);
        };
        wheelUp(); // One wheel tick at the live tail is not an archive boundary.
        QCoreApplication::processEvents();
        QVERIFY(list.visibleRange().first > 1);
        QCOMPARE(requests.count(), 0);

        // Programmatic navigation/geometry must not masquerade as scroll intent.
        list.verticalScrollBar()->setValue(list.verticalScrollBar()->minimum());
        QCoreApplication::processEvents();
        QCOMPARE(requests.count(), 0);

        wheelUp(); // Explicit outward gesture at the oldest row.
        QTRY_COMPARE(requests.count(), 1);
        list.setHistoryLoading(true);
        list.prependArchivePage({qMakePair(QStringLiteral("archive-old-1"),
                                          message(QStringLiteral("old-1"), QStringLiteral("An older reply")))});
        list.setHistoryLoading(false);
        QCoreApplication::processEvents();
        QCOMPARE(requests.count(), 1); // Prepending a short page cannot chain requests.

        // A subsequent, separate upward gesture is allowed to page again.
        wheelUp();
        QTRY_COMPARE(requests.count(), 2);
    }

    void cachedPageCompletionCannotReplaySameWheelGesture()
    {
        MamChatWidget list;
        list.resize(400, 240);
        list.setHistoryLoading(true);
        for (int i = 0; i < 35; ++i)
            list.appendMessage(message(QString::number(i), QStringLiteral("Visible body"), i));
        list.show();
        QTRY_VERIFY(list.verticalScrollBar()->maximum() > 100);
        list.setHistoryLoading(false);
        QSignalSpy requests(&list, &MamChatWidget::olderMessagesRequested);

        // One wheel starts an asynchronous fling that reaches the oldest
        // boundary. A cached reply must not allow later frames of this same
        // gesture to request a second page.
        QCoreApplication::processEvents(); // Drain initial show/tail restoration.
        list.verticalScrollBar()->setValue(20);
        QCOMPARE(list.verticalScrollBar()->value(), 20);
        QWheelEvent event(QPointF(4, 4), QPointF(list.viewport()->mapToGlobal(QPoint(4, 4))),
                          QPoint(), QPoint(0, 120), Qt::NoButton, Qt::NoModifier,
                          Qt::NoScrollPhase, false);
        QApplication::sendEvent(list.viewport(), &event);
        QTRY_COMPARE(requests.count(), 1);
        list.setHistoryLoading(true);
        list.setHistoryLoading(false);
        QTest::qWait(Mattermost::ScrollMomentum::DurationMs + 60);
        QCOMPARE(requests.count(), 1);
    }

    void upwardWheelAtEmptyOrShortHistoryRequestsOnePagePerGesture()
    {
        MamChatWidget list;
        list.resize(360, 240);
        list.setHistoryLoading(true);
        list.show();
        list.setHistoryLoading(false);
        QSignalSpy requests(&list, &MamChatWidget::olderMessagesRequested);

        const auto wheel = [&list](int delta) {
            QWheelEvent event(QPointF(4, 4), QPointF(list.viewport()->mapToGlobal(QPoint(4, 4))),
                              QPoint(), QPoint(0, delta), Qt::NoButton, Qt::NoModifier,
                              Qt::NoScrollPhase, false);
            QApplication::sendEvent(list.viewport(), &event);
        };
        // Scrolling down at the live tail is not an older-history request.
        wheel(-120);
        QCOMPARE(requests.count(), 0);
        wheel(120);
        QCOMPARE(requests.count(), 1);
        wheel(120); // A second gesture before the queued slot must not duplicate a request.
        QCOMPARE(requests.count(), 1);

        // Loading/completion alone must not queue subsequent MAM requests.
        list.setHistoryLoading(true);
        list.setHistoryLoading(false);
        QCoreApplication::processEvents();
        QCOMPARE(requests.count(), 1);
        wheel(120);
        QCOMPARE(requests.count(), 2);

        list.setHistoryExhausted(true);
        wheel(120);
        QCOMPARE(requests.count(), 2);
    }

    void detachedHistoryRequestsBothEdgesOnlyOnUserDemand()
    {
        MamChatWidget live, history;
        history.setHistoryBrowserMode(true);
        QSignalSpy newer(&history, &MamChatWidget::newerMessagesRequested);
        QSignalSpy older(&history, &MamChatWidget::olderMessagesRequested);
        QSignalSpy liveNewer(&live, &MamChatWidget::newerMessagesRequested);
        history.setNewerHistoryExhausted(false);
        live.setNewerHistoryExhausted(false);
        auto wheel = [](MamChatWidget &view, int delta) {
            QWheelEvent event(QPointF(5, 5), QPointF(view.viewport()->mapToGlobal(QPoint(5, 5))),
                              QPoint(), QPoint(0, delta), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QApplication::sendEvent(view.viewport(), &event);
        };
        history.resize(400, 200);
        history.show();
        live.show();
        QCoreApplication::processEvents();
        QCOMPARE(newer.count(), 0);
        wheel(live, -120);
        QCOMPARE(liveNewer.count(), 0);
        wheel(history, -120);
        QCOMPARE(newer.count(), 1);
        wheel(history, -120);
        QCOMPARE(newer.count(), 1);
        history.setHistoryLoading(true);
        wheel(history, 120);
        QCOMPARE(older.count(), 0);
        history.setHistoryLoading(false);
        wheel(history, 120);
        QCOMPARE(older.count(), 1);
        history.setHistoryLoading(true);
        history.setHistoryLoading(false);
        history.setNewerHistoryExhausted(true);
        wheel(history, -120);
        QCOMPARE(newer.count(), 1);
    }

    void detachedHistoryViewDoesNotChangeLiveTimeline()
    {
        MamChatWidget chat, history;
        history.setHistoryBrowserMode(true);
        auto first = message(QStringLiteral("one"), QStringLiteral("first needle"), 1);
        first.setArchiveId(QStringLiteral("archive-one"));
        first.setMarkable(true);
        auto second = message(QStringLiteral("two"), QStringLiteral("second needle"), 2);
        second.setArchiveId(QStringLiteral("archive-two"));
        second.setMarkable(true);
        chat.prependArchivePage({ { first.archiveId(), first }, { second.archiveId(), second } });
        history.prependArchivePage({ { first.archiveId(), first }, { second.archiveId(), second } });
        chat.markUnreadBoundary();
        QSignalSpy reactions(&history, &MamChatWidget::outgoingReactions);
        history.toggleReaction(QStringLiteral("one"), QStringLiteral("reaction"));
        QCOMPARE(reactions.size(), 0);
        history.setLocalDeletionEnabled(true);
        QSignalSpy retractions(&history, &MamChatWidget::outgoingMessageRetraction);
        QSignalSpy deletions(&history, &MamChatWidget::deleteMessageLocallyRequested);
        history.selectMessageRange(0, 1);
        history.retractSelectedMessages();
        history.deleteSelectedMessagesLocally();
        QCOMPARE(retractions.size(), 0);
        QCOMPARE(deletions.size(), 0);
        history.cancelMessageSelection();
        history.markUnreadBoundary();
        QCOMPARE(history.unreadIncomingCount(), 0);
        QVERIFY(!history.hasUnreadTail());
        QVERIFY(history.takeVisibleMarkableIncomingId().isEmpty());

        QVERIFY(chat.findText(QStringLiteral("second"), false, false, true));
        QVERIFY(history.findText(QStringLiteral("needle"), false, false, true, true, false));
        QCOMPARE(history.currentSearchIndex(), 0);
        QVERIFY(history.findText(QStringLiteral("needle"), false, false, false, true, false));
        QCOMPARE(history.currentSearchIndex(), 1);
        QVERIFY(!history.findText(QStringLiteral("needle"), false, false, false, true, false));
        QVERIFY(history.focusedHistoryMessage().has_value());
        QCOMPARE(history.focusedHistoryMessage()->archiveId(), QStringLiteral("archive-two"));
        history.setMessageSelected(0, true);
        QCOMPARE(history.focusedHistoryMessage()->archiveId(), QStringLiteral("archive-one"));
        QVERIFY(history.scrollToArchiveMessage(QStringLiteral("archive-one")));
        history.clearMessages();
        QCOMPARE(chat.messageCount(), 2);
        QCOMPARE(chat.currentSearchIndex(), 1);
        QCOMPARE(chat.selectedMessageCount(), 0);
    }

    void exactLiveHistoryAcknowledgementSurvivesIdlessDeliveryAndRejectsOldGeneration()
    {
        MamChatWidget chat;
        chat.setGroupChat(true);
        chat.setHistoryLoading(true);
        const auto generation = chat.historyGeneration();
        const auto identical = message(QString(), QStringLiteral("same text"), 1);
        quint64 firstRevision = 0, secondRevision = 0;
        const auto first = chat.appendMessage(identical, &firstRevision);
        const auto second = chat.appendMessage(identical, &secondRevision);
        QVERIFY(!first.isEmpty() && !second.isEmpty() && first != second);
        QCOMPARE(chat.messageCount(), 2);
        QVERIFY(firstRevision && secondRevision && firstRevision != secondRevision);
        chat.confirmHistoryId(generation, second, secondRevision, 42);
        chat.confirmHistoryId(generation, first, firstRevision, 41);
        QCOMPARE(chat.historySource().rows().at(0).message.historyId(), qint64(41));
        QCOMPARE(chat.historySource().rows().at(1).message.historyId(), qint64(42));
        chat.confirmHistoryId(generation, first, firstRevision, 99);
        QCOMPARE(chat.historySource().rows().at(0).message.historyId(), qint64(41));

        chat.clearMessages();
        quint64 reusedRevision = 0;
        const auto reused = chat.appendMessage(identical, &reusedRevision);
        QCOMPARE(reused, first);
        chat.confirmHistoryId(generation, first, firstRevision, 41);
        QCOMPARE(chat.historySource().rows().first().message.historyId(), qint64(0));
        chat.confirmHistoryId(chat.historyGeneration(), reused, reusedRevision, 0);
        QCOMPARE(chat.historySource().rows().first().message.historyId(), qint64(0));
        chat.confirmHistoryId(chat.historyGeneration(), reused, reusedRevision, 43);
        QCOMPARE(chat.historySource().rows().first().message.historyId(), qint64(43));
    }

    void sendRetryBelongsToOneLocalRevision()
    {
        MamChatWidget chat;
        chat.resize(460, 300);
        chat.setHistoryLoading(true);
        chat.show();
        const auto generation = chat.historyGeneration();
        quint64 first = 0, second = 0;
        const auto key = chat.appendMessage(message("first", "unsent", 1, true), &first);
        const auto other = chat.appendMessage(message("second", "incoming", 2), &second);
        int sent = 0;
        bool available = false;
        int attempts = 0;
        const auto retry = [&] {
            ++attempts;
            if (!available)
                return false;
            ++sent;
            return true;
        };
        QVERIFY(!chat.offerSendRetry(generation, other, second, retry));
        QVERIFY(!chat.offerSendRetry(generation, key, second, retry));
        QVERIFY(chat.offerSendRetry(generation, key, first, retry));
        const auto button = [&]() -> QPushButton * {
            auto *row = chat.itemWidget(0);
            return row ? row->findChild<QPushButton *>("mamRetrySend") : nullptr;
        };
        QTRY_VERIFY(button());
        QVERIFY(!button()->autoDefault());
        button()->click();
        QTRY_COMPARE(attempts, 1);
        QCOMPARE(sent, 0);
        QTRY_VERIFY(button());
        available = true;
        button()->click();
        button()->click();
        QTRY_COMPARE(sent, 1);
        QTRY_VERIFY(!button());
        QCOMPARE(chat.messageCount(), 2);

        // An edit or a clear between click and queued delivery invalidates
        // the old action, even if the timeline later reuses its row key.
        QVERIFY(chat.offerSendRetry(generation, key, first, retry));
        QTRY_VERIFY(button());
        button()->click();
        auto edit = message("edit", "new content", 3, true);
        edit.setReplaceId("first");
        quint64 edited = 0;
        QCOMPARE(chat.appendMessage(edit, &edited), key);
        QVERIFY(!chat.offerSendRetry(generation, key, first, retry));
        QTRY_VERIFY(!button());
        QVERIFY(chat.offerSendRetry(generation, key, edited, retry));
        QTRY_VERIFY(button());
        button()->click();
        chat.clearMessages();
        chat.appendMessage(message("first", "another message", 4, true));
        QApplication::processEvents();
        QCOMPARE(sent, 1);
        QVERIFY(!chat.offerSendRetry(generation, key, first, retry));
        QVERIFY(!button());
    }

    void historyCommitAcknowledgesOnlyTheInstalledRevision()
    {
        MamChatWidget chat;
        chat.setHistoryLoading(true);
        const auto generation = chat.historyGeneration();
        const auto original = message(QStringLiteral("root"), QStringLiteral("original"), 1);
        quint64 first = 0, second = 0, third = 0;
        const auto key = chat.appendMessage(original, &first);
        auto edit = message(QStringLiteral("edit-1"), QStringLiteral("edited"), 2);
        edit.setReplaceId(QStringLiteral("root"));
        QCOMPARE(chat.appendMessage(edit, &second), key);
        QVERIFY(first && second && first != second);
        QCOMPARE(chat.messageCount(), 1);
        chat.confirmHistoryId(generation, key, first, 100);
        QCOMPARE(chat.historySource().rows().first().committedRevisionId, qint64(0));
        chat.confirmHistoryId(generation, key, second, 101);
        QCOMPARE(chat.historySource().rows().first().committedRevisionId, qint64(101));

        auto newer = message(QStringLiteral("edit-2"), QStringLiteral("newest"), 3);
        newer.setReplaceId(QStringLiteral("edit-1"));
        QCOMPARE(chat.appendMessage(newer, &third), key);
        QVERIFY(third && third != second);
        QCOMPARE(chat.historySource().rows().first().message.historyId(), qint64(101));
        QCOMPARE(chat.historySource().rows().first().committedRevisionId, qint64(0));
        QCOMPARE(chat.historySource().rows().first().message.revisionTime(), newer.revisionTime());
        chat.confirmHistoryId(generation, key, second, 101);
        chat.confirmHistoryId(generation, key, third, 0);
        QCOMPARE(chat.historySource().rows().first().committedRevisionId, qint64(0));

        quint64 replay = 999;
        QCOMPARE(chat.appendMessage(edit, &replay), key);
        QCOMPARE(replay, quint64(0));
        QCOMPARE(chat.historySource().rows().first().message.messageId(), QStringLiteral("edit-2"));
        chat.confirmHistoryId(generation, key, third, 102);
        QCOMPARE(chat.historySource().rows().first().committedRevisionId, qint64(102));
    }

    void boundedHistoryRestoresEvictedPayloadAndSearchesIt()
    {
        MamChatWidget chat;
        chat.resize(400, 250);
        chat.setHistoryLoading(true);
        QHash<qint64, MessageView> stored;
        int maxBatch = 0;
        chat.setHistoryPayloadLoader([&](const QList<qint64> &ids, MamChatWidget::PayloadResult done) {
            maxBatch = qMax(maxBatch, int(ids.size()));
            QHash<qint64, MessageView> result;
            for (auto id : ids)
                if (stored.contains(id))
                    result.insert(id, stored.value(id));
            QTimer::singleShot(0, &chat, [done, result] { done(result, true); });
        });
        for (int i = 1; i <= 400; ++i) {
            auto view = message(QString::number(i), i == 1 ? QStringLiteral("unique needle")
                                                          : QStringLiteral("ordinary text"), i);
            if (i == 1) {
                view.setForwardSource("  unique needle  ");
                ChatReply quote;
                quote.author = "Forwarded from Alice";
                quote.text = "hello";
                quote.contentFingerprint = "same multilingual quote";
                view.setForwardedQuote(quote);
            }
            stored.insert(i, view);
            quint64 revision = 0;
            const auto key = chat.appendMessage(view, &revision);
            chat.confirmHistoryId(chat.historyGeneration(), key, revision, i);
        }
        chat.show();
        chat.setHistoryLoading(false);
        chat.scrollToEnd();
        QTRY_VERIFY(chat.historySource().rows().first().payloadEvicted);
        auto translated = stored[1].forwardedQuote();
        translated.author = "Transmis par Alice";
        translated.text = "bonjour";
        stored[1].setForwardedQuote(translated);
        QVERIFY(chat.residentMessageCount() <= MamChatWidget::RecentPayloadLimit + chat.materializationLimit() + 20);
        QCOMPARE(chat.messageCount(), 400);
        QCOMPARE(chat.itemCount(), 400);
        QSignalSpy found(&chat, &MamChatWidget::textSearchCompleted);
        QVERIFY(chat.findText(QStringLiteral("unique needle"), false, false, true, true));
        QTRY_VERIFY(!found.isEmpty());
        QVERIFY(found.last().first().toBool());
        QCOMPARE(chat.currentSearchIndex(), 0);
        QTRY_VERIFY(!chat.historySource().rows().first().payloadEvicted);
        QCOMPARE(chat.historySource().rows().first().message.text(), QStringLiteral("unique needle"));
        QCOMPARE(chat.historySource().rows().first().message.forwardSource(), QString("  unique needle  "));
        QCOMPARE(chat.historySource().rows().first().message.forwardedQuote().text, QString("bonjour"));
        QVERIFY(maxBatch <= 40);
        chat.clearTextSearch();
        chat.scrollToEnd();
        QTRY_VERIFY(chat.historySource().rows().first().payloadEvicted);
        chat.scrollToIndex(0);
        QTRY_VERIFY(!chat.historySource().rows().first().payloadEvicted);
        QCOMPARE(chat.itemCount(), 400);
    }

    void selectionCopiesEvictedRowsInBoundedBatches()
    {
        MamChatWidget chat;
        chat.setHistoryLoading(true);
        QHash<qint64, MessageView> stored;
        int reads = 0;
        int peak = 0;
        chat.setHistoryPayloadLoader([&](const QList<qint64> &ids, MamChatWidget::PayloadResult done) {
            ++reads;
            peak = qMax(peak, chat.residentMessageCount());
            QHash<qint64, MessageView> result;
            for (auto id : ids)
                result.insert(id, stored.value(id));
            QTimer::singleShot(0, &chat, [done, result] { done(result, true); });
        });
        for (int i = 1; i <= 340; ++i) {
            auto view = message(QString::number(i), QStringLiteral("copy-row-%1").arg(i), i);
            stored.insert(i, view);
            quint64 revision = 0;
            const auto key = chat.appendMessage(view, &revision);
            chat.confirmHistoryId(chat.historyGeneration(), key, revision, i);
        }
        chat.setHistoryLoading(false);
        chat.selectMessageRange(0, 339);
        QTRY_VERIFY(chat.historySource().rows().first().payloadEvicted);
        QCOMPARE(chat.selectedMessageCount(), 340);
        QApplication::clipboard()->clear();
        chat.copySelectedMessages();
        QTRY_VERIFY(QApplication::clipboard()->text().contains(QStringLiteral("copy-row-340")));
        const auto copied = QApplication::clipboard()->text();
        QCOMPARE(copied.count(QStringLiteral("copy-row-")), 340);
        QVERIFY(!copied.contains(QStringLiteral("\n\n")));
        QCOMPARE(chat.selectedMessageCount(), 0);
        QVERIFY(copied.indexOf(QStringLiteral("copy-row-1")) < copied.indexOf(QStringLiteral("copy-row-340")));
        QVERIFY(reads >= 6);
        QVERIFY(peak <= MamChatWidget::RecentPayloadLimit + MamHistorySource::MaxRequestEvents + 4);
        QTRY_VERIFY(chat.historySource().rows().first().payloadEvicted);
    }

    void latestSearchReplacesDeferredReadsAndClearRetiresOldCallbacks()
    {
        MamChatWidget chat;
        chat.setHistoryLoading(true);
        QList<MamChatWidget::PayloadResult> callbacks;
        QHash<qint64, MessageView> stored;
        QList<qint64> requested;
        chat.setHistoryPayloadLoader([&](const QList<qint64> &ids, MamChatWidget::PayloadResult done) {
            requested = ids;
            callbacks.append(std::move(done));
        });
        for (int i = 1; i <= 160; ++i) {
            auto view = message(QString::number(i), QStringLiteral("search-row-%1").arg(i), i);
            stored.insert(i, view);
            quint64 revision = 0;
            const auto key = chat.appendMessage(view, &revision);
            chat.confirmHistoryId(chat.historyGeneration(), key, revision, i);
        }
        chat.setHistoryLoading(false);
        QTRY_VERIFY(chat.historySource().rows().first().payloadEvicted);
        QVERIFY(chat.findText(QStringLiteral("obsolete"), false, false, true, true));
        QVERIFY(chat.findText(QStringLiteral("also obsolete"), false, false, true, true));
        QVERIFY(chat.findText(QStringLiteral("search-row-1"), false, false, true, true));
        QCOMPARE(callbacks.size(), 1);
        QHash<qint64, MessageView> batch;
        for (auto id : requested)
            batch.insert(id, stored.value(id));
        auto first = callbacks.takeFirst();
        first(batch, true);
        QTRY_COMPARE(chat.currentSearchIndex(), 0);

        chat.clearTextSearch();
        chat.scrollToEnd();
        QTRY_VERIFY(chat.historySource().rows().first().payloadEvicted);
        QVERIFY(chat.findText(QStringLiteral("search-row-1"), false, false, true, true));
        QVERIFY(!callbacks.isEmpty());
        auto stale = callbacks.takeFirst();
        chat.clearMessages();
        chat.appendMessage(message(QStringLiteral("new-generation"), QStringLiteral("new"), 401));
        stale(batch, true);
        QCOMPARE(chat.messageCount(), 1);
        QCOMPARE(chat.historySource().rows().first().message.text(), QStringLiteral("new"));
        QCOMPARE(chat.currentSearchIndex(), -1);
    }

    void sessionOnlyHistoryDoesNotRetainOldMessagesOrReadStorage()
    {
        MamChatWidget chat;
        chat.resize(380, 200);
        int reads = 0;
        chat.setHistoryPayloadLoader([&](const QList<qint64> &, MamChatWidget::PayloadResult done) {
            ++reads;
            done({}, false);
        });
        chat.setHistoryLoading(true);
        for (int i = 1; i <= 500; ++i) {
            quint64 revision = 0;
            const auto key = chat.appendMessage(message(QString::number(i), QStringLiteral("session only"), i), &revision);
            chat.confirmHistoryId(chat.historyGeneration(), key, revision, 0, true);
        }
        chat.setHistoryLoading(false);
        chat.show();
        chat.scrollToEnd();
        QTRY_VERIFY(chat.messageCount() <= MamChatWidget::RecentPayloadLimit + chat.materializationLimit() + 10);
        QCOMPARE(chat.residentMessageCount(), chat.messageCount());
        QCOMPARE(reads, 0);
        QCOMPARE(chat.historySource().rows().last().message.messageId(), QStringLiteral("500"));
        QCOMPARE(chat.itemCount(), chat.messageCount());
    }

    void nativeSearchNavigatesLoadedModelRows()
    {
        MamChatWidget list;
        list.resize(400, 200);
        list.setHistoryLoading(true);
        list.appendMessage(message(QStringLiteral("one"), QStringLiteral("needle one needle"), 1));
        list.appendMessage(message(QStringLiteral("two"), QStringLiteral("unrelated"), 2));
        list.appendMessage(message(QStringLiteral("three"), QStringLiteral("Needle three"), 3));
        list.show();
        list.setHistoryLoading(false);
        list.scrollToIndex(0);
        QCoreApplication::processEvents();

        QVERIFY(list.findText(QStringLiteral("needle"), false, false, true));
        QCOMPARE(list.currentSearchIndex(), 0);
        QVERIFY(list.findText(QStringLiteral("needle")));
        QCOMPARE(list.currentSearchIndex(), 0); // Second occurrence in the first row.
        QVERIFY(list.findText(QStringLiteral("needle")));
        QCOMPARE(list.currentSearchIndex(), 2);
        QVERIFY(list.findText(QStringLiteral("needle")));
        QCOMPARE(list.currentSearchIndex(), 0); // Wrap forward.
        QVERIFY(list.findText(QStringLiteral("needle"), true));
        QCOMPARE(list.currentSearchIndex(), 2); // Wrap backward.

        QVERIFY(list.findText(QStringLiteral("needle"), false, true, true));
        QCOMPARE(list.currentSearchIndex(), 0);
        QVERIFY(list.findText(QStringLiteral("needle"), false, true));
        QCOMPARE(list.currentSearchIndex(), 0);
        QVERIFY(list.findText(QStringLiteral("needle"), false, true));
        QCOMPARE(list.currentSearchIndex(), 0); // Uppercase occurrence is not a match.
        QVERIFY(!list.findText(QStringLiteral("absent"), false, false, true));
        QCOMPARE(list.currentSearchIndex(), -1);
        list.clearTextSearch();
        QCOMPARE(list.currentSearchIndex(), -1);
    }

    void nativeSearchFindsEvictedRowsWithoutRenderingAllMessages()
    {
        MamChatWidget list;
        list.resize(380, 190);
        list.setHistoryLoading(true);
        for (int i = 0; i < 80; ++i) {
            const QString body = i == 3 ? QStringLiteral("unique early match") : QStringLiteral("Ordinary message");
            list.appendMessage(message(QString::number(i), body, i));
        }
        list.show();
        list.setHistoryLoading(false);
        list.scrollToIndex(79);
        QCoreApplication::processEvents();

        QVERIFY(list.findText(QStringLiteral("unique early match"), false, false, true));
        QCOMPARE(list.currentSearchIndex(), 3);
        list.clearMessages();
        QCOMPARE(list.currentSearchIndex(), -1);
    }


    void nativeSearchCacheIsBoundedAndEvictedTextIsRecoverable()
    {
        MamChatWidget list;
        list.setHistoryLoading(true);
        const QString payload(8192, QLatin1Char('x'));
        for (int i = 0; i < 160; ++i) {
            const QString body = (i == 0 ? QStringLiteral("first unique needle ") : QString()) + payload;
            list.appendMessage(message(QString::number(i), body, i));
        }
        const auto firstKey = list.items_.first().key;
        for (const auto &row : list.items_)
            QVERIFY(!list.searchablePlainText(row).isEmpty());
        QVERIFY(list.searchPlainTextCache_.totalCost() <= MamChatWidget::SearchCacheBudget);
        QVERIFY(!list.searchPlainTextCache_.contains(firstKey));
        QVERIFY(list.searchablePlainText(list.items_.first()).contains(QStringLiteral("first unique needle")));
        QVERIFY(list.searchPlainTextCache_.contains(firstKey));
        QCOMPARE(list.messageCount(), 160);
        // Oversized derived text is searchable but must not displace the
        // entire cache or leave a dangling reference after a failed insert.
        MamChatWidget::Row huge { QStringLiteral("oversized"),
            message(QStringLiteral("oversized"), QString(MamChatWidget::SearchCacheBudget / 2 + 1, QLatin1Char('z')), 161),
            {}, {} };
        const auto costBefore = list.searchPlainTextCache_.totalCost();
        QVERIFY(list.searchablePlainText(huge).size() > MamChatWidget::SearchCacheBudget / 2);
        QCOMPARE(list.searchPlainTextCache_.totalCost(), costBefore);
        QVERIFY(!list.searchPlainTextCache_.contains(huge.key));
        list.clearMessages();
        QCOMPARE(list.searchPlainTextCache_.size(), 0);
    }

    void nativeSearchCacheInvalidatesOnCorrectionRetractionAndClear()
    {
        MamChatWidget list;
        list.resize(380, 200);
        list.setHistoryLoading(true);
        list.appendMessage(message(QStringLiteral("original"), QStringLiteral("obsolete needle"), 1));
        list.show();
        list.setHistoryLoading(false);
        QVERIFY(list.findText(QStringLiteral("obsolete"), false, false, true));
        QCOMPARE(list.currentSearchIndex(), 0);

        auto corrected = message(QStringLiteral("edited"), QStringLiteral("updated needle"), 2);
        corrected.setReplaceId(QStringLiteral("original"));
        list.appendMessage(corrected);
        QCOMPARE(list.messageCount(), 1);
        QVERIFY(!list.findText(QStringLiteral("obsolete"), false, false, true));
        QVERIFY(list.findText(QStringLiteral("updated"), false, false, true));

        MessageView retraction(MessageView::MessageRetraction);
        retraction.setRetractionId(QStringLiteral("edited"));
        list.appendMessage(retraction);
        QVERIFY(!list.findText(QStringLiteral("updated"), false, false, true));

        list.clearMessages();
        list.appendMessage(message(QStringLiteral("original"), QStringLiteral("new session"), 3));
        QVERIFY(!list.findText(QStringLiteral("obsolete"), false, false, true));
        QVERIFY(list.findText(QStringLiteral("new session"), false, false, true));
    }


    void nativeUnreadBoundaryFollowsModelRowsAndClearsWithChat()
    {
        MamChatWidget chat;
        chat.resize(430, 260);
        chat.setHistoryLoading(true);
        chat.appendMessage(message(QStringLiteral("a"), QStringLiteral("Before"), 1));
        chat.appendMessage(message(QStringLiteral("b"), QStringLiteral("Boundary"), 2));
        chat.show();
        QTRY_VERIFY(chat.itemWidget(1));
        chat.markUnreadBoundary();
        QTRY_VERIFY(chat.itemWidget(1)->property("_psiMamUnreadBoundary").toBool());
        QVERIFY(chat.itemWidget(1)->property("_psiMamUnreadBoundaryFallback").toBool());

        chat.appendMessage(message(QStringLiteral("c"), QStringLiteral("After"), 3));
        QTRY_VERIFY(chat.itemWidget(2));
        QVERIFY(chat.itemWidget(1)->property("_psiMamUnreadBoundary").toBool());
        QVERIFY(!chat.itemWidget(2)->property("_psiMamUnreadBoundary").toBool());

        chat.markUnreadBoundary();
        // LongListWidget may rebuild materialized rows on its next layout pass.
        QTRY_VERIFY(chat.itemWidget(1) && !chat.itemWidget(1)->property("_psiMamUnreadBoundary").toBool());
        QTRY_VERIFY(chat.itemWidget(2) && chat.itemWidget(2)->property("_psiMamUnreadBoundary").toBool());
        chat.clearMessages();
        chat.appendMessage(message(QStringLiteral("fresh"), QStringLiteral("New conversation"), 4));
        QTRY_VERIFY(chat.itemWidget(0));
        QVERIFY(!chat.itemWidget(0)->property("_psiMamUnreadBoundary").toBool());
    }


    void dateSeparatorsFollowCalendarDaysAndThemePlacement()
    {
        MamChatWidget chat;
        chat.resize(460, 420);
        chat.setHistoryLoading(true);
        chat.setInformationalColor(QColor("#606060"));
        auto first = message(QStringLiteral("day1"), QStringLiteral("First day"), 0);
        auto sameDay = message(QStringLiteral("day1b"), QStringLiteral("Same day"), 60);
        auto nextDay = message(QStringLiteral("day2"), QStringLiteral("Next day"), 86400);
        chat.appendMessage(first);
        chat.appendMessage(sameDay);
        chat.appendMessage(nextDay);
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0) && chat.itemWidget(1) && chat.itemWidget(2));
        QVERIFY(chat.itemWidget(0)->property("_psiMamDateBoundary").toBool());
        QVERIFY(!chat.itemWidget(1)->property("_psiMamDateBoundary").toBool());
        QVERIFY(chat.itemWidget(2)->property("_psiMamDateBoundary").toBool());
        QVERIFY(chat.itemWidget(0)->property("_psiMamDateSeparatorFallback").toBool());
        auto *classicDate = chat.itemWidget(0)->findChild<QLabel *>(QStringLiteral("mamDateSeparator"));
        QVERIFY(classicDate);
        QCOMPARE(classicDate->foregroundRole(), QPalette::Text);
        QCOMPARE(classicDate->palette().color(QPalette::Text), QColor("#606060"));
        QVERIFY(!chat.itemWidget(1)->findChild<QLabel *>(QStringLiteral("mamDateSeparator")));
        QCOMPARE(chat.itemWidget(2)->findChild<QLabel *>(QStringLiteral("mamDateSeparator"))->text(),
                 QLocale().toString(nextDay.dateTime().toLocalTime().date(), QLocale::LongFormat));

        // The built-in Bubble theme consumes the same semantic part inside a
        // centred, tailless date bubble (never a separate timeline item).
        chat.setTheme(NativeChatThemes::instance()->theme(QStringLiteral("bubble")));
        QTRY_VERIFY(chat.itemWidget(2) && chat.itemWidget(2)->findChild<QWidget *>(QStringLiteral("mamBubbleDateRow")));
        QVERIFY(!chat.itemWidget(2)->property("_psiMamDateSeparatorFallback").toBool());
        auto *bubbleDate = chat.itemWidget(2)->findChild<QLabel *>(QStringLiteral("mamDateSeparator"));
        QVERIFY(bubbleDate);
        QCOMPARE(bubbleDate->foregroundRole(), QPalette::HighlightedText);
        QCOMPARE(bubbleDate->palette().color(QPalette::HighlightedText),
                 chat.viewport()->palette().color(QPalette::HighlightedText));
        QCOMPARE(bubbleDate->palette().color(QPalette::Text), QColor("#606060"));
        auto *dateBubble = chat.itemWidget(2)->findChild<QWidget *>(QStringLiteral("mamDateBubble"));
        QVERIFY(dateBubble);
        QCOMPARE(dateBubble->property("radius").toInt(), 14);
        // A settings change recolors existing date bubbles without rebuilding rows.
        QWidget *bubbleRow = chat.itemWidget(2);
        chat.setInformationalColor(QColor("#bbbbbb"));
        QCOMPARE(chat.itemWidget(2), bubbleRow);
        QCOMPARE(bubbleDate->palette().color(QPalette::Text), QColor("#bbbbbb"));
        QCOMPARE(bubbleDate->palette().color(bubbleDate->foregroundRole()),
                 chat.viewport()->palette().color(QPalette::HighlightedText));

        // Prepending a same-day page moves the opening divider to the newly
        // inserted row, without leaving a duplicate on the old first row.
        auto earlier = message(QStringLiteral("earlier"), QStringLiteral("Earlier"), -3600);
        QCOMPARE(chat.prependArchivePage({ qMakePair(QStringLiteral("archive-earlier"), earlier) }), 1);
        QTRY_VERIFY(chat.itemWidget(0) && chat.itemWidget(1) && chat.itemWidget(3));
        QTRY_VERIFY(chat.itemWidget(0)->property("_psiMamDateBoundary").toBool());
        QTRY_VERIFY(!chat.itemWidget(1)->property("_psiMamDateBoundary").toBool());
        auto *oldDivider = chat.itemWidget(1)->findChild<QLabel *>(QStringLiteral("mamDateSeparator"));
        QVERIFY(oldDivider && !oldDivider->isVisible());
        QVERIFY(chat.itemWidget(3)->property("_psiMamDateBoundary").toBool());

        // Description themes may position the date slot themselves.
        NativeChatTheme described;
        described.id = QStringLiteral("test-date-slot");
        described.layoutSpec = QStringLiteral(
            R"({"direction":"vertical","items":["dateSeparator","body"]})");
        chat.setTheme(described);
        QTRY_VERIFY(chat.itemWidget(0) && !chat.itemWidget(0)->property("_psiMamDateSeparatorFallback").toBool());
        QVERIFY(chat.itemWidget(0)->findChild<QLabel *>(QStringLiteral("mamDateSeparator")));
    }

    void emptyMucTracksUnreadBeforeItsFirstLiveMessage()
    {
        MamChatWidget chat;
        chat.setGroupChat(true);
        chat.setHistoryLoading(true);
        chat.markUnreadBoundary(); // No row exists yet.
        QCOMPARE(chat.unreadIncomingCount(), 0);
        QVERIFY(!chat.hasUnreadTail());

        chat.appendMessage(message(QStringLiteral("first"), QStringLiteral("Hello"), 1));
        QCOMPARE(chat.unreadIncomingCount(), 1);
        QVERIFY(chat.hasUnreadTail());

        // Changing to a real row boundary resets the unread model.
        chat.markUnreadBoundary();
        QCOMPARE(chat.unreadIncomingCount(), 0);
        chat.clearMessages();
        QVERIFY(!chat.hasUnreadTail());
        QCOMPARE(chat.unreadIncomingCount(), 0);
    }

    void displayedSyncUsesServerIdsAndOnlyAdvances()
    {
        MamChatWidget chat;
        chat.setGroupChat(true);
        chat.markUnreadBoundary();
        auto first = message("sender-1", "first", 1);
        first.setDisplayedSyncId("room-1");
        first.setAlert();
        auto second = message("sender-2", "second", 2);
        second.setDisplayedSyncId("room-2");
        auto own = message("sender-3", "own", 3, true);
        own.setDisplayedSyncId("room-3");
        chat.appendMessage(first);
        chat.appendMessage(second);
        chat.appendMessage(own);
        QCOMPARE(chat.unreadIncomingCount(), 2);
        QCOMPARE(chat.unreadIncomingAlertCount(), 1);
        QVERIFY(!chat.applyDisplayedSync({"sender-1", "unknown"}));
        QCOMPARE(chat.unreadIncomingCount(), 2);
        QVERIFY(chat.applyDisplayedSync({"room-1"}));
        QCOMPARE(chat.unreadIncomingCount(), 1);
        QCOMPARE(chat.unreadIncomingAlertCount(), 0);
        QVERIFY(!chat.applyDisplayedSync({"room-1"}));
        QCOMPARE(chat.unreadIncomingCount(), 1);
        QVERIFY(chat.applyDisplayedSync({"room-3"}));
        QCOMPARE(chat.unreadIncomingCount(), 0);
        QVERIFY(!chat.applyDisplayedSync({"room-2"}));
        QCOMPARE(chat.unreadIncomingCount(), 0);
        QVERIFY(!chat.hasUnreadTail());
    }

    void activeRoomAtTailRechecksUnreadWithoutScrolling()
    {
        MamChatWidget chat;
        chat.setGroupChat(true);
        chat.setHistoryLoading(true);
        chat.resize(440, 260);
        chat.appendMessage(message(QStringLiteral("before"), QStringLiteral("Already read"), 1));
        chat.show();
        chat.activateWindow();
        QTRY_VERIFY(chat.isActiveWindow());
        QTRY_VERIFY(chat.isAtEnd());
        chat.markUnreadBoundary();

        // A different active window models a room minimized into the tray.
        // The room remains visible geometrically and attached to the tail.
        QWidget other;
        other.show();
        other.activateWindow();
        QTRY_VERIFY(!chat.isActiveWindow());

        chat.appendMessage(message(QStringLiteral("new"), QStringLiteral("Unread while inactive"), 2));
        QCOMPARE(chat.unreadIncomingCount(), 1);
        QVERIFY(chat.hasUnreadTail());
        QVERIFY(chat.isAtEnd());

        chat.activateWindow();
        QTRY_VERIFY(chat.isActiveWindow());
        // GCMainDlg::activated() calls this without moving the scrollbar.
        chat.refreshVisibleUnreadState();
        QCOMPARE(chat.unreadIncomingCount(), 0);
        QVERIFY(!chat.hasUnreadTail());
    }

    void unreadEdgeBadgeCountsOnlyUnseenIncomingMessages()
    {
        MamChatWidget chat;
        chat.setHistoryLoading(true);
        chat.appendMessage(message(QStringLiteral("seen"), QStringLiteral("Seen")));
        chat.markUnreadBoundary();
        QCOMPARE(chat.property("mattermostOverlayBottomBadgeText").toString(), QString());

        chat.appendMessage(message(QStringLiteral("incoming1"), QStringLiteral("First"), 1));
        chat.appendMessage(message(QStringLiteral("local"), QStringLiteral("Sent"), 2, true));
        MessageView notice(MessageView::Status);
        notice.setPlainText(QStringLiteral("Notice"));
        notice.setDateTime(message(QStringLiteral("notice"), {}, 3).dateTime());
        chat.appendMessage(notice);
        chat.appendMessage(message(QStringLiteral("incoming2"), QStringLiteral("Second"), 4));
        QCOMPARE(chat.property("mattermostOverlayBottomBadgeText").toString(), QStringLiteral("2"));

        // Loading old history and inserting own messages does not inflate the
        // count or change the reference boundary.
        auto older = message(QStringLiteral("older"), QStringLiteral("Archived"), -3600);
        older.setHistoryId(10);
        QCOMPARE(chat.prependArchivePage({ qMakePair(QStringLiteral("old-archive"), older) }), 1);
        QCOMPARE(chat.property("mattermostOverlayBottomBadgeText").toString(), QStringLiteral("2"));

        chat.markUnreadBoundary();
        QCOMPARE(chat.property("mattermostOverlayBottomBadgeText").toString(), QString());
        chat.appendMessage(message(QStringLiteral("incoming3"), QStringLiteral("Third"), 5));
        QCOMPARE(chat.property("mattermostOverlayBottomBadgeText").toString(), QStringLiteral("1"));
        chat.clearMessages();
        QCOMPARE(chat.property("mattermostOverlayBottomBadgeText").toString(), QString());
    }

    void edgeNavigationGuardImmediatelyDismissesMessageActions()
    {
        MamChatWidget chat;
        chat.resize(460, 200);
        chat.setHistoryLoading(true);
        auto first = message(QStringLiteral("first"), QStringLiteral("First message"), 0, true);
        first.setReactionTargetId(QStringLiteral("first-reaction"));
        first.setRetractionTargetId(QStringLiteral("first"));
        chat.appendMessage(first);
        for (int i = 1; i < 20; ++i)
            chat.appendMessage(message(QStringLiteral("more-%1").arg(i),
                                       QStringLiteral("Message %1").arg(i), i));
        Mattermost::OverlayScrollBarManager::attach(chat);
        chat.show();
        chat.scrollToIndex(0);
        QTRY_VERIFY(chat.itemWidget(0));
        auto *guard = chat.findChild<QWidget *>(QStringLiteral("mattermostOverlayScrollToEndGuard"));
        auto *button = chat.findChild<QToolButton *>(
            QStringLiteral("mattermostOverlayScrollToEndButton"));
        QVERIFY(guard && button);
        auto *overlay = chat.findChild<QScrollBar *>(QStringLiteral("mattermostOverlayVerticalScrollBar"));
        QVERIFY(overlay);
        enterWidget(overlay);
        QTRY_VERIFY(guard->isVisible() && button->isVisible());

        auto *row = chat.itemWidget(0);
        QCursor::setPos(row->mapToGlobal(QPoint(5, 5)));
        QEvent enter(QEvent::Enter);
        QApplication::sendEvent(row, &enter);
        auto *actions = chat.findChild<QFrame *>(QStringLiteral("mamMessageActions"));
        QTRY_VERIFY(actions && actions->isVisible());
        QApplication::sendEvent(guard, &enter);
        QVERIFY(!actions->isVisible());
    }

    void unreadSeparatorUsesOneFrameForFallbackAndThemePlacement()
    {
        MamChatWidget chat;
        chat.resize(450, 240);
        chat.setHistoryLoading(true);
        chat.appendMessage(message(QStringLiteral("before"), QStringLiteral("First"), 1));
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        chat.markUnreadBoundary();

        // Unmodified themes arrange the same QFrame beneath their content.
        QTRY_VERIFY(chat.itemWidget(0) && chat.itemWidget(0)->property("_psiMamUnreadBoundaryFallback").toBool());
        auto *fallback = chat.itemWidget(0)->findChild<QFrame *>(QStringLiteral("mamUnreadSeparator"));
        QVERIFY(fallback);
        QTRY_VERIFY(!fallback->isHidden());
        auto *layout = chat.itemWidget(0)->layout();
        QVERIFY(layout);
        // The first row now also carries the automatic date divider above
        // the renderer; unread remains the final fallback widget below it.
        QCOMPARE(layout->count(), 3);
        QCOMPARE(layout->itemAt(2)->widget(), static_cast<QWidget *>(fallback));
        QTRY_VERIFY(fallback->height() >= 4);
        QCOMPARE(fallback->width(), chat.itemWidget(0)->width());

        // A description-only theme can position the separator as a slot.
        NativeChatTheme theme;
        theme.id         = QStringLiteral("test-unread-slot");

        theme.layoutSpec = QStringLiteral(
            R"({"direction":"vertical","items":["body","unreadSeparator"]})");
        chat.setTheme(theme);
        QTRY_VERIFY(chat.itemWidget(0) && !chat.itemWidget(0)->property("_psiMamUnreadBoundaryFallback").toBool());
        auto *placed = chat.itemWidget(0)->findChild<QFrame *>(QStringLiteral("mamUnreadSeparator"));
        QVERIFY(placed);
        QVERIFY(!placed->isHidden());
        QVERIFY(placed->height() >= 4);
        QCOMPARE(chat.itemWidget(0)->findChildren<QFrame *>(QStringLiteral("mamUnreadSeparator")).size(), 1);

        // Bubble places the rule in its own layout, underneath the bubble.
        theme = NativeChatThemes::instance()->theme(QStringLiteral("bubble"));
        theme.id = QStringLiteral("test-unread-bubble");
        chat.setTheme(theme);
        QTRY_VERIFY(chat.itemWidget(0)
                    && chat.itemWidget(0)->findChild<QWidget *>(QStringLiteral("mamBubbleUnreadDivider")));
        auto *row = chat.itemWidget(0);
        QVERIFY(!row->property("_psiMamUnreadBoundaryFallback").toBool());
        auto *container = row->findChild<QWidget *>(QStringLiteral("mamBubbleUnreadDivider"));
        placed = container->findChild<QFrame *>(QStringLiteral("mamUnreadSeparator"));
        QVERIFY(placed && !placed->isHidden());

        // Replacing the boundary removes the previous renderer's decoration.
        chat.appendMessage(message(QStringLiteral("after"), QStringLiteral("Second"), 2));
        chat.markUnreadBoundary();
        QTRY_VERIFY(chat.itemWidget(1) && chat.itemWidget(0)
                    && chat.itemWidget(1)->findChild<QWidget *>(QStringLiteral("mamBubbleUnreadDivider"))
                    && !chat.itemWidget(0)->property("_psiMamUnreadBoundary").toBool());
        QVERIFY(!chat.itemWidget(0)->findChild<QFrame *>(QStringLiteral("mamUnreadSeparator")));
        QVERIFY(!chat.itemWidget(1)->property("_psiMamUnreadBoundaryFallback").toBool());
        QVERIFY(chat.itemWidget(1)->findChild<QFrame *>(QStringLiteral("mamUnreadSeparator")));
    }

    void nativeSelectionCopyWorksWithoutFocusOnMessageText()
    {
        MamChatWidget chat;
        chat.resize(450, 260);
        chat.setHistoryLoading(true);
        chat.appendMessage(message(QStringLiteral("copy"), QStringLiteral("Copy this text"), 1));
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        auto *body = chat.itemWidget(0)->findChild<ChatMessageText *>(QStringLiteral("mamBody"));
        QVERIFY(body);

        QVERIFY(!chat.copyCurrentTextSelection());
        QTextCursor selection = body->textCursor();
        selection.setPosition(0);
        selection.setPosition(4, QTextCursor::KeepAnchor);
        body->setTextCursor(selection);
        QVERIFY(chat.copyCurrentTextSelection());
        QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("Copy"));

        body->setTextCursor(QTextCursor(body->document()));
        chat.selectMessageRange(0, 0);
        QVERIFY(chat.copyCurrentTextSelection());
        QVERIFY(QApplication::clipboard()->text().contains(QStringLiteral("Copy this text")));
        chat.cancelMessageSelection();
    }

    void nativeOwnMessageContextMenuOffersCorrection()
    {
        MamChatWidget chat;
        chat.resize(440, 230);
        chat.setHistoryLoading(true);
        chat.appendMessage(message(QStringLiteral("mine"), QStringLiteral("Original message"), 1, true));
        chat.show();
        QTRY_VERIFY(chat.itemWidget(0));
        QWidget *row = chat.itemWidget(0);
        QContextMenuEvent event(QContextMenuEvent::Mouse, QPoint(3, 3), row->mapToGlobal(QPoint(3, 3)));
        QApplication::sendEvent(row, &event);
        auto *menu = chat.findChild<QMenu *>(QStringLiteral("mamMessageContextMenu"));
        QVERIFY(menu);
        auto *action = menu->findChild<QAction *>(QStringLiteral("mamEditMessage"));
        QVERIFY(action);
        QSignalSpy corrected(&chat, &MamChatWidget::editMessageRequested);
        action->trigger();
        QCOMPARE(corrected.size(), 1);
        QCOMPARE(corrected.first().at(0).toString(), QStringLiteral("mine"));
        QCOMPARE(corrected.first().at(1).toString(), QStringLiteral("Original message"));
        delete menu;
    }

};

QTEST_MAIN(MamChatWidgetTest)
#include "MamChatWidgetTest.moc"
