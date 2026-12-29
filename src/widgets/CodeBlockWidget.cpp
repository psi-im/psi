/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "CodeBlockWidget.h"
#include "ChatSelectionCopy.h"

#include "OverlayScrollBarManager.h"
#include "psicodelanguage.h"

#include "qsourcehighliter.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCursor>
#include <QGuiApplication>
#include <QEvent>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPalette>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QScrollBar>
#include <QScreen>
#include <QResizeEvent>
#include <QStringList>
#include <QSyntaxHighlighter>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextOption>
#include <QToolButton>
#include <QSizePolicy>
#include <QVBoxLayout>
#include <QVector>
#include <QWheelEvent>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>

#include <algorithm>

namespace {
constexpr int HorizontalInset = 10;
constexpr int VerticalInset = 7;
constexpr int ToolHeight = 27;
constexpr int ActionGap = 6;
constexpr int MaximumVisibleLines = 25;
// The bubble's theme-specific maximum width, not this hard limit, normally
// clamps wide source and enables horizontal scrolling.
constexpr int MaximumPreferredWidth = 16384;
constexpr int MaximumFormatInput = 2 * 1024 * 1024;
const QColor CodeSurface(39, 40, 34);

QIcon copyIcon()
{
    // An always-available high-contrast vector symbol. Theme icons can be
    // missing, or dark gray on a nearly-black Monokai code surface.
    QPixmap pixmap(20, 20);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor(245, 248, 242), 1.7));
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(QRectF(6.5, 5.5, 10, 12), 1.5, 1.5);
    painter.drawLine(QPointF(4, 13), QPointF(3, 13));
    painter.drawLine(QPointF(3, 13), QPointF(3, 3));
    painter.drawLine(QPointF(3, 3), QPointF(12, 3));
    return QIcon(pixmap);
}

QIcon wordWrapIcon()
{
    // A small high-contrast wrapping arrow, independent of the icon theme.
    QPixmap pixmap(20, 20);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor(245, 248, 242), 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawLine(QPointF(3, 5), QPointF(17, 5));
    painter.drawLine(QPointF(3, 9), QPointF(14, 9));
    painter.drawLine(QPointF(3, 13), QPointF(11, 13));
    painter.drawLine(QPointF(14, 9), QPointF(17, 9));
    painter.drawLine(QPointF(17, 9), QPointF(17, 13));
    painter.drawLine(QPointF(17, 13), QPointF(13, 16));
    painter.drawLine(QPointF(13, 16), QPointF(15, 13));
    return QIcon(pixmap);
}

QIcon openWindowIcon()
{
    // Always visible on dark backgrounds even without a matching theme icon.
    QPixmap pixmap(20, 20);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor(245, 248, 242), 1.6));
    painter.setBrush(Qt::NoBrush);
    painter.drawRoundedRect(QRectF(2.5, 7, 12, 10), 1.5, 1.5);
    painter.drawLine(QPointF(10, 10), QPointF(17, 3));
    painter.drawLine(QPointF(11, 3), QPointF(17, 3));
    painter.drawLine(QPointF(17, 3), QPointF(17, 9));
    return QIcon(pixmap);
}

// A nested code editor lets the outer timeline take over wheel scrolling when
// there is no more content in that direction.
class CodeEditor final : public QPlainTextEdit {
public:
    explicit CodeEditor(QWidget *parent) : QPlainTextEdit(parent) { }

protected:
    void mouseReleaseEvent(QMouseEvent *event) override
    {
        QPlainTextEdit::mouseReleaseEvent(event);
        if (event->button() == Qt::LeftButton && isReadOnly() && textCursor().hasSelection()
            && ChatSelectionCopy::enabled(this))
            copy();
    }

    void wheelEvent(QWheelEvent *event) override
    {
        const int delta = event->pixelDelta().y() != 0 ? event->pixelDelta().y() : event->angleDelta().y();
        const QScrollBar *bar = verticalScrollBar();
        if (delta != 0 && (bar->maximum() == bar->minimum()
                           || (delta > 0 && bar->value() == bar->minimum())
                           || (delta < 0 && bar->value() == bar->maximum()))) {
            event->ignore();
            return;
        }
        QPlainTextEdit::wheelEvent(event);
    }
};

