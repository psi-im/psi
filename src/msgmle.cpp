/*
 * msgmle.cpp - subclass of PsiTextView to handle various hotkeys
 * Copyright (C) 2001-2003  Justin Karneges, Michail Pishchagin
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 */

#include "msgmle.h"
#include "psirichtext.h"
#include <QTextDocumentFragment>
#include <memory>

#include "htmltextcontroller.h"
#include "iconset.h"
#include "psioptions.h"
#include "qiteaudiorecorder.h"
#include "shortcutmanager.h"
#include "spellchecker/spellchecker.h"
#include "spellchecker/spellhighlighter.h"
#include "textutil.h"
#include "widgets/EmojiSupport.h"
#include "widgets/emojiregistry.h"

#include <QAbstractTextDocumentLayout>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QEvent>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QLayout>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QMimeDatabase>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextDocument>
#include <QTimer>
#include <QToolButton>
#include <QtMath>

static const int           TIMEOUT        = 120000; // 2 min maximum time interval
static const int           SECOND         = 1000;
static const int           maxOverlayTime = TIMEOUT / SECOND;
static const QLatin1String smileyOption("options.ui.emoticons.use-emoticons");
static const QLatin1String capOption("options.ui.chat.auto-capitalize");
static const QLatin1String audioMessage("options.media.audio-message");
static const QLatin1String spellOption("options.ui.spell-check.enabled");

namespace {

// Qt reports AltGr as Qt::GroupSwitchModifier and does not treat it as Alt
// while matching shortcuts, so an Alt-based binding never fires for AltGr.
// Depending on the platform and the keyboard layout AltGr arrives alone or
// together with Alt, so both variants are registered.
int firstKeyCode(const QKeySequence &sequence)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    return sequence[0].toCombined();
#else
    return sequence[0];
#endif
}

QList<QKeySequence> withAltGrAliases(const QList<QKeySequence> &keys)
{
    const int alt   = int(Qt::AltModifier);
    const int altGr = int(Qt::GroupSwitchModifier);

    QList<QKeySequence> result;
    const auto          append = [&result](const QKeySequence &key) {
        if (!key.isEmpty() && !result.contains(key))
            result += key;
    };

    for (const QKeySequence &key : keys) {
        append(key);
        // The shortcut editor only captures single-step sequences.
        if (key.count() != 1)
            continue;
        const int code = firstKeyCode(key);
        if (!(code & alt))
            continue;
        const int base = code & ~(alt | altGr);
        append(QKeySequence(base | altGr));
        append(QKeySequence(base | alt | altGr));
    }
    return result;
}

} // namespace

//----------------------------------------------------------------------------
// CapitalLettersController
//----------------------------------------------------------------------------

class CapitalLettersController : public QObject {
    Q_OBJECT
public:
    explicit CapitalLettersController(QTextEdit *parent) : QObject(), te_(parent), enabled_(true)
    {
        connect(te_->document(), &QTextDocument::contentsChange, this, &CapitalLettersController::textChanged);
    }

    ~CapitalLettersController() override = default;

    void setEnabled(bool enabled) { enabled_ = enabled; }
    bool isEnabled() const { return enabled_; }

private:
    void capitalizeChar(int pos, QChar c) { changeChar(pos, c.toUpper()); }

    void decapitalizeChar(int pos, QChar c) { changeChar(pos, c.toLower()); }

    void changeChar(int pos, QChar c)
    {
        QTextCursor cur = te_->textCursor();
        cur.setPosition(pos + 1);
        const QTextCharFormat cf = cur.charFormat();
        cur.deletePreviousChar();
        cur.setCharFormat(cf);
        cur.insertText(c);
    }

public slots:
    void textChanged(int pos, int /*charsRemoved*/, int charsAdded)
    {
        if (enabled_) {
            if (charsAdded == 0) {
                return;
            }
            if (!te_->textCursor().atEnd()) { // Editing the letter in the middle of the text
                return;
            }
            bool capitalizeNext_ = false;

            if (pos == 0 && charsAdded < 3) { // the first letter after the previous message was sent
                capitalizeNext_ = true;
            } else if (charsAdded > 1) { // Insert a piece of text
                return;
            } else {
                static QRegularExpression capitalizeAfter("(?:(?:\\s*\\b\\w{2,}\\b\\s*[.!?]+\\s+)|(?:^\\s*))+(\\w)",
                                                          QRegularExpression::UseUnicodePropertiesOption
                                                              | QRegularExpression::MultilineOption);
                QRegularExpressionMatch   match;
                int                       index = te_->toPlainText().lastIndexOf(capitalizeAfter, -1, &match);
                if (index != -1 && pos == match.capturedStart(1)) {
                    capitalizeNext_ = true;
                }
            }

            if (capitalizeNext_) {
                QChar ch = te_->document()->characterAt(pos);
                if (!ch.isLetter() || !ch.isLower()) {
                    return;
                } else {
                    capitalizeChar(pos, ch);
                }
            }
        }
    }

