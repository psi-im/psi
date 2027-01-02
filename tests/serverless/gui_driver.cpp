// SPDX-License-Identifier: GPL-2.0-or-later
// Test-only style plugin: exercises the real application without production test hooks.
#include "../../src/contactlistmodel.h"
#include <QApplication>
#include <QClipboard>
#include <QImage>
#include <QAbstractScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QScreen>
#include <QAction>
#include <QContextMenuEvent>
#include <QMenu>
#include <QCheckBox>
#include <QSignalBlocker>
#include <QComboBox>
#include <QElapsedTimer>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QMessageBox>
#include <QTreeWidget>
#include <QUrl>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QListView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProxyStyle>
#include <QPushButton>
#include <QRadioButton>
#include <QStyleFactory>
#include <QStylePlugin>
#include <QTabWidget>
#include <QTextEdit>
#include <QTextCursor>
#include <QTextDocument>
#include <QTimer>
#include <QToolButton>
#include <QTreeView>
#include <QSplitter>
#include <QtTest>

class Driver : public QObject {
public:
    QTimer            timer;
    QElapsedTimer     elapsed;
    int               stage   = 0;
    bool              bounced = false;
    bool              checkedOtrSettings = false;
    bool              sentOtrReply = false;
    bool              tracedOxDraft = false;
    qint64            oxDraftStarted = -1;
    int               historySent = 0;
    QString           historyAnchor;
    QString           lastRestartUiStatus;
    qint64            deletionStarted = -1;
    qint64            restartOnlineSince = -1;
    QPointer<QWidget> options, chat, rosterChat, fileRoom;
    explicit Driver(QObject *parent) : QObject(parent)
    {
        elapsed.start();
        QObject::connect(&timer, &QTimer::timeout, this, [this] { step(); });
        timer.start(50);
    }
    QString otrRenderedMessages() const
    {
        QStringList messages;
        if (chat) {
            for (auto *text : chat->findChildren<QTextEdit *>()) {
                if (text->isReadOnly() && text->inherits("ChatMessageText"))
                    messages.append(text->toPlainText());
            }
        }
        return messages.join(QLatin1Char('\n'));
    }
    void fail(const char *why)
    {
        if (stage == 5 && qEnvironmentVariableIsSet("PSI_UI_OTR_TEST"))
            qCritical().noquote() << "UI-PROBE OTR RENDERED:" << otrRenderedMessages();
        if (stage == 7) {
            auto *status = options ? options->findChild<QLabel *>("serverlessStatus") : nullptr;
            auto *enabled = options ? options->findChild<QCheckBox *>("serverlessEnabled") : nullptr;
            const QString label = status ? status->text() : QStringLiteral("<missing>");
            qCritical("UI-PROBE RESTART-DIAG: checkbox=%d status=%s elapsedMs=%lld",
                      enabled ? int(enabled->isChecked()) : -1, qPrintable(label),
                      static_cast<long long>(elapsed.elapsed()));
        }
        qCritical("UI-PROBE FAIL: %s stage=%d", why, stage);
        timer.stop();
        QApplication::exit(2);
    }
    bool contains(const QAbstractItemModel *model, const QModelIndex &parent, const QString &text, int depth = 0)
    {
        if (depth > 4)
            return false;
        for (int row = 0; row < model->rowCount(parent); ++row) {
            auto index = model->index(row, 0, parent);
            if (model->data(index).toString().contains(text))
                return true;
            if (contains(model, index, text, depth + 1))
                return true;
        }
        return false;
    }
    QModelIndex findPeer(const QAbstractItemModel *model, const QModelIndex &parent = {}, int depth = 0)
    {
        if (depth > 4)
            return {};
        for (int row = 0; row < model->rowCount(parent); ++row) {
            const auto index = model->index(row, 0, parent);
            if (model->data(index).toString() == qEnvironmentVariable("PSI_UI_PEER_NAME", "UI Test Peer"))
                return index;
            const auto child = findPeer(model, index, depth + 1);
            if (child.isValid())
                return child;
        }
        return {};
    }
    bool checkOtrSettings(QWidget *dialog)
    {
        for (auto *list : dialog->findChildren<QListWidget *>()) {
            for (int row = 0; row < list->count(); ++row) {
                if (list->item(row)->data(Qt::UserRole).toString() == "security")
                    list->setCurrentRow(row);
            }
        }
        for (auto *tabs : dialog->findChildren<QTabWidget *>()) {
            QWidget *otr = nullptr;
            bool omemo = false;
            for (int index = 0; index < tabs->count(); ++index) {
                auto *page = tabs->widget(index);
                const auto id = page->property("encryptionMethodId").toString();
                if (id == "otr") {
                    otr = page;
                    tabs->setCurrentIndex(index);
                } else if (id == "omemo") {
                    omemo = true;
                }
            }
            if (!otr || !omemo)
                continue;
            QRadioButton *disable = nullptr;
            QRadioButton *manual = nullptr;
            QRadioButton *automatic = nullptr;
            for (auto *radio : otr->findChildren<QRadioButton *>()) {
                if (radio->text() == "Disable private messaging")
                    disable = radio;
                else if (radio->text() == "Manually start private messaging")
                    manual = radio;
                else if (radio->text() == "Automatically start private messaging")
                    automatic = radio;
            }
            if (!disable || !manual) {
                fail("OTR tab has no plugin settings");
                return false;
            }
            disable->click();
            manual->click();
            if (qEnvironmentVariableIsSet("PSI_UI_TEST_OTR_DISCOVERY")) {
                if (!automatic) {
                    fail("OTR automatic discovery policy is missing");
                    return false;
                }
                automatic->click();
            }
            qInfo("UI-PROBE OTR SETTINGS: OTR and OMEMO tabs are present and OTR policy controls are usable");
            return true;
        }
        return false;
    }
    QMenu *encryptionMenu(QWidget *widget)
    {
        for (auto *menu : widget->findChildren<QMenu *>())
            if (menu->title() == "Encryption")
                return menu;
        return nullptr;
    }
    bool hasEncryptionSelection(QMenu *menu, const QString &method)
    {
        int checked = 0;
        for (auto *action : menu->actions()) {
            if (!action->isChecked())
                continue;
            if (action->data().toString() != method)
                return false;
            ++checked;
        }
        return checked == 1;
    }
    bool checkOtrExtraMenu(QMenu *menu, bool secure, bool changeSelection = false)
    {
        auto *extra = menu->findChild<QMenu *>("encryptionExtraMenu", Qt::FindDirectChildrenOnly);
        if (!extra)
            return false;
        // Older released plugins do not implement the optional contract.
        if (extra->isEmpty())
            return !qEnvironmentVariableIsSet("PSI_UI_REQUIRE_OTR_EXTRAS");

        QAction *authenticate = nullptr;
        QAction *sessionId = nullptr;
        QAction *fingerprint = nullptr;
        for (auto *action : extra->actions()) {
            const auto id = action->data().toString();
            if (id == "authenticate")
                authenticate = action;
            else if (id == "session-id")
                sessionId = action;
            else if (id == "fingerprint")
                fingerprint = action;
            else
                return false; // In particular, no independent start/end actions.
        }
        if (!authenticate || !sessionId || !fingerprint || !fingerprint->isEnabled()
            || authenticate->isEnabled() != secure || sessionId->isEnabled() != secure)
            return false;
        if (!changeSelection)
            return true;

        authenticate->trigger();
        QPointer<QWidget> dialog;
        for (auto *widget : QApplication::topLevelWidgets())
            if (widget->objectName() == "otrAuthenticationDialog" && widget->isVisible())
                dialog = widget;
        if (!dialog)
            return false;
        for (auto *action : menu->actions()) {
            if (action->isCheckable() && action->data().toString().isEmpty()) {
                action->trigger();
                break;
            }
        }
        if (!hasEncryptionSelection(menu, {}) || extra->menuAction()->isVisible() || authenticate->isEnabled()
            || sessionId->isEnabled() || fingerprint->isEnabled() || (dialog && dialog->isEnabled()))
            return false;
        qInfo("UI-PROBE OTR EXTRA: method selection invalidated session actions and the authentication dialog");
        return true;
    }

    bool checkPausedRtt(QWidget *widget)
    {
        auto *action = widget->findChild<QAction *>(QStringLiteral("chat_rtt"));
        if (!action || !action->isCheckable())
            return false;
        for (auto *editor : widget->findChildren<QTextEdit *>()) {
            if (editor->isReadOnly())
                continue;
            action->setChecked(true);
            editor->setPlainText(QStringLiteral("private RTT probe must never reach the wire"));
            {
                const QSignalBlocker blocker(&timer);
                QTest::qWait(800); // Longer than one RTT send interval.
            }
            const bool paused = action->isChecked()
                && action->statusTip().contains(QStringLiteral("must protect extension content"));
            editor->clear();
            action->setChecked(false);
            if (paused)
                qInfo("UI-PROBE RTT BODY-ONLY PAUSED");
            return paused;
        }
        return false;
    }