QString prettyJson(const QString &source)
{
    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(source.toUtf8(), &error);
    if (error.error != QJsonParseError::NoError || doc.isNull())
        return {};
    QString formatted = QString::fromUtf8(doc.toJson(QJsonDocument::Indented));
    // Qt's Indented format uses four spaces per nesting level. Use two for
    // compact reading inside bubbles, without changing JSON string values.
    QStringList lines = formatted.split(QLatin1Char('\n'));
    for (QString &line : lines) {
        int count = 0;
        while (count < line.size() && line.at(count) == QLatin1Char(' '))
            ++count;
        if (count && count % 4 == 0)
            line.replace(0, count, QString(count / 2, QLatin1Char(' ')));
    }
    formatted = lines.join(QLatin1Char('\n'));
    if (formatted.endsWith(QLatin1Char('\n')))
        formatted.chop(1);
    return formatted;
}

QString prettyXml(const QString &source)
{
    // Only use Qt's streaming parser. Never expand external resources, and
    // refuse DTD declarations in untrusted message content.
    QXmlStreamReader reader(source);

    // A later text node can make earlier whitespace significant. Classify
    // each element before letting the writer replace its indentation.
    struct Element {
        bool preserve = false;
        bool hasChild = false;
        bool hasText = false;
    };
    QVector<Element> elements;
    QVector<int> stack;
    while (!reader.atEnd()) {
        reader.readNext();
        if (reader.tokenType() == QXmlStreamReader::DTD || reader.hasError())
            return {};
        if (reader.isStartElement()) {
            Element element;
            if (!stack.isEmpty()) {
                auto &parent = elements[stack.last()];
                parent.hasChild = true;
                element.preserve = parent.preserve;
            }
            const auto attributes = reader.attributes();
            const auto space = attributes.value(QStringLiteral("xml:space"));
            if (!space.isNull())
                element.preserve = space == QLatin1String("preserve");
            stack.append(elements.size());
            elements.append(element);
        } else if (reader.isEndElement()) {
            stack.removeLast();
        } else if (reader.isCharacters() && !stack.isEmpty() && (!reader.isWhitespace() || reader.isCDATA())) {
            elements[stack.last()].hasText = true;
        }
    }
    if (reader.hasError())
        return {};

    QXmlStreamReader tokens(source);
    QString output;
    QXmlStreamWriter writer(&output);
    writer.setAutoFormattingIndent(2);
    int nextElement = 0;
    while (!tokens.atEnd()) {
        tokens.readNext();
        bool indent = true;
        if (!stack.isEmpty()) {
            const auto &parent = elements.at(stack.last());
            indent = parent.hasChild && !parent.hasText && !parent.preserve;
        }
        if (indent && tokens.isWhitespace() && !tokens.isCDATA())
            continue;
        if (tokens.isStartElement())
            stack.append(nextElement++);
        else if (tokens.isEndElement())
            stack.removeLast();
        writer.setAutoFormatting(indent);
        writer.writeCurrentToken(tokens);
        // Deep nesting can expand a small message quadratically.
        if (output.size() > 4 * MaximumFormatInput)
            return {};
    }
    if (tokens.hasError())
        return {};
    return output.trimmed();
}
}