    void changeCase()
    {
        bool tmpEnabled    = enabled_;
        enabled_           = false;
        QTextCursor oldCur = te_->textCursor();
        int         pos    = oldCur.position();
        int         begin  = 0;
        int         end    = te_->document()->characterCount();
        if (oldCur.hasSelection()) {
            begin = oldCur.selectionStart();
            end   = oldCur.selectionEnd();
        }
        for (; begin < end; begin++) {
            QChar ch = te_->document()->characterAt(begin);
            if (!ch.isLetter()) {
                continue;
            }

            if (ch.isLower()) {
                capitalizeChar(begin, ch);
            } else {
                decapitalizeChar(begin, ch);
            }
        }
        oldCur.setPosition(pos);
        te_->setTextCursor(oldCur);
        enabled_ = tmpEnabled;
    }

private:
    QTextEdit *te_;
    bool       enabled_;
};

//----------------------------------------------------------------------------
// ChatEdit
//----------------------------------------------------------------------------

// QSyntaxHighlighter applies display-only formats, leaving QTextDocument text,
// undo/redo and serialized XHTML free of presentation-only emoji font changes.
class ChatEditHighlighter final : public SpellHighlighter {
public:
    explicit ChatEditHighlighter(ChatEdit *editor) : SpellHighlighter(editor->document()), editor_(editor) { }

    void setSpellingEnabled(bool enabled)
    {
        if (spellingEnabled_ == enabled)
            return;
        spellingEnabled_ = enabled;
        rehighlight();
    }

    void highlightBlock(const QString &text) override
    {
        if (spellingEnabled_)
            SpellHighlighter::highlightBlock(text);

        const QTextCharFormat emojiFormat = EmojiSupport::editorFormat(editor_->font());

        // Match complete sequences (including skin tones and ZWJ), not
        // individual code points. Only the current paragraph is scanned.
        int from = 0;
        while (from < text.size()) {
            const auto [value, at] = EmojiRegistry::instance().findEmoji(text, from);
            if (at < 0)
                break;
            const int length = value.size();
            if (length > 0)
                setFormat(at, length, emojiFormat);
            from = at + qMax(1, length);
        }
    }

private:
    ChatEdit *editor_ = nullptr;
    bool spellingEnabled_ = false;
};

ChatEdit::ChatEdit(QWidget *parent) :
    QTextEdit(parent), layout_(nullptr), recButton_(nullptr), overlay_(nullptr), timeout_(TIMEOUT)
{
    PsiRichText::installAnimatedIcons(this);
    controller_  = new HTMLTextController(this);
    capitalizer_ = new CapitalLettersController(this);

    setWordWrapMode(QTextOption::WordWrap);
    setAcceptRichText(false);

    setReadOnly(false);
    setUndoRedoEnabled(true);

    setMinimumHeight(48);

    previous_position_ = 0;
    setCheckSpelling(checkSpellingGloballyEnabled());
    connect(PsiOptions::instance(), &PsiOptions::optionChanged, this, &ChatEdit::optionsChanged);
    typedMsgsIndex = 0;
    initActions();
    setShortcuts();
    optionsChanged(capOption);
    optionsChanged(smileyOption);
    optionsChanged(audioMessage);
    connect(document()->documentLayout(), &QAbstractTextDocumentLayout::documentSizeChanged, this,
            &ChatEdit::scheduleAutoResize);
}

ChatEdit::~ChatEdit()
{
    clearMessageHistory();
    delete controller_;
    delete capitalizer_;
}

CapitalLettersController *ChatEdit::capitalizer() { return capitalizer_; }