    bool sendChatMessage(QWidget *widget, const QString &body)
    {
        auto *editor = composer(widget);
        if (!editor)
            return false;
        editor->setPlainText(body);
        auto *send = editor->findChild<QToolButton *>("pb_send");
        if (!send || send->isHidden() || !send->isEnabled())
            return false;
        send->click();
        return true;
    }
    bool checkComposerHistoryShortcuts(QWidget *widget)
    {
        auto *edit = composer(widget);
        if (!edit || !edit->document()->isEmpty())
            return false;
        QApplication::setActiveWindow(edit->window());
        edit->setFocus();

        const auto sent = QStringLiteral("serverless-ui-test");
        auto isCorrection = [edit] { return edit->property("correction").toBool(); };

        auto *preview = edit->parentWidget()->findChild<QWidget *>("composerReplyPreview");
        if (!preview || preview->isVisible())
            return false;
        auto *title = preview->findChild<QLabel *>("previewTitle");
        auto *original = preview->findChild<QTextEdit *>("previewText");
        auto *dismiss = preview->findChild<QPushButton *>("previewDismiss");
        const auto base = edit->palette().color(QPalette::Base);
        QTest::keyClick(edit, Qt::Key_Up);
        if (edit->toPlainText() != sent || !isCorrection() || !preview->isVisible()
            || !title || title->text() != QStringLiteral("Editing message") || !original || !dismiss
            || edit->palette().color(QPalette::Base) != base)
            return false;
        edit->setPlainText(QStringLiteral("changed"));
        edit->selectAll();
        if (original->toPlainText() != sent)
            return false;
        QPointer<QWidget> dialog = widget;
        QTest::keyClick(edit, Qt::Key_Escape);
        if (!dialog || !dialog->isVisible() || !edit->document()->isEmpty() || isCorrection() || preview->isVisible())
            return false;

        const auto pending = QStringLiteral("unfinished draft");
        edit->setPlainText(pending);
        if (!QMetaObject::invokeMethod(edit, "startCorrection", Q_ARG(QString, QStringLiteral("test-id")),
                                       Q_ARG(QString, sent)) || !preview->isVisible())
            return false;
        dismiss->click();
        if (isCorrection() || preview->isVisible() || edit->toPlainText() != pending)
            return false;
        edit->clear();
        QTest::keyClick(edit, Qt::Key_Up);
        if (!isCorrection())
            return false;
        QTest::keyClick(edit, Qt::Key_Down);
        if (!edit->document()->isEmpty() || isCorrection())
            return false;

        // Once edited, reaching the end must not turn Down into a destructive shortcut.
        QTest::keyClick(edit, Qt::Key_Up, Qt::ControlModifier);
        QTest::keyClicks(edit, "x");
        QTest::keyClick(edit, Qt::Key_Down);
        if (!isCorrection() || !preview->isVisible() || edit->toPlainText() != sent + QStringLiteral("x"))
            return false;
        QTest::keyClick(edit, Qt::Key_Down, Qt::ControlModifier);
        if (!isCorrection() || edit->toPlainText() != sent + QStringLiteral("x"))
            return false;
        QTest::keyClick(edit, Qt::Key_Backspace);
        QTest::keyClick(edit, Qt::Key_Down);
        if (!isCorrection() || edit->toPlainText() != sent)
            return false;
        QTest::keyClick(edit, Qt::Key_Escape);
        if (!dialog || !dialog->isVisible() || !edit->document()->isEmpty() || isCorrection() || preview->isVisible())
            return false;

        // Ctrl+Up behaves like Up and Ctrl+Down behaves like Down.
        QTest::keyClick(edit, Qt::Key_Up, Qt::ControlModifier);
        if (edit->toPlainText() != sent || !isCorrection() || !preview->isVisible())
            return false;
        QTest::keyClick(edit, Qt::Key_Down, Qt::ControlModifier);
        if (!edit->document()->isEmpty() || isCorrection() || preview->isVisible())
            return false;
        QTest::keyClick(edit, Qt::Key_Up);
        QTest::keyClick(edit, Qt::Key_Down, Qt::ControlModifier);
        if (!edit->document()->isEmpty() || isCorrection())
            return false;
        QTest::keyClick(edit, Qt::Key_Down, Qt::ControlModifier);
        if (!edit->document()->isEmpty() || isCorrection())
            return false;

        // Alt+Up/Alt+Down browse the input history without turning it into a
        // correction or losing the draft, and AltGr behaves like Alt.
        QTest::keyClick(edit, Qt::Key_Up, Qt::AltModifier);
        if (edit->toPlainText() != sent || isCorrection() || preview->isVisible())
            return false;
        QTest::keyClick(edit, Qt::Key_Down, Qt::AltModifier);
        if (!edit->document()->isEmpty() || isCorrection())
            return false;
        QTest::keyClick(edit, Qt::Key_Up, Qt::GroupSwitchModifier);
        if (edit->toPlainText() != sent || isCorrection())
            return false;
        QTest::keyClick(edit, Qt::Key_Down, Qt::AltModifier | Qt::GroupSwitchModifier);
        if (!edit->document()->isEmpty() || isCorrection())
            return false;

        // Ordinary arrows navigate a multiline draft, Ctrl+arrows leave it
        // alone and Alt+arrows recall sent text without losing the draft.
        const auto draft = QStringLiteral("Unsent first line\nUnsent second line");
        edit->setPlainText(draft);
        edit->moveCursor(QTextCursor::End);
        const int end = edit->textCursor().position();
        QTest::keyClick(edit, Qt::Key_Up);
        const int upper = edit->textCursor().position();
        if (upper >= end || edit->toPlainText() != draft || isCorrection())
            return false;
        QTest::keyClick(edit, Qt::Key_Down);
        if (edit->textCursor().position() <= upper || edit->toPlainText() != draft || isCorrection())
            return false;

        QTest::keyClick(edit, Qt::Key_Up, Qt::ControlModifier);
        if (edit->toPlainText() != draft || isCorrection())
            return false;
        QTest::keyClick(edit, Qt::Key_Down, Qt::ControlModifier);
        if (edit->toPlainText() != draft || isCorrection())
            return false;
        QTest::keyClick(edit, Qt::Key_Up, Qt::AltModifier);
        if (edit->toPlainText() != sent || isCorrection())
            return false;
        QTest::keyClick(edit, Qt::Key_Down, Qt::AltModifier);
        if (edit->toPlainText() != draft || isCorrection())
            return false;
        edit->clear();
        qInfo("UI-PROBE COMPOSER: arrow correction and Alt+arrow history shortcuts are distinct");
        return true;
    }

    bool checkChatEscapeModes(QWidget *widget)
    {
        QPointer<QWidget> dialog = widget;
        QPointer<QTextEdit> edit = composer(widget);
        QPointer<QWidget> selection = widget->findChild<QWidget *>("mamSelectionToolbar");
        QPointer<QWidget> findBar;
        for (auto *child : widget->findChildren<QWidget *>())
            if (child->inherits("TypeAheadFindBar")) {
                findBar = child;
                break;
            }
        if (!edit || !selection || !findBar)
            return false;

        QApplication::setActiveWindow(edit->window());
        edit->setFocus();

        // The real Ctrl+F action opens search inside the chat; Escape
        // while the search input has focus must not close the chat.
        QTest::keyClick(edit, Qt::Key_F, Qt::ControlModifier);
        auto *findEdit = findBar->findChild<QLineEdit *>();
        if (!findBar->isVisible() || !findEdit)
            return false;
        QTest::keyClicks(findEdit, "serverless-ui-test");
        QTest::keyClick(findEdit, Qt::Key_Escape);
        if (!dialog || !dialog->isVisible() || !findBar || findBar->isVisible())
            return false;

        // Reopen search, then choose Select message via the actual context
        // menu. Focus the composer, where the original report reproduced.
        edit->setFocus();
        QTest::keyClick(edit, Qt::Key_F, Qt::ControlModifier);
        if (!findBar->isVisible())
            return false;

        QWidget *row = nullptr;
        for (auto *text : dialog->findChildren<QTextEdit *>()) {
            if (!text->isReadOnly() || !text->inherits("ChatMessageText")
                || !text->toPlainText().contains("serverless-ui-test"))
                continue;
            row = text;
            while (row && !row->property("_psiMamRowKey").isValid())
                row = row->parentWidget();
            if (row)
                break;
        }
        if (!row)
            return false;

        QContextMenuEvent event(QContextMenuEvent::Mouse, QPoint(3, 3), row->mapToGlobal(QPoint(3, 3)));
        QApplication::sendEvent(row, &event);
        QPointer<QMenu> menu = dialog->findChild<QMenu *>("mamMessageContextMenu");
        auto *select = menu ? menu->findChild<QAction *>("mamSelectMessage") : nullptr;
        if (!select)
            return false;
        select->trigger();
        if (menu)
            menu->close();
        if (!selection->isVisible())
            return false;

        QApplication::setActiveWindow(edit->window());
        edit->setFocus();
        QTest::keyClick(edit, Qt::Key_Escape);
        if (!dialog || !dialog->isVisible() || !selection || selection->isVisible()
            || !findBar || !findBar->isVisible())
            return false;
        QTest::keyClick(edit, Qt::Key_Escape);
        if (!dialog || !dialog->isVisible() || !findBar || findBar->isVisible())
            return false;

        qInfo("UI-PROBE ESCAPE: selection and find cancel before closing the chat");
        return true;
    }

    void disable()
    {
        auto *enabled = options->findChild<QCheckBox *>("serverlessEnabled");
        enabled->setChecked(false);
        QMetaObject::invokeMethod(options, "doApply", Qt::DirectConnection);
        if (!bounced) {
            bounced = true;
            enabled->setChecked(true);
            QMetaObject::invokeMethod(options, "doApply", Qt::DirectConnection);
            qInfo("UI-PROBE RESTART: rapid disable/enable applied; awaiting online state");
            stage = 7;
            return;
        }
        stage = 6;
    }
    bool prosody() const { return qEnvironmentVariableIsSet("PSI_UI_OTR_PROSODY"); }

    bool omemoBarrier(const QString &name) const
    {
        return QFile::exists(qEnvironmentVariable("PSI_UI_OMEMO_BARRIERS") + QLatin1Char('/') + name);
    }

    bool reviewOmemo(const QString &peer, bool defer)
    {
        for (auto *widget : QApplication::topLevelWidgets()) {
            if (!widget->isVisible() || !widget->windowTitle().startsWith("Review OMEMO devices"))
                continue;
            auto *tree = widget->findChild<QTreeWidget *>();
            if (!tree || !tree->topLevelItemCount())
                return false;
            const auto expected = qEnvironmentVariable("PSI_UI_OMEMO_PROFILE") == "legacy"
                ? QStringLiteral("Legacy OMEMO") : QStringLiteral("OMEMO 2");
            for (int i = 0; i < tree->topLevelItemCount(); ++i) {
                auto *item = tree->topLevelItem(i);
                if (item->text(1) != peer || !item->text(2).contains(expected)
                    || item->text(3).isEmpty() || item->text(4) != "Verify identity") {
                    fail("Unexpected owner, protocol, fingerprint or repair in first-contact trust dialog");
                    return false;
                }
                if (item->checkState(0) != Qt::Unchecked) {
                    fail("New OMEMO identity was preselected");
                    return false;
                }
            }
            QPushButton *approve = nullptr, *distrust = nullptr, *later = nullptr;
            for (auto *button : widget->findChildren<QPushButton *>()) {
                if (button->isDefault() || button->autoDefault()) {
                    fail("OMEMO review has a default or auto-default button");
                    return false;
                }
                if (button->text() == "Trust / approve selected")
                    approve = button;
                else if (button->text() == "Distrust selected")
                    distrust = button;
                else if (button->text() == "Not now")
                    later = button;
            }
            if (!widget->testAttribute(Qt::WA_ShowWithoutActivating) || !approve || !distrust || !later
                || approve->isEnabled() || distrust->isEnabled()) {
                fail("OMEMO review must open without activation or enabled decisions");
                return false;
            }

            // Even if a window manager transfers focus, typing must not
            // resolve the review. Space can toggle a checkbox in the tree.
            QPointer<QWidget> review = widget;
            QApplication::setActiveWindow(widget);
            tree->setCurrentItem(tree->topLevelItem(0));
            tree->setFocus();
            QTest::keyClick(tree, Qt::Key_Return);
            if (!review || !review->isVisible() || approve->isEnabled() || distrust->isEnabled()) {
                fail("Return changed an empty OMEMO decision");
                return false;
            }
            QTest::keyClick(tree, Qt::Key_Space);
            if (!approve->isEnabled() || !distrust->isEnabled()) {
                fail("Selecting an OMEMO identity did not enable decisions");
                return false;
            }
            for (auto key : { Qt::Key_Return, Qt::Key_Enter }) {
                QTest::keyClick(widget, key);
                if (!review || !review->isVisible() || !tree->topLevelItemCount()
                    || tree->topLevelItem(0)->checkState(0) != Qt::Checked) {
                    fail("Enter resolved the OMEMO review after Space");
                    return false;
                }
            }
            QTest::keyClick(tree, Qt::Key_Space);
            if (approve->isEnabled() || distrust->isEnabled()) {
                fail("Clearing the last OMEMO checkbox left decisions enabled");
                return false;
            }
            if (defer) {
                later->click();
                return true;
            }
            for (int i = 0; i < tree->topLevelItemCount(); ++i)
                tree->topLevelItem(i)->setCheckState(0, Qt::Checked);
            qInfo().noquote() << "UI-PROBE OMEMO TRUST" << peer << expected;
            approve->click();
            return true;
        }
        return false;
    }

    QWidget *historyTimeline() const
    {
        if (chat)
            for (auto *area : chat->findChildren<QAbstractScrollArea *>())
                if (area->inherits("MamChatWidget"))
                    return area;
        return nullptr;
    }