CodeBlockWidget::CodeBlockWidget(QWidget *parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("mamCodeBlock"));
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    setAutoFillBackground(false);

    // Both widgets occupy the same cell. Only the visible controls intercept
    // mouse events, leaving the rest of the first line selectable.
    auto *grid = new QGridLayout(this);
    grid->setContentsMargins(0, 0, 0, 0);
    auto *codeArea = new QWidget(this);
    grid->addWidget(codeArea, 0, 0);
    auto *header = new QWidget(this);
    header->setObjectName(QStringLiteral("mamCodeBlockHeader"));
    header->setLayoutDirection(Qt::LeftToRight);
    header->setFixedHeight(ToolHeight);
    grid->addWidget(header, 0, 0, Qt::AlignAbsolute | Qt::AlignRight | Qt::AlignTop);
    overlayLayout_ = new QHBoxLayout(header);
    overlayLayout_->setContentsMargins(0, 0, 0, 0);
    overlayLayout_->setSpacing(ActionGap);

    // Hide the group as a unit to preserve per-action visibility rules.
    hoverTools_ = new QWidget(header);
    // Let narrow rows clip secondary controls before displacing Copy.
    hoverTools_->setMinimumWidth(1);
    hoverTools_->hide();
    overlayLayout_->addWidget(hoverTools_);
    header->installEventFilter(this);
    actionsLayout_ = new QHBoxLayout(hoverTools_);
    actionsLayout_->setContentsMargins(0, 0, 0, 0);
    actionsLayout_->setSpacing(4);

    languageSelector_ = new QToolButton(hoverTools_);
    languageSelector_->setObjectName(QStringLiteral("mamCodeBlockLanguage"));
    languageSelector_->setToolTip(tr("Choose syntax highlighting language"));
    languageSelector_->setAccessibleName(tr("Code language"));
    languageSelector_->setCursor(Qt::PointingHandCursor);
    languageSelector_->setFocusPolicy(Qt::StrongFocus);
    languageSelector_->setPopupMode(QToolButton::InstantPopup);
    languageSelector_->setToolButtonStyle(Qt::ToolButtonTextOnly);
    languageSelector_->setFixedHeight(ToolHeight);
    languageSelector_->setMinimumWidth(1);
    languageSelector_->setStyleSheet(QStringLiteral(
        "QToolButton#mamCodeBlockLanguage { background: #494b43; color: #f0f1ec;"
        " border: 0; border-left: 1px solid #74766c;"
        " border-radius: 5px;"
        " padding: 0px 10px; font-weight: 500; }"
        "QToolButton#mamCodeBlockLanguage:hover { background: #62665b; }"
        "QToolButton#mamCodeBlockLanguage:pressed { background: #71776a; }"));
    actionsLayout_->addWidget(languageSelector_);

    languageMenu_ = new QMenu(languageSelector_);
    languageMenu_->setObjectName(QStringLiteral("mamCodeLanguageMenu"));
    auto *languageGroup = new QActionGroup(languageMenu_);
    languageGroup->setExclusive(true);
    for (const auto &choice : PsiCodeLanguage::choices()) {
        auto *option = languageMenu_->addAction(QString::fromLatin1(choice.label));
        option->setObjectName(QStringLiteral("mamCodeLanguageOption"));
        option->setData(QString::fromLatin1(choice.id));
        option->setCheckable(true);
        languageGroup->addAction(option);
        connect(option, &QAction::triggered, this, [this, option] {
            setHighlightLanguage(option->data().toString());
        });
    }
    languageSelector_->setMenu(languageMenu_);

    codeArea->setObjectName(QStringLiteral("mamCodeBlockBody"));
    auto *bodyLayout = new QVBoxLayout(codeArea);
    bodyLayout->setContentsMargins(HorizontalInset, VerticalInset, HorizontalInset, VerticalInset);
    bodyLayout->setSpacing(0);

    editor_ = new CodeEditor(codeArea);
    editor_->setObjectName(QStringLiteral("mamCodeBlockEditor"));
    editor_->setFrameShape(QFrame::NoFrame);
    editor_->setReadOnly(true);
    editor_->setUndoRedoEnabled(false);
    editor_->setWordWrapMode(QTextOption::NoWrap);
    editor_->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    editor_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    editor_->document()->setDocumentMargin(0);
    editor_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    editor_->setMinimumWidth(0);
    // Match the painted Monokai surface before attaching overlays. A
    // transparent stylesheet background inherits the chat's palette until
    // polish, causing the overlay to choose a dark thumb on dark code.
    QPalette codePalette = editor_->palette();
    codePalette.setColor(QPalette::Base, CodeSurface);
    codePalette.setColor(QPalette::Window, CodeSurface);
    codePalette.setColor(QPalette::Text, QColor(227, 226, 214));
    codePalette.setColor(QPalette::Highlight, QColor(83, 94, 113));
    codePalette.setColor(QPalette::HighlightedText, Qt::white);
    editor_->setPalette(codePalette);
    editor_->setStyleSheet(QStringLiteral(
        "QPlainTextEdit#mamCodeBlockEditor { border: 0; padding: 0; }"));
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    mono.setStyleHint(QFont::Monospace);
    editor_->setFont(mono);
    editor_->setTabStopDistance(QFontMetricsF(mono).horizontalAdvance(QLatin1Char(' ')) * 4.0);
    bodyLayout->addWidget(editor_);

    copyAction_ = new QAction(tr("Copy code"), this);
    copyAction_->setObjectName(QStringLiteral("mamCodeBlockCopy"));
    copyAction_->setToolTip(tr("Copy code"));
    copyAction_->setIcon(copyIcon());
    connect(copyAction_, &QAction::triggered, this, [this] {
        QApplication::clipboard()->setText(displayedCode());
    });
    addCodeAction(copyAction_);

    wrapAction_ = new QAction(wordWrapIcon(), tr("Word wrap"), this);
    wrapAction_->setObjectName(QStringLiteral("mamCodeBlockWordWrap"));
    wrapAction_->setCheckable(true);
    wrapAction_->setToolTip(tr("Wrap long lines"));
    connect(wrapAction_, &QAction::toggled, this, [this](bool enabled) {
        editor_->setWordWrapMode(enabled ? QTextOption::WrapAtWordBoundaryOrAnywhere : QTextOption::NoWrap);
        // The overlay manager owns scrollbar chrome; changing the Qt policy
        // here would show a second, native bar when wrapping is turned off.
        Mattermost::OverlayScrollBarManager::setScrollBarEnabled(*editor_, Qt::Horizontal, !enabled);
        wrapAction_->setToolTip(enabled ? tr("Disable word wrap") : tr("Wrap long lines"));
        updateHeight();
    });
    addCodeAction(wrapAction_);

    openWindowAction_ = new QAction(tr("Open code in window"), this);
    openWindowAction_->setObjectName(QStringLiteral("mamCodeBlockOpenWindow"));
    openWindowAction_->setToolTip(tr("Open code in a separate window"));
    openWindowAction_->setIcon(openWindowIcon());
    connect(openWindowAction_, &QAction::triggered, this, &CodeBlockWidget::openInWindow);
    addCodeAction(openWindowAction_);

    formatAction_ = new QAction(tr("Format"), this);
    formatAction_->setObjectName(QStringLiteral("mamCodeBlockFormat"));
    formatAction_->setToolTip(tr("Format JSON or XML for reading"));
    formatAction_->setCheckable(true);
    connect(formatAction_, &QAction::toggled, this, [this](bool) { updateDisplayedCode(); });
    addCodeAction(formatAction_);

    // Plugins provide the execution backend. Psi shows the control only when
    // a plugin supplies an action; it never executes received text itself.
    runAction_ = new QAction(tr("Run"), this);
    runAction_->setObjectName(QStringLiteral("mamCodeBlockRun"));
    connect(runAction_, &QAction::triggered, this, &CodeBlockWidget::confirmRun);
    addCodeAction(runAction_);
    actionButtons_.value(runAction_)->hide();

    Mattermost::OverlayScrollBarManager::setEdgeNavigationButtonsEnabled(*editor_, false);
    Mattermost::OverlayScrollBarManager::attach(*editor_);
    setCode(QString(), QString());
}