void ChatEdit::initActions()
{
    act_editLastMessage = new QAction(this);
    act_editLastMessage->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    addAction(act_editLastMessage);
    connect(act_editLastMessage, &QAction::triggered, this, &ChatEdit::editLastMessage);

    act_cancelCorrection = new QAction(this);
    act_cancelCorrection->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    addAction(act_cancelCorrection);
    connect(act_cancelCorrection, &QAction::triggered, this, &ChatEdit::cancelCorrection);

    connect(this, &QTextEdit::textChanged, this, [this] {
        if (isCorrection())
            correctionEdited_ = true;
        updateCorrectionActions();
    });
    connect(this, &QTextEdit::cursorPositionChanged, this, &ChatEdit::updateCorrectionActions);
    connect(this, &QTextEdit::selectionChanged, this, &ChatEdit::updateCorrectionActions);
    updateCorrectionActions();

    act_showMessagePrev = new QAction(this);
    addAction(act_showMessagePrev);
    connect(act_showMessagePrev, &QAction::triggered, this, &ChatEdit::showHistoryMessagePrev);

    act_showMessageNext = new QAction(this);
    addAction(act_showMessageNext);
    connect(act_showMessageNext, &QAction::triggered, this, &ChatEdit::showHistoryMessageNext);

    act_showMessageFirst = new QAction(this);
    addAction(act_showMessageFirst);
    connect(act_showMessageFirst, &QAction::triggered, this, &ChatEdit::showHistoryMessageFirst);

    act_showMessageLast = new QAction(this);
    addAction(act_showMessageLast);
    connect(act_showMessageLast, &QAction::triggered, this, &ChatEdit::showHistoryMessageLast);

    act_changeCase = new QAction(this);
    addAction(act_changeCase);
    connect(act_changeCase, &QAction::triggered, capitalizer_, &CapitalLettersController::changeCase);

    QClipboard *clipboard = QApplication::clipboard();
    actPasteAsQuote_      = new QAction(tr("Paste as Quotation"), this);
    const auto *data = clipboard->mimeData();
    actPasteAsQuote_->setEnabled(data && data->hasText());
    addAction(actPasteAsQuote_);
    connect(actPasteAsQuote_, &QAction::triggered, this, &ChatEdit::pasteAsQuote);
    connect(clipboard, &QClipboard::dataChanged, this, &ChatEdit::changeActPasteAsQuoteState);
}

void ChatEdit::setShortcuts()
{
    const auto editKeys   = withAltGrAliases(ShortcutManager::instance()->shortcuts("chat.edit-last-message"));
    const auto cancelKeys = withAltGrAliases(ShortcutManager::instance()->shortcuts("chat.cancel-correction"));
    act_editLastMessage->setShortcuts(editKeys);
    act_cancelCorrection->setShortcuts(cancelKeys);
    // A saved history binding can overlap a newer correction binding.
    // Keep arrows reserved for editing and cursor movement in that case.
    auto bindHistory = [this, &editKeys, &cancelKeys](QAction *action, const QString &name) {
        auto keys = withAltGrAliases(ShortcutManager::instance()->shortcuts(name));
        for (const auto &key : editKeys)
            keys.removeAll(key);
        for (const auto &key : cancelKeys)
            keys.removeAll(key);
        action->setShortcutContext(Qt::WidgetWithChildrenShortcut);
        action->setShortcuts(keys);
    };
    bindHistory(act_showMessagePrev, QStringLiteral("chat.show-messagePrev"));
    bindHistory(act_showMessageNext, QStringLiteral("chat.show-messageNext"));
    bindHistory(act_showMessageFirst, QStringLiteral("chat.show-messageFirst"));
    bindHistory(act_showMessageLast, QStringLiteral("chat.show-messageLast"));
    act_changeCase->setShortcuts(withAltGrAliases(ShortcutManager::instance()->shortcuts("chat.change-case")));
}

void ChatEdit::setDialog(QWidget *dialog) { dialog_ = dialog; }

void ChatEdit::setAutoResizeEnabled(bool enabled)
{
    if (autoResizeEnabled_ == enabled)
        return;

    autoResizeEnabled_ = enabled;
    setWordWrapMode(enabled ? QTextOption::WrapAtWordBoundaryOrAnywhere : QTextOption::WordWrap);
    setHorizontalScrollBarPolicy(enabled ? Qt::ScrollBarAlwaysOff : Qt::ScrollBarAsNeeded);
    if (enabled) {
        setMinimumHeight(0);
        setMaximumHeight(sizeHint().height());
        scheduleAutoResize();
    } else {
        setMaximumHeight(QWIDGETSIZE_MAX);
        setMinimumHeight(48);
    }
    updateGeometry();
}

QSize ChatEdit::minimumSizeHint() const
{
    QSize sh = QTextEdit::minimumSizeHint();
    if (autoResizeEnabled_) {
        const int spacing = fontMetrics().lineSpacing() + 1;
        const int sz      = hasSoundRecButton() ? qMax(recButtonHeigth() * 2 - 1, spacing) : spacing;
        sh.setHeight(sz + QFrame::lineWidth() * 2);
    }
    return sh;
}

QSize ChatEdit::sizeHint() const
{
    if (!autoResizeEnabled_)
        return minimumSizeHint();

    QSize     sh      = QTextEdit::sizeHint();
    const int dHeight = qCeil(document()->documentLayout()->documentSize().height());
    const int sz      = hasSoundRecButton() ? qMax(recButtonHeigth() * 2 - 1, dHeight) : dHeight;
    sh.setHeight(qMax(minimumSizeHint().height(), sz + QFrame::lineWidth() * 2));
    return sh;
}

void ChatEdit::resizeEvent(QResizeEvent *e)
{
    QTextEdit::resizeEvent(e);
    scheduleAutoResize();
}