    QStringList visibleRoomBodies() const
    {
        // The hidden edit preview also holds the original in a ChatMessageText.
        QStringList bodies;
        if (auto *timeline = historyTimeline()) {
            for (auto *body : timeline->findChildren<QTextEdit *>(QStringLiteral("mamBody"))) {
                if (body->isVisible())
                    bodies.append(body->toPlainText());
            }
        }
        return bodies;
    }

    void omemoHistoryStep(bool alice)
    {
        const int count = 320;
        const auto sample = [](int number) {
            return QStringLiteral("omemo-ui-history-%1").arg(number, 4, 10, QLatin1Char('0'));
        };
        if (stage == 20) {
            if (alice && historySent < count) {
                // Use the existing composer, not an injected MessageEvent.
                // Advance only after the previous local echo was rendered.
                if (historySent && !otrRenderedMessages().contains(sample(historySent)))
                    return;
                if (!sendChatMessage(chat, sample(++historySent))) {
                    fail("Could not send encrypted history sample");
                    return;
                }
            }
            if (!otrRenderedMessages().contains(sample(count)))
                return;
            qInfo("UI-PROBE OMEMO HISTORY TAIL");
            stage = 21;
        } else if (stage == 21) {
            if (omemoBarrier("session-only")) {
                auto *timeline = historyTimeline();
                QString stats;
                if (!timeline || !QMetaObject::invokeMethod(timeline, "rcMemoryStats", Qt::DirectConnection,
                                                            Q_RETURN_ARG(QString, stats))) {
                    fail("Missing session-only history statistics");
                    return;
                }
                QHash<QString, qint64> values;
                for (const auto &field : stats.split(QLatin1Char(' '))) {
                    const int equals = field.indexOf(QLatin1Char('='));
                    if (equals > 0) {
                        bool ok = false;
                        const auto value = field.mid(equals + 1).toLongLong(&ok);
                        if (ok)
                            values.insert(field.left(equals), value);
                    }
                }
                for (const auto &field : { "rows", "resident_messages", "committed_messages",
                                          "session_only_messages", "materialized" }) {
                    if (!values.contains(QLatin1String(field))) {
                        fail("Incomplete session-only history statistics");
                        return;
                    }
                }
                if (values.value("committed_messages") != 0) {
                    fail("Session-only encrypted history was committed");
                    return;
                }
                const auto resident = values.value("resident_messages");
                const auto bound = 100 + values.value("materialized");
                if (resident < 1 || resident > bound || values.value("rows") > bound + 4
                    || values.value("session_only_messages") != resident)
                    return; // Wait for the existing eviction policy to settle.
                qInfo().noquote() << "UI-PROBE OMEMO HISTORY SESSION ONLY" << stats;
                stage = 23;
                return;
            }
            QFile input(qEnvironmentVariable("PSI_UI_OMEMO_BARRIERS") + QLatin1Char('/')
                        + (alice ? QStringLiteral("seek-alice") : QStringLiteral("seek-bob")));
            if (!input.open(QIODevice::ReadOnly))
                return;
            const auto id = QString::fromUtf8(input.readAll()).trimmed();
            if (id.isEmpty())
                return;
            auto *timeline = historyTimeline();
            QString stats;
            bool evicted = false;
            if (!timeline || !QMetaObject::invokeMethod(timeline, "rcMemoryStats", Qt::DirectConnection,
                                                        Q_RETURN_ARG(QString, stats))
                || !QMetaObject::invokeMethod(timeline, "rcSeekEvictedMessage", Qt::DirectConnection,
                                              Q_RETURN_ARG(bool, evicted), Q_ARG(QString, id))
                || !evicted) {
                qCritical().noquote() << "UI-PROBE OMEMO HISTORY STATS" << stats;
                fail("Expected a committed evicted encrypted message");
                return;
            }
            historyAnchor = alice ? QStringLiteral("omemo-ui-first-contact-bob")
                                  : QStringLiteral("omemo-ui-first-contact-alice");
            qInfo().noquote() << "UI-PROBE OMEMO HISTORY EVICTED" << stats;
            stage = 22;
        } else if (stage == 22) {
            for (auto *text : chat->findChildren<QTextEdit *>()) {
                if (text->isVisible() && text->isReadOnly() && text->inherits("ChatMessageText")
                    && text->toPlainText().contains(historyAnchor)) {
                    qInfo("UI-PROBE OMEMO HISTORY RESTORED");
                    stage = 23;
                    return;
                }
            }
        }
    }

    QTextEdit *composer(QWidget *widget) const
    {
        if (widget)
            for (auto *editor : widget->findChildren<QTextEdit *>())
                if (editor->inherits("ChatEdit") && !editor->isReadOnly())
                    return editor;
        return nullptr;
    }

    bool checkGroupchatOptions(bool firstRun)
    {
        for (auto *list : options->findChildren<QListWidget *>())
            for (int row = 0; row < list->count(); ++row)
                if (list->item(row)->data(Qt::UserRole).toString() == "chat")
                    list->setCurrentRow(row);
        for (auto *tabs : options->findChildren<QTabWidget *>())
            for (int index = 0; index < tabs->count(); ++index)
                if (tabs->tabText(index) == "Groupchat")
                    tabs->setCurrentIndex(index);

        auto *roles = options->findChild<QCheckBox *>("ck_showRoleAffiliation");
        auto *kicks = options->findChild<QCheckBox *>("ck_showTechnicalKicks");
        if (!roles || !kicks || roles->isChecked() != firstRun || kicks->isChecked() == firstRun)
            return false;
        if (firstRun) {
            roles->click();
            kicks->click();
        }
        return true;
    }