CodeBlockWidget::~CodeBlockWidget()
{
    // QObject children (including owned QActions) emit destroyed() from the
    // QWidget base destructor, after actionButtons_ itself has been destroyed.
    for (QAction *action : actionButtons_.keys())
        disconnect(action, &QObject::destroyed, this, nullptr);
}

void CodeBlockWidget::addCodeAction(QAction *action)
{
    if (!action || actionButtons_.contains(action))
        return;
    auto *button = new QToolButton(this);
    button->setObjectName(QStringLiteral("mamCodeBlockAction"));
    button->setAutoRaise(false);
    button->setFocusPolicy(Qt::NoFocus);
    button->setCursor(Qt::PointingHandCursor);
    button->setDefaultAction(action);
    button->setToolButtonStyle(action->icon().isNull() ? Qt::ToolButtonTextOnly : Qt::ToolButtonIconOnly);
    button->setMinimumHeight(23);
    button->setStyleSheet(QStringLiteral(
        "QToolButton#mamCodeBlockAction { color: #f1f3ed; background: #50554b;"
        " border: 1px solid #787e73; border-radius: 5px; padding: 2px 6px; }"
        "QToolButton#mamCodeBlockAction:hover { background: #656d5e; }"
        "QToolButton#mamCodeBlockAction:checked { background: #777f6f; border-color: #b4c1ab; }"
        "QToolButton#mamCodeBlockAction:pressed { background: #777f6f; }"));
    auto *tools = action == copyAction_ ? overlayLayout_ : actionsLayout_;
    tools->addWidget(button);
    actionButtons_.insert(action, button);
    if (action == copyAction_)
        button->installEventFilter(this);
    connect(action, &QObject::destroyed, this, [this, action] { removeCodeAction(action); });
    updateGeometry();
}