void ChatEdit::scheduleAutoResize()
{
    if (!autoResizeEnabled_ || autoResizePending_)
        return;

    // The document can change size while QTextEdit or its parent layout is
    // handling a resize. Coalesce updates and keep sizeHint() side-effect free.
    autoResizePending_ = true;
    QTimer::singleShot(0, this, [this] {
        autoResizePending_ = false;
        if (!autoResizeEnabled_)
            return;

        const int desired = sizeHint().height();
        if (maximumHeight() != desired) {
            setMaximumHeight(desired);
            updateGeometry();
        }
    });
}

void ChatEdit::setFont(const QFont &f)
{
    QTextEdit::setFont(f);
    controller_->setFont(f);
    if (spellhighlighter_)
        spellhighlighter_->rehighlight();
    scheduleAutoResize();
}

QMenu *ChatEdit::createStandardContextMenu(const QPoint &position)
{
    QMenu *menu = QTextEdit::createStandardContextMenu(position);
    menu->addAction(actPasteAsQuote_);
    return menu;
}

bool ChatEdit::checkSpellingGloballyEnabled()
{
    return (SpellChecker::instance()->available() && PsiOptions::instance()->getOption(spellOption).toBool());
}

void ChatEdit::setCheckSpelling(bool b)
{
    check_spelling_ = b;
    // Emoji formatting is always active; spelling can be switched off without
    // destroying the highlighter or losing the emoji formatting.
    if (!spellhighlighter_)
        spellhighlighter_ = new ChatEditHighlighter(this);
    static_cast<ChatEditHighlighter *>(spellhighlighter_)->setSpellingEnabled(b);
}

bool ChatEdit::focusNextPrevChild(bool next) { return QWidget::focusNextPrevChild(next); }

// Qt text controls are quite greedy to grab key events.
// disable that.
bool ChatEdit::event(QEvent *event)
{
    if (event->type() == QEvent::ShortcutOverride) {
        return false;
    }
    if (event->type() == QEvent::PaletteChange && recButton_) {
        setRecButtonIcon();
    }
    return QTextEdit::event(event);
}

void ChatEdit::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Backspace && e->modifiers() == Qt::NoModifier
        && classicSmileyConversion_.restoreOnBackspace(this)) {
        e->accept();
        return;
    }
    classicSmileyConversion_.clear();
    /*    if(e->key() == Qt::Key_Escape || (e->key() == Qt::Key_W && e->modifiers() & Qt::ControlModifier))
        e->ignore();
    else if(e->key() == Qt::Key_Return &&
           ((e->modifiers() & Qt::ControlModifier)
#ifndef Q_OS_MACOS
           || (e->modifiers() & Qt::AltModifier)
#endif
           ))
        e->ignore();
    else if(e->key() == Qt::Key_M && (e->modifiers() & Qt::ControlModifier)) // newline
        insert("\n");
    else if(e->key() == Qt::Key_H && (e->modifiers() & Qt::ControlModifier)) // history
        e->ignore();
    else  if(e->key() == Qt::Key_S && (e->modifiers() & Qt::AltModifier))
        e->ignore();
    else*/
    if (e->key() == Qt::Key_U && (e->modifiers() & Qt::ControlModifier))
        setText("");
/*    else if((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && !((e->modifiers() & Qt::ShiftModifier) ||
   (e->modifiers() & Qt::AltModifier)) && LEGOPTS.chatSoftReturn) e->ignore(); else if((e->key() == Qt::Key_PageUp ||
   e->key() == Qt::Key_PageDown) && (e->modifiers() & Qt::ShiftModifier)) e->ignore(); else if((e->key() ==
   Qt::Key_PageUp || e->key() == Qt::Key_PageDown) && (e->modifiers() & Qt::ControlModifier)) e->ignore(); */
#ifdef Q_OS_MACOS
    else if (e->key() == Qt::Key_QuoteLeft && e->modifiers() == Qt::ControlModifier) {
        e->ignore();
    }
#endif
    else {
        // Check only a single typed character, not pasted text, selection
        // replacements or keyboard shortcuts. Shift is needed for ':', ')',
        // etc. The helper examines at most four characters before the caret.
        const bool typed = e->text().size() == 1 && !textCursor().hasSelection()
            && !(e->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier));
        const int position = typed ? textCursor().position() : -1;
        QTextEdit::keyPressEvent(e);
        if (typed)
            classicSmileyConversion_.replaceTyped(this, position);
    }
}

/**
 * Work around Qt bug, that QTextEdit doesn't accept() the
 * event, so it could result in another context menu popping
 * out after the first one.
 */