    bool checkTemplateMenu(QToolButton *button)
    {
        if (!button || button->isHidden())
            return false;
        const QSignalBlocker blocker(&timer);
        bool opened = false;
        QTimer probe;
        probe.setSingleShot(true);
        connect(&probe, &QTimer::timeout, this, [&opened] {
            if (auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget())) {
                opened = menu->inherits("SendButtonTemplatesMenu") && !menu->actions().isEmpty();
                menu->close();
            }
        });
        probe.start(0);
        const QPoint pos = button->rect().center();
        QContextMenuEvent event(QContextMenuEvent::Mouse, pos, button->mapToGlobal(pos));
        QApplication::sendEvent(button, &event);
        return opened;
    }

    bool checkComposerAutoResize(QWidget *widget)
    {
        QPointer<QTextEdit> editor = composer(widget);
        if (!editor || !options)
            return false;
        QPointer<QTextDocument> document = editor->document();

        auto *send = editor->findChild<QToolButton *>("pb_send");
        auto *mic = editor->findChild<QToolButton *>("composerRecord");
        if (!checkTemplateMenu(mic ? mic : send))
            return false;

        // A draft containing emoji exercises the always-active syntax highlighter,
        // even on builds without spelling dictionaries.
        const auto initial = QStringLiteral("Draft 🙂");
        const auto suffix = QStringLiteral(" with more text");
        editor->setPlainText(initial);
        if ((mic && !mic->isHidden()) || !checkTemplateMenu(send) || editor->toPlainText() != initial)
            return false;
        editor->moveCursor(QTextCursor::End);
        editor->insertPlainText(suffix);
        auto cursor = editor->textCursor();
        cursor.setPosition(0);
        cursor.setPosition(5, QTextCursor::KeepAnchor);
        editor->setTextCursor(cursor);
        if (!document->isUndoAvailable())
            return false;

        // Visit Messages -> Input and use the actual Apply button, just as a user
        // would while a chat with an unsent draft is open.
        for (auto *list : options->findChildren<QListWidget *>())
            for (int row = 0; row < list->count(); ++row)
                if (list->item(row)->data(Qt::UserRole).toString() == "chat")
                    list->setCurrentRow(row);
        auto *minimize = options->findChild<QCheckBox *>("ck_minimizeOnClose");
        if (!minimize || minimize->isChecked() || !minimize->isEnabled())
            return false;
        minimize->setChecked(true);
        for (auto *tabs : options->findChildren<QTabWidget *>())
            for (int index = 0; index < tabs->count(); ++index)
                if (tabs->tabText(index) == "Input")
                    tabs->setCurrentIndex(index);

        auto *resize = options->findChild<QCheckBox *>("isAutoResize");
        auto *buttons = options->findChild<QDialogButtonBox *>("buttonBox");
        auto *apply = buttons ? buttons->button(QDialogButtonBox::Apply) : nullptr;
        if (!resize || !apply)
            return false;

        const bool original = resize->isChecked();
        for (bool enabled : { !original, original }) {
            resize->setChecked(enabled);
            if (!apply->isEnabled())
                return false;
            apply->click();
            if (!editor || !document || composer(widget) != editor.data()
                || editor->document() != document.data()
                || editor->toPlainText() != initial + suffix
                || editor->textCursor().anchor() != 0 || editor->textCursor().position() != 5
                || !document->isUndoAvailable()
                || editor->wordWrapMode() != (enabled ? QTextOption::WrapAtWordBoundaryOrAnywhere : QTextOption::WordWrap)
                || (editor->maximumHeight() != QWIDGETSIZE_MAX) != enabled)
                return false;
        }

        editor->undo();
        if (editor->toPlainText() != initial || !document->isRedoAvailable())
            return false;
        editor->redo();
        if (editor->toPlainText() != initial + suffix)
            return false;
        editor->clear();

        // Restore the page used by the remaining serverless settings checks.
        for (auto *list : options->findChildren<QListWidget *>())
            for (int row = 0; row < list->count(); ++row)
                if (list->item(row)->data(Qt::UserRole).toString() == "accounts")
                    list->setCurrentRow(row);
        qInfo("UI-PROBE COMPOSER: auto-resize Apply preserves editor, document, selection and undo/redo");
        return true;
    }

    QWidget *fileShareDialog() const
    {
        for (auto *widget : QApplication::topLevelWidgets())
            if (widget->inherits("FileShareDlg") && widget->isVisible())
                return widget;
        return nullptr;
    }

    bool dropTestFile(const QString &path)
    {
        if (!QFile::exists(path))
            return false;
        QMimeData mime;
        mime.setUrls({QUrl::fromLocalFile(path)});
        const QPoint pos(10, 10);
        QDragEnterEvent enter(pos, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(chat, &enter);
        if (!enter.isAccepted())
            return false;
        QDropEvent drop(QPointF(pos), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(chat, &drop);
        return true;
    }

    void omemoFileStep(bool alice)
    {
        const bool renamed = omemoBarrier("file-rename");
        const auto path = qEnvironmentVariable(renamed ? "PSI_UI_OMEMO_RENAMED_FILE" : "PSI_UI_OMEMO_FILE");
        auto caption = alice ? QStringLiteral("omemo-ui-file-caption-alice")
                             : QStringLiteral("omemo-ui-file-caption-bob");
        if (renamed)
            caption += QStringLiteral("-renamed");
        const auto cancelled = caption + QStringLiteral("-cancelled");
        const auto clipboardPng = qEnvironmentVariable("PSI_UI_CLIPBOARD_PNG");
        if (stage == 30 || stage == 32) {
            auto *edit = composer(chat);
            if (!edit) {
                fail("File sharing composer missing");
                return;
            }
            edit->setPlainText(stage == 30 ? cancelled : caption);
            if (!clipboardPng.isEmpty()) {
                QApplication::clipboard()->setImage(QImage(path));
                const auto image = QApplication::clipboard()->image();
                if (image.isNull() || !image.save(clipboardPng, "PNG", 0)) {
                    fail("Cannot prepare clipboard PNG");
                    return;
                }
                edit->paste();
            } else if (!dropTestFile(path)) {
                fail("File sharing drag and drop failed");
                return;
            }
            stage = stage == 30 ? 31 : 33;
        } else if (stage == 31 || stage == 33) {
            auto *dialog = fileShareDialog();
            if (!dialog)
                return;
            auto *list = dialog->findChild<QListView *>("lv_files");
            auto *model = list ? list->model() : nullptr;
            const auto name = model ? model->index(0, 0).data().toString() : QString();
            if (clipboardPng.isEmpty() ? name != QFileInfo(path).fileName() : !name.endsWith(".png")) {
                fail("File sharing dialog lost the selected file name");
                return;
            }
            auto *edit = composer(dialog);
            auto *origin = composer(chat);
            auto *encrypt = dialog->findChild<QCheckBox *>("cb_encrypt");
            auto *buttons = dialog->findChild<QDialogButtonBox *>("buttonBox");
            if (!edit || !origin || !origin->toPlainText().isEmpty()
                || edit->toPlainText() != (stage == 31 ? cancelled : caption)
                || !encrypt || !encrypt->isChecked() || !buttons) {
                fail("File sharing lost the caption or encryption selection");
                return;
            }
            auto *button = buttons->button(stage == 31 ? QDialogButtonBox::Cancel : QDialogButtonBox::Apply);
            if (!button || !button->isEnabled()) {
                fail("File sharing action missing");
                return;
            }
            stage = stage == 31 ? 34 : 35;
            button->click();
        } else if (stage == 34) {
            if (fileShareDialog())
                return;
            auto *edit = composer(chat);
            if (!edit || edit->toPlainText() != cancelled) {
                fail("Cancelled file share did not restore the original draft");
                return;
            }
            qInfo("UI-PROBE OMEMO FILE CANCELLED");
            stage = 32;
        } else if (stage == 35) {
            if (fileShareDialog() || !otrRenderedMessages().contains(caption))
                return;
            if (renamed)
                qInfo("UI-PROBE OMEMO RENAMED FILE SENT");
            else
                qInfo("UI-PROBE OMEMO FILE SENT");
            stage = renamed ? 37 : 36;
        }
    }

    void cleanupStep(bool restart)
    {
        if (!options) {
            for (auto *widget : QApplication::topLevelWidgets()) {
                if (widget->inherits("OptionsDlg")) {
                    options = widget;
                    for (auto *list : widget->findChildren<QListWidget *>())
                        for (int row = 0; row < list->count(); ++row)
                            if (list->item(row)->data(Qt::UserRole).toString() == "security")
                                list->setCurrentRow(row);
                    return;
                }
            }
            if (stage == 3) {
                for (auto *widget : QApplication::topLevelWidgets()) {
                    if (widget->inherits("MainWin")) {
                        stage = 4;
                        QMetaObject::invokeMethod(widget, "doOptions", Qt::QueuedConnection);
                        return;
                    }
                }
            }
            return;
        }
        auto *accounts = options->findChild<QComboBox *>("securityAccount");
        auto *button = options->findChild<QPushButton *>("deleteAccountOmemoPep");
        auto *toggle = options->findChild<QPushButton *>("toggleAccountOmemo");
        auto *status = options->findChild<QLabel *>("securityAccountStatus");
        if (!accounts || !button || !toggle || !status || accounts->count() != 2)
            return;
        const int alice = accounts->findData("mam-runtime");
        const int bob = accounts->findData("mam-bob");
        if (alice < 0 || bob < 0 || !accounts->itemText(alice).contains("user01@localhost")) {
            fail("Unexpected cleanup fixture accounts");
            return;
        }
        if (stage == 4) {
            accounts->setCurrentIndex(alice);
            if (!button->isEnabled())
                return;
            if (!restart) {
                stage = 5;
                QTimer::singleShot(0, this, [this] {
                    auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                    if (box && box->text().contains("user01@localhost")) {
                        for (auto *action : box->buttons()) {
                            if (box->buttonRole(action) == QMessageBox::DestructiveRole) {
                                action->click();
                                return;
                            }
                        }
                    }
                    fail("Expected account-specific deletion confirmation");
                });
                button->click();
                return;
            }
        }
        if (!restart && !button->isEnabled())
            return;
        if (!restart && !status->text().startsWith("Server cleanup completed")) {
            qCritical() << status->text();
            fail("Server cleanup failed");
            return;
        }
        if (toggle->text() != "Enable OMEMO") {
            fail("Alice still has OMEMO enabled");
            return;
        }
        accounts->setCurrentIndex(bob);
        if (toggle->text() != "Disable OMEMO…") {
            fail("Bob lost OMEMO");
            return;
        }
        timer.stop();
        qInfo("UI-PROBE OMEMO ACCOUNT PASS");
        options->close();
        for (auto *widget : QApplication::topLevelWidgets())
            if (widget->inherits("MainWin"))
                QMetaObject::invokeMethod(widget, "closeProgram", Qt::QueuedConnection);
    }

    void sharedRoomStep()
    {
        if (stage >= 3) {
            cleanupStep(false);
            return;
        }
        const auto first = QStringLiteral("shared-room-first");
        const auto second = QStringLiteral("shared-room-second");
        if (stage == 0) {
            QList<QWidget *> rooms;
            for (auto *room : QApplication::allWidgets())
                if (room->inherits("GCMainDlg") && room->isVisible())
                    rooms.append(room);
            if (rooms.size() != 2)
                return;
            for (auto *room : rooms) {
                auto *menu = encryptionMenu(room);
                if (!menu || !QMetaObject::invokeMethod(menu, "aboutToShow", Qt::DirectConnection))
                    return;
                const auto profile = qEnvironmentVariable("PSI_UI_OMEMO_PROFILE");
                auto *versions = menu->findChild<QMenu *>(QStringLiteral("omemoRoomVersionMenu"));
                if (versions) {
                    QAction *choice = nullptr;
                    for (auto *action : versions->actions())
                        if (action->data().toString() == profile)
                            choice = action;
                    if (!choice || !choice->isEnabled()) {
                        fail("Missing room OMEMO profile");
                        return;
                    }
                    if (!choice->isChecked()) {
                        choice->trigger();
                        // Rebuild next tick and require the per-account setting to stick.
                        return;
                    }
                }
                if (!hasEncryptionSelection(menu, QStringLiteral("omemo"))) {
                    for (auto *action : menu->actions()) {
                        if (action->isEnabled() && action->data().toString() == "omemo") {
                            action->trigger();
                            break;
                        }
                    }
                    return;
                }
                if (!versions) {
                    fail("Missing OMEMO version selector in Extra");
                    return;
                }
            }
            fileRoom = rooms.first();
            rosterChat = rooms.last();
            stage = 1;
            if (!sendChatMessage(fileRoom, first))
                fail("Could not send from the first room window");
            return;
        }
        if (!fileRoom || !rosterChat || fileRoom == rosterChat) {
            fail("Lost one of the two account windows");
            return;
        }
        for (auto *room : { fileRoom.data(), rosterChat.data() }) {
            chat = room;
            const auto bodies = visibleRoomBodies();
            if (bodies.count(first) > 1 || bodies.count(second) > 1) {
                fail("Duplicate OMEMO room echo");
                return;
            }
            if (!bodies.contains(first) || (stage == 2 && !bodies.contains(second)))
                return;
        }
        if (stage == 1) {
            stage = 2;
            if (!sendChatMessage(rosterChat, second))
                fail("Could not send from the second room window");
            return;
        }
        qInfo("UI-PROBE SHARED ROOM PASS");
        if (qEnvironmentVariable("PSI_UI_OMEMO_PROFILE") == "legacy") {
            timer.stop();
            for (auto *widget : QApplication::topLevelWidgets())
                if (widget->inherits("MainWin"))
                    QMetaObject::invokeMethod(widget, "closeProgram", Qt::QueuedConnection);
            return;
        }
        stage = 3;
    }

    void selfChatStep(bool sender)
    {
        const QString peer = QStringLiteral("user01@localhost");
        const QString plain = QStringLiteral("self-chat-plain");
        const QString encrypted = QStringLiteral("omemo-ui-self-chat");
        if (reviewOmemo(QStringLiteral("Your account (%1)").arg(peer), false))
            return;
        if (stage == 0 && omemoBarrier("chat")) {
            stage = 1;
            if (!QDesktopServices::openUrl(QUrl("xmpp:" + peer + "?message;type=chat")))
                fail("Cannot open self chat");
        } else if (stage == 1) {
            for (auto *widget : QApplication::allWidgets()) {
                if (!widget->inherits("ChatDlg") || !widget->isVisible() || !composer(widget))
                    continue;
                chat = widget;
                stage = 2;
                qInfo("SELF CHAT READY");
                return;
            }
        } else if (stage == 2 && omemoBarrier("plain")) {
            stage = 3;
            if (sender && !sendChatMessage(chat, plain))
                fail("Cannot send plaintext to self");
        } else if (stage == 3 && visibleRoomBodies().contains(plain)) {
            stage = 4;
            qInfo("SELF CHAT PLAIN");
        } else if (stage == 4 && omemoBarrier("encrypt")) {
            if (!sender) {
                stage = 6;
                return;
            }
            auto *menu = encryptionMenu(chat);
            if (!menu || !QMetaObject::invokeMethod(menu, "aboutToShow", Qt::DirectConnection))
                return;
            for (auto *action : menu->actions()) {
                if (action->data().toString() == QStringLiteral("omemo") && action->isEnabled()) {
                    stage = 5;
                    action->trigger();
                    return;
                }
            }
        } else if (stage == 5) {
            stage = 6;
            if (!sendChatMessage(chat, encrypted))
                fail("Cannot send OMEMO to self");
        } else if (stage == 6 && visibleRoomBodies().contains(encrypted)) {
            stage = 7;
            qInfo("SELF CHAT ENCRYPTED");
        } else if (stage == 7 && omemoBarrier("verify")) {
            stage = 8;
            QTimer::singleShot(1000, chat, [this, plain, encrypted] {
                const auto bodies = visibleRoomBodies();
                if (bodies.count(plain) != 1 || bodies.count(encrypted) != 1)
                    fail("Expected one copy of each self message");
                else
                    qInfo("SELF CHAT VERIFIED");
            });
        }
    }

    // Alice sends the source and Bob forwards it back using the same row menu
    // and roster picker as a user. The original already exists on both sides.
    const QString forwardSave = qEnvironmentVariable("PSI_UI_FORWARD_SAVE");
    const QString forwardName = forwardSave.isEmpty() ? QStringLiteral("forward.png") : QStringLiteral("forward.bin");
    QString forwardPhase;
    int forwardStep = 0;
    int pickerRows = -1;
    void probeForward(bool alice, bool encrypted, const QString &peer, const QString &source, bool file = false)
    {
        const auto phase = file ? QStringLiteral("file") : encrypted ? QStringLiteral("encrypted") : QStringLiteral("plain");
        if (phase != forwardPhase) {
            forwardPhase = phase;
            forwardStep = 0;
            qInfo().noquote() << "FORWARD READY" << phase;
        }
        if (!omemoBarrier("forward-" + phase) || forwardStep == 3)
            return;
        auto *timeline = historyTimeline();
        if (!timeline)
            return;
        if (file && (alice || forwardStep == 2))
            return; // The independent recipient verifies the new publication.
        if (alice || forwardStep == 2) {
            if (alice && !encrypted && forwardStep == 0) {
                forwardStep = 1;
                if (!sendChatMessage(chat, source))
                    fail("Could not send plaintext forward source");
                return;
            }
            QSet<QString> keys;
            QSet<QString> verified;
            bool structured = false;
            for (auto *child : timeline->findChildren<QWidget *>()) {
                if (!child->isVisible())
                    continue;
                auto *text = qobject_cast<QTextEdit *>(child);
                auto *label = qobject_cast<QLabel *>(child);
                if (!(text && text->toPlainText().contains(source)) && !(label && label->text().contains(source)))
                    continue;
                auto *row = child;
                while (row && !row->property("_psiMamRowKey").isValid())
                    row = row->parentWidget();
                if (row) {
                    const auto key = row->property("_psiMamRowKey").toString();
                    keys.insert(key);
                    auto *lock = row->findChild<QWidget *>("mamEncryptionIndicator");
                    if (lock && lock->property("encrypted").toBool() == encrypted)
                        verified.insert(key);
                    structured |= row->findChild<QWidget *>("mamForwardedQuote") != nullptr;
                }
            }
            if (keys.size() == 2 && verified == keys) {
                const bool expectQuote = !encrypted || qEnvironmentVariable("PSI_UI_OMEMO_PROFILE") == "omemo2";
                // Rows can be rebuilt while a send is pending. The harness requires both
                // verified markers before the phase deadline, including the final format.
                if (structured != expectQuote)
                    return;
                qInfo().noquote() << "FORWARD VERIFIED" << phase << (structured ? "quote" : "body")
                                  << (alice ? "recipient" : "sender");
                forwardStep = 3;
            }
            return;
        }
        if (forwardStep == 0) {
            // A downloaded image is inline, while an undownloaded one has a separate card.
            for (auto *body : timeline->findChildren<QTextEdit *>(QStringLiteral("mamBody"))) {
                if (!body->isVisible() || (file ? !body->toPlainText().contains(source) : body->toPlainText() != source))
                    continue;
                QWidget *row = body;
                while (row && !row->property("_psiMamRowKey").isValid())
                    row = row->parentWidget();
                if (!row)
                    continue;
                QContextMenuEvent event(QContextMenuEvent::Mouse, QPoint(3, 3), row->mapToGlobal(QPoint(3, 3)));
                QApplication::sendEvent(row, &event);
                QPointer<QMenu> menu = chat->findChild<QMenu *>("mamMessageContextMenu");
                auto *forward = menu ? menu->findChild<QAction *>("mamForwardMessage") : nullptr;
                if (!forward || !forward->isEnabled()) {
                    fail("Missing Forward action");
                    return;
                }
                forwardStep = 1;
                pickerRows = -1;
                forward->trigger();
                if (menu)
                    menu->close();
                qInfo().noquote() << "FORWARD PICKER" << phase;
                return;
            }
        } else if (forwardStep == 1) {
            for (auto *dialog : QApplication::topLevelWidgets()) {
                if (!dialog->isVisible() || dialog->windowTitle() != "Forward...")
                    continue;
                auto *preview = dialog->findChild<QPlainTextEdit *>("forwardSourcePreview");
                if (!preview || !preview->isReadOnly()
                    || (file ? !preview->toPlainText().startsWith(forwardName + " (")
                             || !preview->toPlainText().endsWith("\n" + source)
                             : preview->toPlainText() != source)) {
                    fail("Forward picker does not show the selected source");
                    return;
                }
                for (auto *view : dialog->findChildren<QTreeView *>()) {
                    if (!view->isVisible() || !view->model())
                        continue;
                    // The roster can receive a nickname while the picker is opening.
                    // Select the intended peer by its stable contact role.
                    const auto *model = view->model();
                    if (pickerRows != model->rowCount()) {
                        pickerRows = model->rowCount();
                        qInfo() << "FORWARD PICKER ROWS" << pickerRows;
                    }
                    const auto matches = model->match(model->index(0, 0), ContactListModel::JidRole,
                                                      peer, 1,
                                                      Qt::MatchExactly | Qt::MatchRecursive);
                    if (matches.isEmpty())
                        continue;
                    const auto index = matches.first();
                    view->setCurrentIndex(index);
                    view->selectionModel()->select(index, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
                    for (auto *button : dialog->findChildren<QPushButton *>()) {
                        if (button->text() != "Forward" || !button->isEnabled())
                            continue;
                        forwardStep = 2;
                        button->click();
                        qInfo().noquote() << "FORWARD SUBMITTED" << phase;
                        return;
                    }
                }
            }
        }
    }

    void omemoStep()
    {
        const bool longTest = qEnvironmentVariableIsSet("PSI_UI_OMEMO_HISTORY")
            || qEnvironmentVariableIsSet("PSI_UI_OMEMO_FILE");
        if (elapsed.elapsed() > (!forwardSave.isEmpty() ? 900000 : longTest ? 420000 : 120000)) {
            qCritical().noquote() << "UI-PROBE OMEMO RENDERED:" << otrRenderedMessages();
            fail("First-contact OMEMO timed out");
            return;
        }
        if (qEnvironmentVariableIsSet("PSI_UI_SELF_CHAT")) {
            selfChatStep(qEnvironmentVariable("PSI_UI_OMEMO_ROLE") == "alice");
            return;
        }
        if (qEnvironmentVariable("PSI_UI_OMEMO_ROLE") == "cleanup-restart") {
            if (stage == 0) {
                int rooms = 0;
                for (auto *widget : QApplication::allWidgets())
                    if (widget->inherits("GCMainDlg") && widget->isVisible())
                        ++rooms;
                if (rooms != 2)
                    return;
                stage = 3;
            }
            cleanupStep(true);
            return;
        }
        if (qEnvironmentVariable("PSI_UI_OMEMO_ROLE") == "shared") {
            sharedRoomStep();
            return;
        }
        const bool alice = qEnvironmentVariable("PSI_UI_OMEMO_ROLE") == "alice";
        const auto profile = qEnvironmentVariable("PSI_UI_OMEMO_PROFILE");
        const bool ox = profile == "openpgp-ox";
        const bool pgp = ox || profile == "openpgp";
        const bool otr = profile == "otr";
        const bool liveRtt = ox || otr;
        const QString method = (pgp || otr) ? profile : QStringLiteral("omemo");
        const QString warmup = QStringLiteral("otr-ui-first-contact-warmup");
        const QString warmupReply = QStringLiteral("otr-ui-first-contact-warmup-reply");
        const QString peer = alice ? QStringLiteral("user02@localhost") : QStringLiteral("user01@localhost");
        const QString first = QStringLiteral("omemo-ui-first-contact-alice");
        const QString draft = QStringLiteral("omemo-ui-followup-draft");
        const QString reply = QStringLiteral("omemo-ui-first-contact-bob");
        const QString ack = QStringLiteral("omemo-ui-first-contact-ack");
        if (!alice && !forwardSave.isEmpty() && forwardPhase == "file" && forwardStep == 3) {
            if (auto *dialog = qobject_cast<QFileDialog *>(QApplication::activeModalWidget())) {
                if (dialog->acceptMode() != QFileDialog::AcceptSave
                    || dialog->windowTitle() != "Forward file — Save a new copy") {
                    fail("Unexpected forwarding destination dialog");
                    return;
                }
                forwardStep = 4;
                dialog->selectFile(forwardSave);
                QMetaObject::invokeMethod(dialog, "accept", Qt::QueuedConnection);
                return;
            }
        }
        // AddUserDlg displays a modal success message inside its Add slot.
        for (auto *widget : QApplication::topLevelWidgets()) {
            auto *box = qobject_cast<QMessageBox *>(widget);
            if (!box || !box->isVisible())
                continue;
            if (!alice && forwardPhase == "file" && forwardStep == 2 && box->windowTitle() == "Forward file"
                && (!forwardSave.isEmpty() || qEnvironmentVariable("PSI_UI_OMEMO_PROFILE") == "omemo2"
                        ? box->text().startsWith("Download " + forwardName + " (")
                            && box->text().contains("and upload a new unencrypted copy")
                        : box->text().startsWith("Upload a new unencrypted copy of forward.png"))
                && box->text().contains("user03@localhost") && box->text().contains("user02@localhost")
                && box->defaultButton() == box->button(QMessageBox::Cancel) && box->button(QMessageBox::Yes)) {
                forwardStep = 3;
                // The save dialog uses a nested event loop. Keep the probe timer free to drive it.
                QTimer::singleShot(0, box, [box] {
                    box->button(QMessageBox::Yes)->click();
                    qInfo("FORWARD FILE CONFIRMED");
                });
                return;
            }
            if (box->text().contains("Added " + peer + " to your roster.")) {
                box->accept();
                return;
            }
            qCritical().noquote() << "UI-PROBE UNEXPECTED MESSAGE BOX:" << box->windowTitle()
                                  << box->text() << box->informativeText() << box->detailedText();
            box->reject();
            fail("Unexpected modal dialog in encryption scenario");
            return;
        }
        if (stage == 0) {
            if (!omemoBarrier("add"))
                return;
            for (auto *widget : QApplication::topLevelWidgets()) {
                if (widget->inherits("MainWin")) {
                    stage = 1;
                    if (!QDesktopServices::openUrl(QUrl("xmpp:" + peer + "?roster")))
                        fail("Could not open Add Contact");
                    return;
                }
            }
        } else if (stage == 1) {
            for (auto *widget : QApplication::topLevelWidgets()) {
                if (!widget->inherits("AddUserDlg") || !widget->isVisible())
                    continue;
                auto *jid = widget->findChild<QLineEdit *>("le_jid");
                auto *nick = widget->findChild<QLineEdit *>("le_nick");
                auto *auth = widget->findChild<QCheckBox *>("ck_authreq");
                auto *add = widget->findChild<QPushButton *>("pb_add");
                if (!jid || !nick || !auth || !add) {
                    fail("Add Contact fields missing");
                    return;
                }
                jid->setText(peer);
                nick->setText(peer);
                auth->setChecked(true);
                stage = 2;
                qInfo("UI-PROBE OMEMO ADD READY");
                return;
            }
        } else if (stage == 2) {
            if (!omemoBarrier("submit"))
                return;
            for (auto *widget : QApplication::topLevelWidgets()) {
                if (!widget->inherits("AddUserDlg") || !widget->isVisible())
                    continue;
                auto *add = widget->findChild<QPushButton *>("pb_add");
                if (!add)
                    return;
                stage = 3;
                // AddUserDlg::ok runs a nested event loop for the success
                // message box. Leave the timer callback before clicking so
                // the same timer can dismiss that modal dialog.
                QTimer::singleShot(0, add, [this, add] {
                    add->click();
                    if (timer.isActive())
                        qInfo("UI-PROBE OMEMO ADDED");
                });
                return;
            }
        } else if (stage == 3) {
            if (!omemoBarrier("chat"))
                return;
            stage = 4;
            if (!QDesktopServices::openUrl(QUrl("xmpp:" + peer + "?message;type=chat")))
                fail("Could not open new contact's chat");
        } else if (stage == 4 || stage == 19) {
            for (auto *widget : QApplication::allWidgets()) {
                if (!widget->inherits("ChatDlg"))
                    continue;
                chat = widget;
                if (qEnvironmentVariableIsSet("PSI_UI_FORWARD") && !omemoBarrier("forward-plain-done")) {
                    probeForward(alice, false, peer, QStringLiteral("forward-plain-source  🦊"));
                    return;
                }
                if (qEnvironmentVariableIsSet("PSI_UI_FORWARD") && !omemoBarrier("forward-file-done")) {
                    probeForward(alice, false, QStringLiteral("user03@localhost"), QStringLiteral("forward-caption"), true);
                    return;
                }
                auto *menu = encryptionMenu(chat);
                if (!menu || !QMetaObject::invokeMethod(menu, "aboutToShow", Qt::DirectConnection))
                    return;
                auto *extra = menu->findChild<QMenu *>("encryptionExtraMenu", Qt::FindDirectChildrenOnly);
                if (stage == 4) {
                    if (!hasEncryptionSelection(menu, {}) || extra) {
                        fail("Fresh plaintext chat has an encryption method or extras");
                        return;
                    }
                    if (alice || pgp || otr) {
                        for (auto *action : menu->actions()) {
                            if (action->data().toString() == method && action->isEnabled()) {
                                action->trigger();
                                stage = 19; // Reopen the menu for the selected method.
                                break;
                            }
                        }
                        return;
                    }
                } else if (!hasEncryptionSelection(menu, method) || !extra
                           || !extra->findChildren<QMenu *>().isEmpty()) {
                    fail("Expected a flat Extra menu for the selected encryption method");
                    return;
                } else if (pgp) {
                    // Only the real signed presence verification can assign
                    // the already imported peer key to this fresh contact.
                    auto *unassign = extra->findChild<QAction *>("unassignOpenPgpKey", Qt::FindDirectChildrenOnly);
                    if (!unassign || !unassign->isVisible())
                        return;
                    qInfo("UI-PROBE OPENPGP SIGNED PRESENCE");
                } else if (!otr) {
                    auto *diagnostics = extra->findChild<QAction *>("omemoDiagnosticsAction");
                    auto *showDevices = extra->findChild<QAction *>("omemoDevicesAction");
                    if (!diagnostics || !showDevices || extra->actions().size() != 2) {
                        fail("Missing OMEMO diagnostics or device list action");
                        return;
                    }
                    diagnostics->trigger();
                    auto *viewer = chat->findChild<QDialog *>("omemoDiagnostics");
                    auto *log = viewer ? viewer->findChild<QPlainTextEdit *>() : nullptr;
                    if (!log || !log->isReadOnly() || log->maximumBlockCount() != 50) {
                        fail("Expected a bounded read-only OMEMO diagnostic log");
                        return;
                    }
                    viewer->close();
                    showDevices->trigger();
                    auto *devices = chat->findChild<QDialog *>("omemoDeviceList");
                    auto *keys = devices ? devices->findChild<QTreeWidget *>() : nullptr;
                    auto *copy = devices ? devices->findChild<QPushButton *>("copyOmemoFingerprint") : nullptr;
                    if (!keys || keys->wordWrap() || keys->columnCount() != 5 || !keys->currentItem()
                        || keys->currentItem()->text(0).isEmpty() || !keys->currentItem()->text(1).toUInt()
                        || keys->currentItem()->text(4).isEmpty() || !copy) {
                        fail("Expected device name, numeric ID and single-line own OMEMO fingerprint");
                        return;
                    }
                    copy->click();
                    if (QApplication::clipboard()->text() != keys->currentItem()->text(4)) {
                        fail("Copy did not preserve the whole OMEMO fingerprint");
                        return;
                    }
                    devices->reject();
                }
                if (pgp && !ox && !checkPausedRtt(chat)) {
                    fail("OpenPGP must pause live text instead of exposing an unencrypted draft");
                    return;
                }
                stage = 5;
                qInfo("UI-PROBE OMEMO CHAT READY");
                return;
            }
        } else if (stage == 5) {
            if (!omemoBarrier("send"))
                return;
            if (otr) {
                // OTR must establish its own session through an ordinary
                // encrypted message before any RTT packet is eligible.
                stage = 13;
                if (alice && !sendChatMessage(chat, warmup))
                    fail("Could not establish OTR session");
                return;
            }
            if (liveRtt) {
                stage = 14;
                return;
            }
            stage = pgp ? 7 : 6;
            if (alice && !sendChatMessage(chat, first)) {
                fail("Could not send initial OMEMO message");
                return;
            }
            if (alice && !pgp) {
                auto *edit = composer(chat);
                if (!edit) {
                    fail("Missing OMEMO composer");
                    return;
                }
                edit->setPlainText(draft);
            }
        } else if (stage == 13) {
            if (!otrRenderedMessages().contains(alice ? warmupReply : warmup))
                return;
            if (!alice && !sendChatMessage(chat, warmupReply)) {
                fail("Could not send encrypted OTR warmup reply");
                return;
            }
            qInfo("UI-PROBE OTR RTT SESSION READY");
            stage = 14;
        } else if (stage == 14) {
                if (otr && !omemoBarrier("rtt"))
                    return;
                auto *action = chat->findChild<QAction *>(QStringLiteral("chat_rtt"));
                if (!action) {
                    fail("Encrypted RTT action missing");
                    return;
                }
                if (!action->isChecked())
                    action->trigger();
                if (!action->statusTip().startsWith(QStringLiteral("Sharing live text.")))
                    return; // Wait for the peer's resource and advertised capabilities.
                // Start at the live tail, not at an archived message selected
                // by initial history restoration.
                for (auto *area : chat->findChildren<QAbstractScrollArea *>()) {
                    if (area->inherits("MamChatWidget")) {
                        area->verticalScrollBar()->triggerAction(QAbstractSlider::SliderToMaximum);
                        break;
                    }
                }
                for (auto *editor : chat->findChildren<QTextEdit *>()) {
                    if (!editor->isReadOnly()) {
                        editor->setPlainText(alice ? QStringLiteral("private RTT alice") : QStringLiteral("private RTT bob"));
                        oxDraftStarted = elapsed.elapsed();
                        stage = 10;
                        return;
                    }
                }
                fail("Encrypted RTT composer missing");
                return;
        } else if (stage == 10 || stage == 16) {
            auto expected = alice ? QStringLiteral("private RTT bob") : QStringLiteral("private RTT alice");
            if (stage == 16)
                expected += QStringLiteral(" edited");
            const auto drafts = chat->findChildren<QTextEdit *>(QStringLiteral("mamRttBody"));
            for (auto *body : drafts) {
                if (!body->isReadOnly() || !body->isVisible() || !body->toPlainText().contains(expected))
                    continue;
                if (otr && stage == 10) {
                    qInfo("UI-PROBE OTR RTT DRAFT RECEIVED BEFORE SEND");
                    stage = 15;
                } else {
                    qInfo(otr ? "UI-PROBE OTR RTT EDIT RECEIVED BEFORE SEND"
                              : "UI-PROBE OX RTT DRAFT RECEIVED BEFORE SEND");
                    stage = 11;
                }
                return;
            }
            if (!tracedOxDraft && elapsed.elapsed() - oxDraftStarted > 2000) {
                tracedOxDraft = true;
                for (auto *area : chat->findChildren<QAbstractScrollArea *>()) {
                    if (area->inherits("MamChatWidget"))
                        qInfo() << "UI-PROBE OX timeline" << area->viewport()->size()
                                << area->verticalScrollBar()->value() << area->verticalScrollBar()->maximum();
                }
                qInfo() << "UI-PROBE OX materialized drafts" << drafts.size();
                for (auto *body : drafts)
                    qInfo() << "UI-PROBE OX draft widget" << body->isVisible() << body->isReadOnly()
                            << body->toPlainText().size() << body->geometry();
            }
            return;
        } else if (stage == 15) {
            if (!omemoBarrier("edit-rtt"))
                return;
            for (auto *editor : chat->findChildren<QTextEdit *>()) {
                if (editor->isReadOnly())
                    continue;
                editor->moveCursor(QTextCursor::End);
                editor->insertPlainText(QStringLiteral(" edited"));
                stage = 16;
                return;
            }
            fail("OTR RTT composer missing for edit");
        } else if (stage == 11) {
            if (!omemoBarrier("commit-rtt"))
                return;
            if (!sendChatMessage(chat, alice ? first : reply)) {
                fail("Could not commit encrypted live draft");
                return;
            }
            stage = 12;
        } else if (stage == 12) {
            if (!otrRenderedMessages().contains(alice ? reply : first))
                return;
            if (otrRenderedMessages().contains(alice ? "private RTT bob" : "private RTT alice"))
                return; // The received final message must replace the temporary draft.
            if (otr)
                qInfo("UI-PROBE OTR RTT FINAL REPLACED DRAFT");
            qInfo("UI-PROBE OMEMO ROUNDTRIP");
            stage = 9;
        } else if (stage == 6 || stage == 18) {
            const bool defer = alice && stage == 6;
            if (reviewOmemo(peer, defer))
                stage = defer ? 17 : 7;
        } else if (stage == 17) {
            auto *retry = chat ? chat->findChild<QPushButton *>("mamRetrySend") : nullptr;
            if (!retry || !retry->isVisible())
                return;
            auto *edit = composer(chat);
            if (!edit || edit->toPlainText() != draft || !retry->isEnabled() || retry->autoDefault()
                || retry->isDefault() || retry->text() != QStringLiteral("Not sent — Retry")) {
                fail("Deferring OMEMO must preserve the draft and offer explicit retry");
                return;
            }
            stage = 18;
            retry->click();
        } else if (stage == 7) {
            if (!chat) {
                fail("Chat disappeared");
                return;
            }
            if (alice && !pgp && !otr) {
                // Replaced timeline widgets live until deleteLater runs. Count only
                // actual, visible message bodies, excluding any preview copies.
                const auto bodies = visibleRoomBodies().join(QLatin1Char('\n'));
                if (!bodies.contains(reply))
                    return;
                auto *edit = composer(chat);
                if (!edit || edit->toPlainText() != draft) {
                    fail("Retry changed the next OMEMO draft");
                    return;
                }
                const int copies = bodies.count(first);
                if (copies != 1) {
                    qCritical("UI-PROBE OMEMO RETRY visible copies=%d", copies);
                    fail("Expected exactly one original OMEMO message after retry");
                    return;
                }
                edit->clear();
                qInfo("UI-PROBE OMEMO EXPLICIT RETRY");
            } else if (!otrRenderedMessages().contains(alice ? reply : first)) {
                return;
            }
            auto *menu = encryptionMenu(chat);
            if (!menu || !QMetaObject::invokeMethod(menu, "aboutToShow", Qt::DirectConnection)
                || !hasEncryptionSelection(menu, method)) {
                fail("Encrypted chat did not retain/select the encryption method");
                return;
            }
            stage = 8;
            if (!sendChatMessage(chat, alice ? ack : reply))
                fail("Could not send encrypted reply");
        } else if (stage == 8) {
            if (!alice && !otrRenderedMessages().contains(ack))
                return;
            qInfo("UI-PROBE OMEMO ROUNDTRIP");
            stage = 9;
        } else if (stage == 9 && qEnvironmentVariableIsSet("PSI_UI_FORWARD")
                   && !omemoBarrier("forward-encrypted-done")) {
            probeForward(alice, true, peer, first);
        } else if (stage == 9 && !pgp && !otr && omemoBarrier("history-start")) {
            auto *area = qobject_cast<QAbstractScrollArea *>(historyTimeline());
            if (!area) {
                fail("Native history timeline missing");
                return;
            }
            area->verticalScrollBar()->triggerAction(QAbstractSlider::SliderToMaximum);
            stage = 20;
        } else if (stage >= 20 && stage <= 22) {
            omemoHistoryStep(alice);
        } else if (stage == 9 && (alice || !omemoBarrier("solo")) && omemoBarrier("room-start")) {
            for (auto *room : QApplication::allWidgets()) {
                if (!room->inherits("GCMainDlg") || !room->isVisible())
                    continue;
                auto *menu = encryptionMenu(room);
                if (!menu || !QMetaObject::invokeMethod(menu, "aboutToShow", Qt::DirectConnection))
                    return;
                if (!hasEncryptionSelection(menu, method)) {
                    for (auto *action : menu->actions()) {
                        if (action->isEnabled() && action->data().toString() == method) {
                            action->trigger();
                            break;
                        }
                    }
                    return;
                }
                if (qEnvironmentVariableIsSet("PSI_UI_HIDDEN_MUC_ROSTER")) {
                    auto *roster = room->findChild<QTreeView *>(QStringLiteral("lv_users"));
                    auto *splitter = room->findChild<QSplitter *>(QStringLiteral("hsplitter"));
                    if (!roster || !splitter || splitter->indexOf(roster) < 0
                        || splitter->sizes().value(splitter->indexOf(roster), -1) != 0) {
                        fail("MUC Jingle test requires a collapsed participant list");
                        return;
                    }
                }
                rosterChat = chat;
                chat = room;
                fileRoom = room;
                room->raise();
                QApplication::setActiveWindow(room->window());
                qInfo("UI-PROBE OMEMO ROOM READY");
                stage = 40;
                return;
            }
        } else if (stage == 40 && omemoBarrier("room-original")) {
            stage = 45;
            if (alice && !sendChatMessage(chat, QStringLiteral("omemo-ui-room-original")))
                fail("Could not send the original MUC message");
        } else if (stage == 45 && visibleRoomBodies().contains(QStringLiteral("omemo-ui-room-original"))) {
            qInfo("UI-PROBE OMEMO ROOM ORIGINAL");
            stage = 46;
        } else if (stage == 46 && omemoBarrier("solo-last")) {
            stage = 51;
            if (!sendChatMessage(chat, QStringLiteral("omemo-ui-room-last")))
                fail("Could not send as last occupant");
        } else if (stage == 51 && visibleRoomBodies().contains(QStringLiteral("omemo-ui-room-last"))) {
            qInfo("UI-PROBE SOLO LAST");
            stage = 49;
        } else if (stage == 46 && omemoBarrier("room-edit")) {
            stage = 47;
            if (alice) {
                auto *edit = composer(chat);
                if (!edit || !edit->document()->isEmpty()) {
                    fail("Expected an empty MUC composer");
                    return;
                }
                edit->setFocus();
                QTest::keyClick(edit, Qt::Key_Up);
                if (!edit->property("correction").toBool()
                    || edit->toPlainText() != QStringLiteral("omemo-ui-room-original")
                    || !sendChatMessage(chat, QStringLiteral("omemo-ui-room-revised")))
                    fail("Could not edit the last MUC message");
            }
        } else if (stage == 47) {
            const auto rendered = visibleRoomBodies();
            if (!rendered.contains(QStringLiteral("omemo-ui-room-revised")))
                return;
            if (rendered.contains(QStringLiteral("omemo-ui-room-original"))
                || rendered.count(QStringLiteral("omemo-ui-room-revised")) != 1) {
                fail("MUC correction rendered as a separate message");
                return;
            }
            if (!historyTimeline()->findChild<QWidget *>(QStringLiteral("mamEditedIndicator"))) {
                fail("Missing edit indicator on corrected MUC message");
                return;
            }
            qInfo("UI-PROBE OMEMO ROOM CORRECTED");
            stage = 48;
        } else if ((stage == 9 || stage == 23 || stage == 48) && omemoBarrier("file-start")) {
            auto *area = qobject_cast<QAbstractScrollArea *>(historyTimeline());
            if (!area) {
                fail("Native file sharing timeline missing");
                return;
            }
            area->verticalScrollBar()->triggerAction(QAbstractSlider::SliderToMaximum);
            stage = 30;
        } else if (stage >= 30 && stage <= 35) {
            omemoFileStep(alice);
        } else if (stage == 36 && otr) {
            const auto remoteCaption = alice ? QStringLiteral("omemo-ui-file-caption-bob")
                                             : QStringLiteral("omemo-ui-file-caption-alice");
            if (!otrRenderedMessages().contains(remoteCaption))
                return;
            qInfo("UI-PROBE OTR FILE CAPTION RECEIVED");
            stage = 37;
        } else if (stage == 36 && omemoBarrier("private-open")) {
            stage = 41;
            // Exercise the room's actual occupant action, with the roster chat still open.
            QTimer::singleShot(0, this, [this] {
                auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
                if (menu) {
                    for (auto *action : menu->actions()) {
                        if (action->data().toInt() == 1 && action->isEnabled()) {
                            menu->setActiveAction(action);
                            QTest::keyClick(menu, Qt::Key_Return);
                            return;
                        }
                    }
                    menu->close();
                }
                fail("Could not select the room private chat action");
            });
            const QString nick = alice ? QStringLiteral("Bob") : QStringLiteral("Alice");
            if (!QMetaObject::invokeMethod(chat, "doContactContextMenu", Qt::DirectConnection, Q_ARG(QString, nick)))
                fail("Missing room occupant menu");
        } else if (stage == 41) {
            for (auto *widget : QApplication::allWidgets()) {
                if (widget != rosterChat.data() && widget->inherits("ChatDlg") && widget->isVisible()) {
                    chat = widget;
                    stage = 42;
                    qInfo("UI-PROBE OMEMO PRIVATE READY");
                    return;
                }
            }
        } else if (stage == 42 && omemoBarrier("private-send")) {
            stage = 43;
            if (!sendChatMessage(chat, alice ? QStringLiteral("omemo-ui-private-alice")
                                             : QStringLiteral("omemo-ui-private-bob")))
                fail("Could not send private room message");
        } else if (stage == 43) {
            if (!otrRenderedMessages().contains(alice ? QStringLiteral("omemo-ui-private-bob")
                                                      : QStringLiteral("omemo-ui-private-alice")))
                return;
            qInfo("UI-PROBE OMEMO PRIVATE RECEIVED");
            stage = 44;
        } else if (stage == 44 && omemoBarrier("room-close")) {
            if (!fileRoom) {
                fail("Room disappeared before explicit close");
                return;
            }
            stage = 50;
            auto *window = fileRoom->window();
            if (alice) {
                if (!window->inherits("TabDlg")
                    || !QMetaObject::invokeMethod(window, "tabCloseRequested", Qt::DirectConnection, Q_ARG(int, 0)))
                    fail("Could not close the only MUC tab");
            } else if (window != fileRoom.data() || !fileRoom->close()) {
                fail("Could not close the standalone MUC window");
            }
        } else if (stage == 50 && !fileRoom) {
            qInfo("UI-PROBE MUC CLOSED");
            stage = 49;
        } else if (stage == 36 && omemoBarrier("file-rename")) {
            stage = 32;
        } else if ((stage == 9 || stage == 23 || stage == 36 || stage == 37 || stage == 49) && omemoBarrier("finish")) {
            timer.stop();
            qInfo("UI-PROBE PASS: first-contact OMEMO");
            for (auto *widget : QApplication::topLevelWidgets())
                if (widget->inherits("MainWin"))
                    QMetaObject::invokeMethod(widget, "closeProgram", Qt::QueuedConnection);
        }
    }

    void step()
    {
        if (qEnvironmentVariableIsSet("PSI_UI_OMEMO_ROLE")) {
            omemoStep();
            return;
        }
        if (elapsed.elapsed() > (qEnvironmentVariableIsSet("PSI_UI_DELETE_TEST") ? 55000 : 40000)) {
            fail("Timed out");
            return;
        }
        if (stage == 0) {
            for (auto *widget : QApplication::topLevelWidgets()) {
                if (widget->inherits("MainWin")) {
                    QMetaObject::invokeMethod(widget, "doOptions", Qt::QueuedConnection);
                    stage = 1;
                    return;
                }
            }
        } else if (stage == 1) {
            for (auto *widget : QApplication::topLevelWidgets()) {
                if (!widget->inherits("OptionsDlg"))
                    continue;
                options = widget;
                if (qEnvironmentVariableIsSet("PSI_UI_OVERSIZED_OPTIONS")) {
                    const QRect area = options->screen()->availableGeometry();
                    if (!checkGroupchatOptions(qEnvironmentVariableIsSet("PSI_UI_CHAT_TEST"))) {
                        fail("Incorrect default or restored groupchat notification settings");
                        return;
                    }
                    if (!area.contains(options->frameGeometry())) {
                        fail("Restored Options frame exceeds the screen work area");
                        return;
                    }
                }
                if (qEnvironmentVariableIsSet("PSI_UI_OTR_TEST") && !checkedOtrSettings) {
                    if (!checkOtrSettings(widget))
                        return;
                    checkedOtrSettings = true;
                }
                if (prosody()) {
                    QMetaObject::invokeMethod(options, "doApply", Qt::DirectConnection);
                    options->hide();
                    stage = 3;
                    return;
                }
                for (auto *list : widget->findChildren<QListWidget *>())
                    for (int row = 0; row < list->count(); ++row)
                        if (list->item(row)->data(Qt::UserRole).toString() == "accounts")
                            list->setCurrentRow(row);
                for (auto *tabs : widget->findChildren<QTabWidget *>()) {
                    for (int index = 0; index < tabs->count(); ++index) {
                        if (tabs->tabText(index) == "Serverless") {
                            tabs->setCurrentIndex(index);
                            stage = 2;
                            return;
                        }
                    }
                }
            }
        } else if (stage == 2) {
            auto *enabled   = options->findChild<QCheckBox *>("serverlessEnabled");
            auto *name      = options->findChild<QLineEdit *>("serverlessName");
            auto *networkInterface = options->findChild<QComboBox *>("serverlessInterface");
            if (!enabled || !name || !networkInterface) {
                fail("Settings fields missing");
                return;
            }
            if (!enabled->isEnabled()) {
                fail("Serverless not supported");
                return;
            }
            if (name->text() != qEnvironmentVariable("PSI_UI_EXPECTED_NAME", "Saved user")) {
                fail("Name not restored from profile");
                return;
            }
            const int index = networkInterface->findData("lo");
            if (index < 0) {
                fail("Loopback test interface missing");
                return;
            }
            name->setText("UI Alice");
            networkInterface->setCurrentIndex(index);
            enabled->setChecked(true);
            QMetaObject::invokeMethod(options, "doApply", Qt::QueuedConnection);
            stage = 3;
        } else if (stage == 3) {
            if (!prosody()) {
                auto *status = options->findChild<QLabel *>("serverlessStatus");
                if (!status || status->text() != "Online on the local network")
                    return;
                bool roster = false;
                for (auto *widget : QApplication::topLevelWidgets())
                    if (widget->inherits("MainWin"))
                        for (auto *view : widget->findChildren<QTreeView *>())
                            if (view->model() && contains(view->model(), {}, "Local network"))
                                roster = true;
                if (!roster) {
                    fail("Serverless account missing from roster model");
                    return;
                }
                options->grab().save(qEnvironmentVariable("PSI_UI_SCREENSHOT"));
                qInfo("UI-PROBE ONLINE: settings applied and account visible in roster");
                if (!qEnvironmentVariableIsSet("PSI_UI_CHAT_TEST")) {
                    disable();
                    return;
                }
            }
            for (auto *widget : QApplication::topLevelWidgets()) {
                if (!widget->inherits("MainWin"))
                    continue;
                for (auto *view : widget->findChildren<QTreeView *>()) {
                    if (!view->model() || !view->isVisible())
                        continue;
                    const auto peer = findPeer(view->model());
                    if (!peer.isValid())
                        continue;
                    if (options)
                        options->hide();
                    view->expandAll();
                    view->setCurrentIndex(peer);
                    view->scrollTo(peer);
                    view->setFocus();
                    QTest::keyClick(view, Qt::Key_Return);
                    stage = 4;
                    return;
                }
            }
        } else if (stage == 4) {
            for (auto *widget : QApplication::allWidgets()) {
                if (!widget->inherits("ChatDlg"))
                    continue;
                chat = widget;
                const bool otrTest = qEnvironmentVariableIsSet("PSI_UI_OTR_TEST");
                const bool incoming = otrTest && qEnvironmentVariableIsSet("PSI_UI_OTR_INCOMING_TEST");
                if (!otrTest && !qEnvironmentVariableIsSet("PSI_UI_DELETE_TEST")
                    && !checkComposerAutoResize(widget)) {
                    fail("Auto-resize Apply did not preserve the live composer and draft");
                    return;
                }
                if (otrTest) {
                    auto *menu = encryptionMenu(widget);
                    if (!menu || !QMetaObject::invokeMethod(menu, "aboutToShow", Qt::DirectConnection)
                        || !hasEncryptionSelection(menu, {})) {
                        fail("New chat is missing its initial encryption menu selection");
                        return;
                    }
                    if (menu->findChild<QMenu *>("encryptionExtraMenu", Qt::FindDirectChildrenOnly)) {
                        fail("Plaintext chat has an Extra menu");
                        return;
                    }
                    if (incoming) {
                        // Persist plaintext, just as the incoming plaintext
                        // downgrade does. An authenticated reply must restore
                        // encryption even when an empty preference exists.
                        for (auto *action : menu->actions()) {
                            if (action->isCheckable() && action->data().toString().isEmpty()) {
                                action->trigger();
                                break;
                            }
                        }
                    } else {
                        for (auto *action : menu->actions()) {
                            if (action->data().toString() == "otr" && action->isEnabled()) {
                                action->trigger();
                                break;
                            }
                        }
                        if (!hasEncryptionSelection(menu, QStringLiteral("otr"))) {
                            fail("Selecting OTR did not update the checked encryption method");
                            return;
                        }
                        if (!QMetaObject::invokeMethod(menu, "aboutToShow", Qt::DirectConnection)
                            || !checkOtrExtraMenu(menu, false)) {
                            fail("OTR extras are missing or allow session actions before negotiation");
                            return;
                        }
                        if (!checkPausedRtt(widget)) {
                            fail("OTR must pause live text instead of exposing an unencrypted draft");
                            return;
                        }
                    }
                }
                const auto first = incoming ? QStringLiteral("serverless-otr-start")
                                            : QStringLiteral("serverless-ui-test");
                if (!sendChatMessage(widget, first)
                    || (otrTest && !incoming && !sendChatMessage(widget, QStringLiteral("serverless-ui-test-queued")))) {
                    fail("Chat send action or editor missing");
                    return;
                }
                stage = 5;
                return;
            }
        } else if (stage == 5) {
            if (!chat) {
                fail("Chat disappeared");
                return;
            }
            if (qEnvironmentVariableIsSet("PSI_UI_OTR_TEST")) {
                const bool incoming = qEnvironmentVariableIsSet("PSI_UI_OTR_INCOMING_TEST");
                const auto rendered = otrRenderedMessages();
                if (rendered.contains("Unverified OTR subject") || rendered.contains("?OTR:")) {
                    fail("Unauthenticated OTR content appeared in the chat");
                    return;
                }
                if (!rendered.contains("OTR response <b>literal</b>"))
                    return;
                if (qEnvironmentVariableIsSet("PSI_UI_OTR_LEGACY_TEST")) {
                    if (rendered.contains("<b>legacy formatted</b>")) {
                        fail("Legacy OTR HTML was rendered as literal markup");
                        return;
                    }
                    if (!rendered.contains("legacy formatted"))
                        return;
                }
                if (incoming && !sentOtrReply) {
                    auto *menu = encryptionMenu(chat);
                    if (!menu || !hasEncryptionSelection(menu, QStringLiteral("otr"))) {
                        fail("The peer started OTR but the chat still shows the old encryption choice");
                        return;
                    }
                    QMetaObject::invokeMethod(menu, "aboutToShow", Qt::DirectConnection);
                    if (!hasEncryptionSelection(menu, QStringLiteral("otr"))
                        || !checkPausedRtt(chat)
                        || !sendChatMessage(chat, QStringLiteral("serverless-ui-test"))) {
                        fail("Could not reply using the auto-selected OTR method");
                        return;
                    }
                    qInfo("UI-PROBE OTR SELECTION: incoming OTR updated the check mark");
                    sentOtrReply = true;
                    return;
                }
                if (!incoming || rendered.contains("OTR reply accepted")) {
                    auto *menu = encryptionMenu(chat);
                    if (!menu || !QMetaObject::invokeMethod(menu, "aboutToShow", Qt::DirectConnection)
                        || !checkOtrExtraMenu(menu, true, true)) {
                        fail("OTR Extra menu did not follow the secure session and selection lifetime");
                        return;
                    }
                    qInfo("UI-PROBE OTR MESSAGES: encrypted reply rendered as authenticated literal text");
                    if (prosody()) {
                        timer.stop();
                        qInfo("UI-PROBE PASS: Prosody OTR round trip");
                        if (options)
                            options->close();
                        for (auto *widget : QApplication::topLevelWidgets())
                            if (widget->inherits("MainWin"))
                                QMetaObject::invokeMethod(widget, "closeProgram", Qt::QueuedConnection);
                    } else {
                        disable();
                    }
                }
                return;
            }
            int copies = 0;
            for (auto *text : chat->findChildren<QTextEdit *>())
                if (text->isReadOnly() && text->inherits("ChatMessageText")
                    && text->toPlainText().contains("serverless-ui-test"))
                    ++copies;
            bool echoedFile = false;
            for (auto *preview : chat->findChildren<QWidget *>("mamFilePreview"))
                for (auto *label : preview->findChildren<QLabel *>())
                    echoedFile |= label->text().contains("peer-file.bin");
            if (copies < 2 || !echoedFile)
                return;
            qInfo("UI-PROBE MESSAGES: outgoing and echoed message rendered in the native chat");
            if (qEnvironmentVariableIsSet("PSI_UI_DELETE_TEST")) {
                if (deletionStarted < 0)
                    deletionStarted = elapsed.elapsed();
                if (elapsed.elapsed() - deletionStarted < 1500)
                    return;
                QList<QTextEdit *> messages;
                for (auto *text : chat->findChildren<QTextEdit *>())
                    if (text->isReadOnly() && text->inherits("ChatMessageText")
                        && text->toPlainText().contains("serverless-ui-test"))
                        messages.append(text);
                QWidget *row = messages.last();
                while (row && !row->property("_psiMamRowKey").isValid())
                    row = row->parentWidget();
                if (!row) {
                    fail("Incoming message row missing");
                    return;
                }
                QContextMenuEvent menuEvent(QContextMenuEvent::Mouse, QPoint(3, 3), row->mapToGlobal(QPoint(3, 3)));
                QApplication::sendEvent(row, &menuEvent);
                auto *menu   = chat->findChild<QMenu *>("mamMessageContextMenu");
                auto *remove = menu ? menu->findChild<QAction *>("mamDeleteLocally") : nullptr;
                if (!remove) {
                    fail("Delete locally action missing");
                    return;
                }
                remove->trigger();
                menu->close();
                deletionStarted = elapsed.elapsed();
                stage           = 8;
            } else {
                if (!checkComposerHistoryShortcuts(chat)) {
                    fail("Composer correction/history shortcut behavior is incorrect");
                    return;
                }
                if (!checkChatEscapeModes(chat)) {
                    fail("Escape did not cancel message selection or chat search");
                    return;
                }
                auto *window = chat->window();
                if (!window->inherits("TabDlg") || window->close() || !window->isMinimized()
                    || !chat || chat->window() != window) {
                    fail("Closing the tabbed window did not minimize it with the chat intact");
                    return;
                }
                window->showNormal();
                qInfo("UI-PROBE TABS: window close preserved the active chat");
                disable();
            }
        } else if (stage == 8) {
            int visible = 0;
            for (auto *text : chat->findChildren<QTextEdit *>()) {
                if (!text->isReadOnly() || !text->inherits("ChatMessageText"))
                    continue;
                if (text->toPlainText().contains("serverless-ui-correction")) {
                    fail("A future correction resurrected the deleted message");
                    return;
                }
                visible += text->toPlainText().contains("serverless-ui-test");
            }
            if (elapsed.elapsed() - deletionStarted < 2000)
                return;
            if (visible != 1) {
                fail("Deleted message remained or reappeared");
                return;
            }
            if (elapsed.elapsed() - deletionStarted < 8000)
                return;
            qInfo("UI-PROBE LOCAL-DELETION: committed, replay and correction stayed hidden");
            disable();
        } else if (stage == 7) {
            auto *status = options->findChild<QLabel *>("serverlessStatus");
            const QString value = status ? status->text() : QStringLiteral("<missing>");
            if (value != lastRestartUiStatus) {
                lastRestartUiStatus = value;
                qInfo("UI-PROBE RESTART: UI status=%s", qPrintable(value));
            }
            if (value != "Online on the local network") {
                if (restartOnlineSince >= 0)
                    fail("Serverless went offline after successful restart");
                return;
            }
            // Cross at least one five-second idle poll. A manual enable must
            // not leave an Offline lastManualStatus for auto-away to restore.
            if (qEnvironmentVariableIsSet("PSI_UI_DELETE_TEST")) {
                if (restartOnlineSince < 0)
                    restartOnlineSince = elapsed.elapsed();
                if (elapsed.elapsed() - restartOnlineSince < 5500)
                    return;
            }
            qInfo("UI-PROBE RESTART: a quick disable/enable waits for shutdown and reconnects");
            disable();
        } else if (stage == 6) {
            auto *status = options->findChild<QLabel *>("serverlessStatus");
            if (!status || status->text() != "Disabled")
                return;
            timer.stop();
            qInfo("UI-PROBE PASS: disabled account preserved for history and settings");
            QTimer::singleShot(1000, qApp, [this] {
                if (options)
                    options->close();
                for (auto *widget : QApplication::topLevelWidgets())
                    if (widget->inherits("MainWin"))
                        QMetaObject::invokeMethod(widget, "closeProgram", Qt::QueuedConnection);
            });
        }
    }
};
class ProbePlugin : public QStylePlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QStyleFactoryInterface" FILE "probe.json")
public:
    QStyle *create(const QString &key) override
    {
        if (key.toLower() != "serverless-ui-probe")
            return nullptr;
        QTimer::singleShot(0, qApp, [] { new Driver(qApp); });
        return new QProxyStyle(QStyleFactory::create("Fusion"));
    }
};
#include "gui_driver.moc"