void CodeBlockWidget::removeCodeAction(QAction *action)
{
    if (action)
        disconnect(action, &QObject::destroyed, this, nullptr);
    auto *button = actionButtons_.take(action);
    if (!button)
        return;
    button->hide();
    button->parentWidget()->layout()->removeWidget(button);
    button->deleteLater();
    updateGeometry();
}

void CodeBlockWidget::setRunAction(QAction *action)
{
    // The passed action cannot be added directly as a button: its triggered()
    // signal would bypass the mandatory confirmation. Only the guarded proxy
    // is exposed in the header.
    if (runTarget_)
        disconnect(runTarget_, nullptr, runAction_, nullptr);
    runTarget_ = action;
    auto *button = actionButtons_.value(runAction_);
    button->setVisible(action != nullptr);
    runAction_->setEnabled(action && action->isEnabled());
    if (action) {
        connect(action, &QObject::destroyed, runAction_, [proxy = runAction_] {
            proxy->setEnabled(false);
        });
        connect(action, &QAction::changed, runAction_, [proxy = runAction_, guard = QPointer<QAction>(action)] {
            proxy->setEnabled(guard && guard->isEnabled());
        });
    }
    updateGeometry();
}

void CodeBlockWidget::setExecutionProvenance(bool messageEncrypted, bool verifiedOmemo)
{
    messageEncrypted_ = messageEncrypted;
    verifiedOmemo_ = verifiedOmemo;
}

void CodeBlockWidget::confirmRun()
{
    const QPointer<QAction> target = runTarget_;
    if (!target || !target->isEnabled())
        return;
    QMessageBox dialog(QMessageBox::Warning, tr("Run received code?"),
                       tr("Executing code from a message can read, modify or delete local data."
                          " Only continue if you have reviewed the code and trust its source."),
                       QMessageBox::NoButton, this);
    auto *run = dialog.addButton(tr("Run"), QMessageBox::AcceptRole);
    auto *cancel = dialog.addButton(QMessageBox::Cancel);
    dialog.setDefaultButton(cancel);
    dialog.setEscapeButton(cancel);
    if (!(messageEncrypted_ && verifiedOmemo_)) {
        auto *acceptRisk = new QCheckBox(
            tr("I understand and accept the risk of running code from an unverified source."), &dialog);
        dialog.setCheckBox(acceptRisk);
        run->setEnabled(false);
        connect(acceptRisk, &QCheckBox::toggled, run, &QPushButton::setEnabled);
    }
    QPointer<CodeBlockWidget> self(this);
    dialog.exec();
    if (self && target && dialog.clickedButton() == run && run->isEnabled())
        target->trigger();
}

void CodeBlockWidget::updateLanguageSelector()
{
    QString label = language_.isEmpty() ? tr("Plain text") : language_;
    for (QAction *option : languageMenu_->actions()) {
        const QString id = option->data().toString();
        option->setChecked(id == language_);
        if (id == language_ && !id.isEmpty())
            label = option->text();
    }
    if (label.size() > 24)
        label = label.left(23) + QChar(0x2026);
    // InstantPopup QToolButton already paints its own drop-down arrow.
    languageSelector_->setText(label);
    languageSelector_->setToolTip(tr("Syntax highlighting: %1. Click to choose another language.").arg(label));
}

void CodeBlockWidget::applyHighlightLanguage()
{
    delete highlighter_;
    highlighter_ = nullptr;
    if (const auto lang = PsiCodeLanguage::fromName(language_)) {
        auto *highlighter = new QSourceHighlite::QSourceHighliter(
            editor_->document(), QSourceHighlite::QSourceHighliter::Monokai);
        highlighter->setCurrentLanguage(*lang);
        highlighter->rehighlight();
        highlighter_ = highlighter;
    }
}