void ChatEdit::contextMenuEvent(QContextMenuEvent *e)
{
    last_click_ = e->pos();
    if (check_spelling_ && textCursor().selectedText().isEmpty() && SpellChecker::instance()->available()) {
        // Check if the word under the cursor is misspelled
        QTextCursor tc = cursorForPosition(last_click_);
        tc.movePosition(QTextCursor::StartOfWord, QTextCursor::MoveAnchor);
        tc.movePosition(QTextCursor::EndOfWord, QTextCursor::KeepAnchor);
        QString                   selected_word = tc.selectedText();
        static QRegularExpression numbers("^\\d+$");
        if (!selected_word.isEmpty() && !numbers.match(selected_word).hasMatch()
            && !SpellChecker::instance()->isCorrect(selected_word)) {
            QList<QString> suggestions = SpellChecker::instance()->suggestions(selected_word);
            if (!suggestions.isEmpty() || SpellChecker::instance()->writable()) {
                QMenu spell_menu;
                if (!suggestions.isEmpty()) {
                    for (const QString &suggestion : std::as_const(suggestions)) {
                        QAction *act_suggestion = spell_menu.addAction(suggestion);
                        connect(act_suggestion, &QAction::triggered, this, &ChatEdit::applySuggestion);
                    }
                    spell_menu.addSeparator();
                }
                if (SpellChecker::instance()->writable()) {
                    QAction *act_add = spell_menu.addAction(tr("Add to dictionary"));
                    connect(act_add, &QAction::triggered, this, &ChatEdit::addToDictionary);
                }
                spell_menu.exec(QCursor::pos());
                e->accept();
                return;
            }
        }
    }

    // Do custom menu
    QMenu *menu = createStandardContextMenu(e->pos());
    menu->exec(e->globalPos());
    delete menu;
    e->accept();
}

/*!
 * \brief handles a click on a suggestion
 * \param the action is just the container which holds the suggestion.
 *
 * This method is called by the framework whenever a user clicked on the child popupmenu
 * to select a suggestion for a missspelled word. It exchanges the missspelled word with the
 * suggestion which is the text of the QAction parameter.
 */
void ChatEdit::applySuggestion()
{
    auto *act_suggestion   = qobject_cast<QAction *>(sender());
    int   current_position = textCursor().position();

    // Replace the word
    QTextCursor tc = cursorForPosition(last_click_);
    tc.movePosition(QTextCursor::StartOfWord, QTextCursor::MoveAnchor);
    tc.movePosition(QTextCursor::EndOfWord, QTextCursor::KeepAnchor);
    int old_length = tc.position() - tc.anchor();
    tc.insertText(act_suggestion->text());
    tc.clearSelection();

    // Put the cursor where it belongs
    int new_length = act_suggestion->text().length();
    tc.setPosition(current_position - old_length + new_length);
    setTextCursor(tc);
}

/*!
 * \brief handles a click on the add2dict action of the parent popupmenu
 * \param Never used bool parameter
 *
 * The method sets the cursor to the last mouseclick position and looks for the word which is placed there.
 * This word is than added to the dictionary of aspell.
 */
void ChatEdit::addToDictionary()
{
    QTextCursor tc               = cursorForPosition(last_click_);
    int         current_position = textCursor().position();

    // Get the selected word
    tc.movePosition(QTextCursor::StartOfWord, QTextCursor::MoveAnchor);
    tc.movePosition(QTextCursor::EndOfWord, QTextCursor::KeepAnchor);
    SpellChecker::instance()->add(tc.selectedText());

    // Put the cursor where it belongs
    tc.clearSelection();
    tc.setPosition(current_position);
    setTextCursor(tc);
}

void ChatEdit::optionsChanged(const QString &option)
{
    if (act_editLastMessage && option.startsWith(QLatin1String("options.shortcuts.chat.")))
        setShortcuts();
    if (option == spellOption || option == QLatin1String("options.ui.spell-check.langs")) {
        const bool enabled = checkSpellingGloballyEnabled();
        if (enabled && check_spelling_)
            spellhighlighter_->rehighlight();
        else
            setCheckSpelling(enabled);
    }
    if (option == smileyOption)
        classicSmileyConversion_.setEnabled(PsiOptions::instance()->getOption(smileyOption).toBool());
    if (option == capOption)
        capitalizer_->setEnabled(PsiOptions::instance()->getOption(capOption).toBool());
    if (option == audioMessage) {
        bool isEnabled = fileSharingEnabled_ && PsiOptions::instance()->getOption(audioMessage).toBool();
        if (!recButton_ && isEnabled) {
            addSoundRecButton();
        } else if (recButton_ && !isEnabled) {
            removeSoundRecButton();
        }
    }
}

void ChatEdit::showHistoryMessageNext()
{
    cancelCorrection();
    if (!typedMsgsHistory.isEmpty()) {
        if (typedMsgsIndex + 1 < typedMsgsHistory.size()) {
            ++typedMsgsIndex;
            showMessageHistory();
        } else {
            if (typedMsgsIndex != typedMsgsHistory.size()) {
                typedMsgsIndex = typedMsgsHistory.size();
                // Restore last typed text
                setEditText(currentText);
            }
        }
    }
}

void ChatEdit::changeActPasteAsQuoteState()
{
    QClipboard *clipboard = QApplication::clipboard();
    const auto *data = clipboard->mimeData();
    actPasteAsQuote_->setEnabled(data && data->hasText());
}

void ChatEdit::pasteAsQuote()
{
    QString text = QApplication::clipboard()->text();
    insertAsQuote(text);
}

void ChatEdit::showHistoryMessagePrev()
{
    cancelCorrection();
    if (!typedMsgsHistory.isEmpty() && typedMsgsIndex > 0) {
        // Save the draft before entering sent-message history.
        if (typedMsgsIndex == typedMsgsHistory.size())
            currentText = messageText();
        --typedMsgsIndex;
        showMessageHistory();
    }
}

void ChatEdit::showHistoryMessageFirst()
{
    cancelCorrection();
    if (!typedMsgsHistory.isEmpty()) {
        if (currentText.isEmpty()) {
            typedMsgsIndex = typedMsgsHistory.size() - 1;
            showMessageHistory();
        } else {
            typedMsgsIndex = typedMsgsHistory.size();
            // Restore last typed text
            setEditText(currentText);
        }
    }
}

void ChatEdit::showHistoryMessageLast()
{
    cancelCorrection();
    if (!typedMsgsHistory.isEmpty()) {
        typedMsgsIndex = 0;
        showMessageHistory();
    }
}

void ChatEdit::setEditText(const QString &text)
{
    setPlainText(text);
    moveCursor(QTextCursor::End);
}

void ChatEdit::setFileSharingEnabled(bool enabled)
{
    fileSharingEnabled_ = enabled;
    optionsChanged(audioMessage);
}

void ChatEdit::insertFromMimeData(const QMimeData *source)
{
    auto obtainSourceText = [source]() {
        if (!source->text().isEmpty())
            return source->text();
        return QString::fromLocal8Bit(source->data("text/plain"));
    };
    if (source->hasImage() || source->hasUrls()) {
        // Check that source doesn't contains a local files and paste data as a text
        bool        isLocalFile = false;
        const auto &urls        = source->urls();
        for (const QUrl &url : urls) {
            if (url.isLocalFile())
                isLocalFile = true;
        }
        if (source->hasText() && !isLocalFile) {
            textCursor().insertText(obtainSourceText());
            return;
        }
        if (fileSharingEnabled_)
            emit fileSharingRequested(source);
        return;
    }
    // Handle text drops explicitly on Linux.
#if defined(Q_OS_LINUX)
    if (source->hasText()) {
        textCursor().insertText(obtainSourceText());
        return;
    }
    if (source->hasHtml()) {
        textCursor().insertText(TextUtil::rich2plain(source->html()));
        return;
    }
#endif
    QTextEdit::insertFromMimeData(source);
}

bool ChatEdit::canInsertFromMimeData(const QMimeData *source) const
{
    if (!fileSharingEnabled_ && !source->hasText() && !source->hasHtml())
        return false;
    return (source->hasText() || source->hasHtml() || source->hasUrls() || source->hasImage()
            || QTextEdit::canInsertFromMimeData(source));
}

void ChatEdit::showMessageHistory()
{
    setEditText(typedMsgsHistory.at(typedMsgsIndex));
}

void ChatEdit::appendMessageHistory(const QString &text)
{
    if (!text.simplified().isEmpty()) {
        if (currentText == text)
            // Remove current typed text only if we want to add it to history
            currentText.clear();
        int index = typedMsgsHistory.indexOf(text);
        if (index >= 0) {
            typedMsgsHistory.removeAt(index);
        }
        if (typedMsgsHistory.size() >= MAX_MESSAGE_HISTORY) {
            typedMsgsHistory.removeAt(0);
        }
        typedMsgsHistory += text;
        typedMsgsIndex = typedMsgsHistory.size();
        updateCorrectionActions();
    }
}

void ChatEdit::clearMessageHistory()
{
    typedMsgsHistory.clear();
    typedMsgsIndex = 0;
    updateCorrectionActions();
}

QMimeData *ChatEdit::createMimeDataFromSelection() const
{
    const auto cursor = textCursor();
    if (!cursor.selectedText().contains(QChar::ObjectReplacementCharacter))
        return QTextEdit::createMimeDataFromSelection();

    QTextDocument copy;
    QTextCursor(&copy).insertFragment(cursor.selection());
    PsiRichText::restoreIconText(&copy);
    auto *mime = new QMimeData;
    mime->setText(copy.toPlainText());
    mime->setHtml(copy.toHtml());
    return mime;
}

QString ChatEdit::messageText() const
{
    const auto text = toPlainText();
    return text.contains(QChar::ObjectReplacementCharacter) ? PsiRichText::convertToPlainText(document()) : text;
}