void CodeBlockWidget::setHighlightLanguage(const QString &language)
{
    const QString next = language.trimmed().toLower();
    if (language_ == next)
        return;
    language_ = next;
    // A different highlighting language also resets a temporary pretty view
    // so the recipient's original source is never silently transformed.
    formatAction_->setChecked(false);
    updateLanguageSelector();
    updateFormatAction();
    applyHighlightLanguage();
    updateGeometry();
}

void CodeBlockWidget::setCode(const QString &code, const QString &language)
{
    code_ = code;
    sourceLanguage_ = language.trimmed().toLower();
    language_ = sourceLanguage_;
    delete highlighter_;
    highlighter_ = nullptr;
    formatAction_->setChecked(false);
    formattedCode_.clear();
    editor_->setPlainText(code_);
    updateLanguageSelector();
    updateFormatAction();
    applyHighlightLanguage();
    editor_->moveCursor(QTextCursor::Start);
    editor_->horizontalScrollBar()->setValue(0);
    editor_->verticalScrollBar()->setValue(0);
    updateHeight();
    updateGeometry();
}

QString CodeBlockWidget::displayedCode() const
{
    return editor_->toPlainText();
}

void CodeBlockWidget::updateFormatAction()
{
    formattedCode_.clear();
    const QString syntax = language_.toLower();
    const bool supported = syntax == QLatin1String("json") || syntax == QLatin1String("xml");
    if (supported && code_.size() <= MaximumFormatInput)
        formattedCode_ = syntax == QLatin1String("json") ? prettyJson(code_) : prettyXml(code_);
    const bool valid = supported && !formattedCode_.isEmpty();
    formatAction_->setEnabled(valid);
    formatAction_->setToolTip(valid ? tr("Format for reading (toggle original)")
                                   : tr("Format available for valid JSON or XML, up to 2 MiB"));
    if (auto *button = actionButtons_.value(formatAction_))
        button->setVisible(supported);
}

void CodeBlockWidget::updateDisplayedCode()
{
    const QString text = formatAction_->isChecked() && !formattedCode_.isEmpty()
        ? formattedCode_ : code_;
    if (editor_->toPlainText() != text) {
        const int vertical = editor_->verticalScrollBar()->value();
        const int horizontal = editor_->horizontalScrollBar()->value();
        editor_->setPlainText(text);
        editor_->verticalScrollBar()->setValue(vertical);
        editor_->horizontalScrollBar()->setValue(horizontal);
        applyHighlightLanguage();
    }
    formatAction_->setText(formatAction_->isChecked() ? tr("Original") : tr("Format"));
    if (auto *button = actionButtons_.value(formatAction_))
        button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    updateHeight();
    updateGeometry();
}

void CodeBlockWidget::updateHeight()
{
    if (expandedViewer_) {
        // Unlike an embedded bubble, the detached viewer gives the editor all
        // available window height, without an arbitrary 25-line restriction.
        editorHeight_ = 0;
    } else {
        int visibleLines = std::max(1, editor_->document()->blockCount());
        if (wrapAction_ && wrapAction_->isChecked()) {
            // A wrapped paragraph can occupy several visual lines. Estimate
            // only up to the 25-line cap, without measuring huge source files.
            visibleLines = 0;
            const QFontMetrics metrics(editor_->font());
            const int available = std::max(1, editor_->viewport()->width());
            for (QTextBlock block = editor_->document()->begin(); block.isValid() && visibleLines < MaximumVisibleLines;
                 block = block.next()) {
                const QString line = block.text().left(2048);
                visibleLines += std::max(1, (metrics.horizontalAdvance(line) + available - 1) / available);
            }
        }
        editorHeight_ = std::min(MaximumVisibleLines, std::max(1, visibleLines))
            * QFontMetrics(editor_->font()).lineSpacing() + 3;
        editor_->setFixedHeight(editorHeight_);
    }
    if (wrapAction_ && wrapAction_->isChecked()) {
        // Wrapping must not make the bubble as wide as the longest source line.
        preferredWidth_ = 420;
        updateGeometry();
        return;
    }
    int widest = 0;
    const QFontMetrics metrics(editor_->font());
    for (QTextBlock block = editor_->document()->begin(); block.isValid(); block = block.next()) {
        // Bound measuring cost for hostile multi-megabyte lines. Actual text is
        // never truncated, and Qt's scroll model still sees the full width.
        const QString line = block.text().left(2048);
        const int advance = metrics.horizontalAdvance(QString(line).replace(QLatin1Char('\t'), QStringLiteral("    ")));
        widest = std::max(widest, advance);
        if (widest >= MaximumPreferredWidth)
            break;
    }
    preferredWidth_ = std::min(MaximumPreferredWidth,
                               std::max(140, widest + HorizontalInset * 2 + 12));
    updateGeometry();
}