QString ChatEdit::getTextToSend()
{
    return messageText().trimmed();
}

XMPP::HTMLElement ChatEdit::toHTMLElement()
{
    XMPP::HTMLElement elem;
    QString html;
    if (toPlainText().contains(QChar::ObjectReplacementCharacter)) {
        std::unique_ptr<QTextDocument> copy(document()->clone());
        PsiRichText::restoreIconText(copy.get());
        html = copy->toHtml();
    } else {
        html = toHtml();
    }
    int               index     = html.indexOf("<body");
    int               lastIndex = html.lastIndexOf("</body>");
    if (index == -1 || lastIndex == -1)
        return elem;
    lastIndex += 7;
    html = html.mid(index, lastIndex - index);
    QDomDocument doc;
    if (!doc.setContent(html))
        return elem;
    QDomElement htmlElem = doc.firstChildElement("body");
    QDomElement p        = htmlElem.firstChildElement("p");
    if (p.isNull()) {
        // try Qt 5.15 way
        p = htmlElem.firstChildElement("table").firstChildElement("tr").firstChildElement("td").firstChildElement("p");
    }
    QDomElement body    = doc.createElementNS("http://www.w3.org/1999/xhtml", "body");
    bool        htmlish = false;
    while (!p.isNull()) {
        for (auto pc = p.firstChild(); !pc.isNull(); pc = pc.nextSibling()) {
            if (pc.isElement() && pc.toElement().tagName() != QStringLiteral("br"))
                htmlish = true;
            body.appendChild(pc.cloneNode(true));
        }
        p = p.nextSiblingElement("p");
    }
    if (htmlish && body.childNodes().size() > 0) {
        elem.setBody(body);
    }
    return elem;
}

void ChatEdit::doHTMLTextMenu() { controller_->doMenu(); }

void ChatEdit::setCssString(const QString &css) { controller_->setCssString(css); }

void ChatEdit::insertAsQuote(const QString &text)
{
    int     pos      = textCursor().position();
    QString prevLine = toPlainText().left(pos - 1);
    prevLine         = prevLine.mid(prevLine.lastIndexOf("\n") + 1);

    auto    sym   = QChar::fromLatin1(0x3E); // closing double quote
    QString quote = sym + ' ' + text;
    quote.replace("\n", QStringLiteral("\n%1 ").arg(sym));

    // Check for previous quote and merge if true
    if (!prevLine.isEmpty() && !prevLine.startsWith(sym)) {
        quote.prepend("\n");
    }
    quote.append("\n");
    insertPlainText(quote);
    setFocus(Qt::OtherFocusReason);
}

void ChatEdit::setLastMessageId(const QString &id)
{
    lastId = id;
    updateCorrectionActions();
}

void ChatEdit::updateCorrectionActions()
{
    // Unmodified arrows must retain their normal cursor-navigation behavior
    // while typing or selecting text. Only an empty editor starts an edit;
    // Down only cancels an untouched correction at the end of the message.
    act_editLastMessage->setEnabled(!isCorrection() && document()->isEmpty()
                                    && !lastId.isEmpty() && !typedMsgsHistory.isEmpty());
    const auto cursor = textCursor();
    act_cancelCorrection->setEnabled(isCorrection() && !correctionEdited_ && cursor.atEnd() && !cursor.hasSelection());
}

void ChatEdit::editLastMessage()
{
    if (!isCorrection() && document()->isEmpty() && !lastId.isEmpty() && !typedMsgsHistory.isEmpty())
        startCorrection(lastId, typedMsgsHistory.constLast());
}

void ChatEdit::resetCorrection()
{
    if (!isCorrection())
        return;
    _correctionId.clear();
    correctionDraft_.clear();
    updateCorrectionActions();
    setProperty("correction", false);
    emit correctionChanged({});
}

void ChatEdit::cancelCorrection()
{
    if (!isCorrection())
        return;
    const QString draft = correctionDraft_;
    resetCorrection();
    setEditText(draft);
}

void ChatEdit::startCorrection(const QString messageId, const QString &text)
{
    if (!isCorrection())
        correctionDraft_ = messageText();
    _correctionId = messageId;
    setProperty("correction", true);
    setEditText(text);
    // Loading the original also emits textChanged. Only subsequent edits count.
    correctionEdited_ = false;
    updateCorrectionActions();
    emit correctionChanged(text);
    setFocus(Qt::OtherFocusReason);
}