int CodeBlockWidget::naturalWidth() const
{
    // Include the full toolbar even while collapsed so hovering never resizes a bubble.
    const auto *copy = actionButtons_.value(copyAction_);
    const int toolsWidth = actionsLayout_->sizeHint().width() + (copy ? copy->sizeHint().width() + ActionGap : 0);
    return std::min(MaximumPreferredWidth, std::max(preferredWidth_, toolsWidth));
}

QSize CodeBlockWidget::sizeHint() const
{
    if (expandedViewer_)
        return QSize(qMin(naturalWidth(), 900), 600);
    return QSize(naturalWidth(), std::max(ToolHeight, editorHeight_ + 2 * VerticalInset));
}

QSize CodeBlockWidget::minimumSizeHint() const
{
    const QSize preferred = sizeHint();
    return QSize(std::min(100, preferred.width()), preferred.height());
}

void CodeBlockWidget::setExpandedViewer(bool expanded)
{
    if (expandedViewer_ == expanded)
        return;
    expandedViewer_ = expanded;
    if (auto *button = actionButtons_.value(openWindowAction_))
        button->setVisible(!expanded);
    if (expanded) {
        editor_->setMinimumHeight(0);
        editor_->setMaximumHeight(QWIDGETSIZE_MAX);
        editor_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    } else {
        editor_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    }
    updateHeight();
    layout()->invalidate();
    updateGeometry();
}

void CodeBlockWidget::openInWindow()
{
    // An independent top-level window must not depend on the virtualized chat
    // row remaining alive. Copy only the immutable message source and local
    // display options. Never copy plugin actions or execution authority.
    auto *viewer = new CodeBlockWidget;
    viewer->setObjectName(QStringLiteral("mamCodeBlockViewer"));
    viewer->setWindowFlags(Qt::Window);
    viewer->setAttribute(Qt::WA_DeleteOnClose);
    viewer->setWindowTitle(tr("Code"));
    viewer->setExpandedViewer(true);
    viewer->setCode(code_, sourceLanguage_);
    viewer->setHighlightLanguage(language_);
    if (formatAction_->isChecked() && viewer->formatAction()->isEnabled())
        viewer->formatAction()->setChecked(true);
    viewer->wrapAction()->setChecked(wrapAction_->isChecked());

    const QScreen *screen = QGuiApplication::screenAt(QCursor::pos());
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    const QSize available = screen ? screen->availableGeometry().size() : QSize(1024, 768);
    viewer->resize(qMin(900, qMax(1, qRound(available.width() * 0.85))),
                   qMin(700, qMax(1, qRound(available.height() * 0.85))));
    viewer->show();
}

bool CodeBlockWidget::eventFilter(QObject *watched, QEvent *event)
{
    // Keep the tools open across the gaps between buttons until the pointer leaves the entire overlay.
    if (event->type() == QEvent::Enter && watched == actionButtons_.value(copyAction_))
        hoverTools_->show();
    else if (event->type() == QEvent::Leave && watched == overlayLayout_->parentWidget())
        hoverTools_->hide();
    return QWidget::eventFilter(watched, event);
}

void CodeBlockWidget::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::FontChange)
        updateHeight();
}

void CodeBlockWidget::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    if (wrapAction_ && wrapAction_->isChecked() && !expandedViewer_)
        updateHeight();
}

void CodeBlockWidget::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor(87, 89, 81), 1));
    painter.setBrush(CodeSurface);
    painter.drawRoundedRect(rect().adjusted(0, 0, -1, -1), 7, 7);
}