void ChatEdit::addSoundRecButton()
{
    if (!recButton_) {
        layout_    = new QHBoxLayout(this);
        recButton_ = new QToolButton(this);
        overlay_   = new QLabel(this);

        // Set text right margin for rec button
        connect(document(), &QTextDocument::contentsChanged, this, &ChatEdit::setRigthMargin);

        // Add text label and rec button to the right side of the editor
        // Setting label color to grey with 70% opacity with red bold text
        overlay_->setStyleSheet("background-color: rgba(169, 169, 169, 0.7); color: red; font-weight: bold;");
        overlay_->setAlignment(Qt::AlignCenter);
        setOverlayText(maxOverlayTime);
        overlay_->setVisible(false);
        layout_->addWidget(overlay_);
        recButton_->setToolTip(tr("Record and share audio note while pressed"));
        setRecButtonIcon();
        auto iconSize = fontInfo().pixelSize() * 1.5;
        recButton_->setMinimumSize(QSize(iconSize, iconSize));
        layout_->addWidget(recButton_);
        layout_->setAlignment(Qt::AlignRight | Qt::AlignBottom);

        connect(recButton_, &QToolButton::pressed, this, [this]() { // Rec button pressed
            if (recorder_) {
                recorder_->disconnect();
                recorder_.reset();
            }

            recorder_.reset(new AudioRecorder);
            recorder_->setMaxDuration(TIMEOUT);
            connect(recorder_.get(), &AudioRecorder::finished, this, [this](bool success) {
                if (!success) {
                    QMessageBox::warning(this, tr("Audio recording failed"), recorder_->errorString(), QMessageBox::Ok);
                    return;
                }
                if (recorder_->duration() < 1000)
                    return;

                QMimeData md;
                auto      data = recorder_->data();
                auto      mime = QMimeDatabase().mimeTypeForData(data).name();
                md.setData(mime, data);
                md.setData("application/x-psi-amplitudes", recorder_->amplitudes());
                emit fileSharingRequested(&md);
            });
            recButton_->setIcon(IconsetFactory::iconPixmap("psi/mic_rec", fontInfo().pixelSize() * 1.5));
            overlay_->setVisible(true);
            timeout_ = TIMEOUT;
            timer_   = new QTimer(this); // countdown timer to stop recording while the button is pressed
            connect(timer_, &QTimer::timeout, this, [this]() {
                if (timeout_ > 0) {
                    timeout_ -= SECOND;
                    setOverlayText(timeout_ / SECOND);
                } else {
                    timer_->stop();
                    recorder_->stop();
                }
            });
            timer_->start(SECOND);
            recorder_->record();
        });
        connect(recButton_, &QToolButton::released, this, [this]() { // Rec button relesed
            setRecButtonIcon();
            if (timer_) {
                timer_->stop();
                delete timer_;
            }
            setOverlayText(maxOverlayTime);
            overlay_->setVisible(false);
            if (recorder_) {
                recorder_->stop();
            }
        });
        scheduleAutoResize();
    }
}

void ChatEdit::removeSoundRecButton()
{
    delete recButton_;
    delete overlay_;
    delete layout_;
    if (recorder_)
        disconnect(recorder_.get());
    recorder_.reset();
    disconnect(document(), &QTextDocument::contentsChanged, this, &ChatEdit::setRigthMargin);
    setRigthMargin();
    scheduleAutoResize();
}

void ChatEdit::setOverlayText(int value) { overlay_->setText(tr("Recording (%1 sec left)").arg(value)); }

void ChatEdit::setRecButtonIcon()
{
    auto isColorDark = [](int r, int g, int b) { return (r * 0.299 + g * 0.578 + b * 0.144) <= 186; };
    if (recButton_) {
        const QColor bcgColor(palette().color(backgroundRole()));
        int          red, green, blue = 0;
        bcgColor.getRgb(&red, &green, &blue);
        auto mis = fontInfo().pixelSize() * 1.5;
        if (isColorDark(red, green, blue)) {
            // Invert icon pixmap if background color is dark
            QImage recImage = IconsetFactory::icon("psi/mic").image(QSize(mis, mis));
            recImage.invertPixels();
            recButton_->setIcon(QPixmap::fromImage(recImage));
        } else {
            recButton_->setIcon(IconsetFactory::iconPixmap("psi/mic", mis));
        }
        const QColor toolTipBgColor(recButton_->palette().color(recButton_->backgroundRole()));
        toolTipBgColor.getRgb(&red, &green, &blue);
        const QString btnStyle
            = QString("border: 0; color: %1;").arg(isColorDark(red, green, blue) ? "white" : "black");
        recButton_->setStyleSheet(btnStyle);
    }
}

int ChatEdit::recButtonHeigth() const { return recButton_ ? recButton_->minimumHeight() : 0; }

void ChatEdit::setRigthMargin()
{
    // Set margin for text to avoid text placing under record button
    const float      margin = recButtonHeigth() * 1.5;
    QTextFrameFormat frmt   = document()->rootFrame()->frameFormat();
    if (frmt.rightMargin() < margin || margin == 0) {
        document()->blockSignals(true);
        frmt.setRightMargin(margin);
        document()->rootFrame()->setFrameFormat(frmt);
        document()->blockSignals(false);
    }
}

#include "msgmle.moc"
