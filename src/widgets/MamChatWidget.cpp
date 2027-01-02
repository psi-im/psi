/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "MamChatWidget.h"
#include "ChatMessageBody.h"
#include "EmojiSupport.h"
#include "ChatMessageText.h"
#include "ChatSelectionCopy.h"
#include "MamHistoryLog.h"
#include "MamMessageIdentity.h"
#include "MediaViewer.h"
#include "MessagePreview.h"
#include "OverlayScrollBarManager.h"
#include "applicationinfo.h"
#include "encryptionlabel.h"
#include "filesharingmanager.h"
#include "fileutil.h"
#include "iconset.h"
#include "mediadownloadpolicy.h"
#include "mucmessageauthor.h"
#include "psirichtext.h"
#include "qiteanimation.h"
#include "qitemedia.h"
#include "textutil.h"
#include "urlobject.h"
#include <QContextMenuEvent>
#include <QCursor>

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDataStream>
#include <cstring>
#include <QDateTime>
#include <QDesktopServices>
#include <QMessageBox>
#include <QFileIconProvider>
#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QDebug>
#include <QFontInfo>
#include <QFrame>
#include <QFontMetrics>
#include <QGraphicsOpacityEffect>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHash>
#include <QHideEvent>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QKeyEvent>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QMimeDatabase>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPointer>
#include <QPropertyAnimation>
#include <QPixmapCache>
#include <QScopedValueRollback>
#include <QSvgRenderer>
#include <QPushButton>
#include <QPlainTextEdit>
#include <QResizeEvent>
#include <QRegularExpression>
#include <QScrollBar>
#include <QShortcut>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QStyle>
#include <QTemporaryDir>
#include <QToolButton>
#include <QUrlQuery>
#include <QTextBlock>
#include <QTextBlockFormat>
#include <QTextBoundaryFinder>
#include <QTextImageFormat>
#include <QTextFragment>
#include <QTextDocument>
#include <QTextDocumentFragment>
#include <QTextEdit>
#include <QWheelEvent>
#include <QTimer>
#include <QToolTip>
#include <QtMath>
#include <QVBoxLayout>
#include <algorithm>
#include <limits>
#include <optional>

namespace {
ChatMessageBody *rowBody(QWidget *row);

class FileTransferIndicator final : public QWidget {
public:
    explicit FileTransferIndicator(QWidget *parent) : QWidget(parent)
    {
        setFixedSize(24, 24);
        setObjectName(QStringLiteral("mamFileTransfer"));
        hide();
    }

    void setProgress(qreal fraction, bool complete = false)
    {
        fraction_ = fraction;
        complete_ = complete;
        setAccessibleName(complete ? MamChatWidget::tr("Download complete")
                                   : fraction >= 1 ? MamChatWidget::tr("Saving…") : MamChatWidget::tr("Downloading…"));
        setToolTip(accessibleName());
        show();
        syncAnimation();
        update();
    }

protected:
    void showEvent(QShowEvent *) override { syncAnimation(); }
    void hideEvent(QHideEvent *) override { syncAnimation(); }
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QRectF ring(3, 3, 18, 18);
        if (complete_) {
            painter.setPen(QPen(QColor(35, 165, 85), 2, Qt::SolidLine, Qt::RoundCap));
            painter.drawEllipse(ring);
            painter.drawLine(QPointF(7.5, 12), QPointF(11, 15.5));
            painter.drawLine(QPointF(11, 15.5), QPointF(17, 9));
            return;
        }
        painter.setPen(QPen(palette().mid(), 2));
        painter.drawEllipse(ring);
        painter.setPen(QPen(palette().highlight(), 2.5, Qt::SolidLine, Qt::RoundCap));
        const int sweep = fraction_ <= 0 || fraction_ >= 1 ? 70 : qBound(8, qRound(360 * fraction_), 350);
        painter.drawArc(ring, (90 - phase_) * 16, -sweep * 16);
    }

private:
    void syncAnimation()
    {
        if (isVisible() && !complete_) {
            if (!animation_)
                animation_ = ITEAnimationScheduler::instance().subscribeFrames(this, 60, [this] {
                    phase_ = (phase_ + 15) % 360;
                    update();
                    return 60;
                });
        } else if (animation_) {
            ITEAnimationScheduler::instance().unsubscribe(animation_);
            animation_ = 0;
        }
    }

    ITEAnimationScheduler::Subscription animation_ = 0;
    qreal fraction_ = -1;
    int   phase_ = 0;
    bool  complete_ = false;
};

// Psi's colours for the parts of a message are defaults: a style sheet rule
// that colours a part, in the chat window's style sheet or the theme's, keeps
// winning however often Psi recomputes them. QStyleSheetStyle applies rule
// colours over the palette a widget has when it is polished, and restores
// that palette before polishing the widget again. So once a widget has been
// polished, change its palette between an unpolish and a polish.
template <typename Change> void changePartPalette(QWidget *widget, Change change)
{
    QStyle    *style  = widget->style();
    const bool styled = widget->testAttribute(Qt::WA_WState_Polished) && style->inherits("QStyleSheetStyle");
    if (styled)
        style->unpolish(widget);
    QPalette palette = widget->palette();
    change(palette);
    widget->setPalette(palette);
    if (styled)
        style->polish(widget);
}

void setPartTextColor(QWidget *widget, const QColor &color)
{
    changePartPalette(widget, [&color](QPalette &palette) {
        palette.setColor(QPalette::Text, color);
        palette.setColor(QPalette::WindowText, color);
    });
}

// Base for the marks beside a timestamp (delivery checks, edit pencil). They
// share one height and sit on the timestamp's text baseline.
class TimestampMark : public QLabel {
public:
    TimestampMark(QLabel *timestamp, QWidget *parent) : QLabel(parent), timestamp_(timestamp) { }

    void setTimestampFont(const QFont &timeFont)
    {
        setFont(timeFont);
        fontChanged(QFontMetricsF(timeFont));
        update();
    }

protected:
    // Timestamps are either digits ("22:43") or mostly lowercase ("34 minutes
    // ago"). A mark as tall as the digits looks raised beside lowercase text,
    // one as tall as the x-height looks small beside digits; use the middle.
    static qreal markHeight(const QFontMetricsF &metrics)
    {
        return qMax<qreal>(6.0, (metrics.xHeight() + metrics.capHeight()) / 2.0);
    }

    // The timestamp's baseline in this widget's coordinates. QLabel centres
    // its line vertically in its contents rect using fractional metrics, and
    // the widgets may differ in height inside the layout. A baseline derived
    // from this widget's own box drifted by a pixel for point-sized fonts, so
    // take it from the label itself.
    qreal textBaseline() const
    {
        const QLabel       *label   = timestamp_ ? timestamp_.data() : this;
        const QFontMetricsF metrics(label->font());
        const QRect         box     = label->contentsRect();
        const qreal         lineTop = box.top() + (box.height() - (metrics.ascent() + metrics.descent())) / 2.0;
        const qreal         offset
            = label == this ? 0 : label->mapTo(window(), QPoint()).y() - mapTo(window(), QPoint()).y();
        return qRound(lineTop + metrics.ascent()) + offset;
    }

    virtual void fontChanged(const QFontMetricsF &metrics) = 0;

private:
    QPointer<QLabel> timestamp_;
};

// Compact, overlapping checks (like a messenger read indicator), never two
// font glyphs. Using a painter keeps the shape identical under Qt5/Qt6,
// regardless of the platform font, palette, or device pixel ratio.
class DeliveryIndicator final : public TimestampMark {
public:
    DeliveryIndicator(bool read, QLabel *timestamp, QWidget *parent) : TimestampMark(timestamp, parent), read_(read)
    {
        setObjectName(QStringLiteral("mamDeliveryIndicator"));
        setProperty("deliveryState", read ? QStringLiteral("read") : QStringLiteral("delivered"));
        setForegroundRole(QPalette::WindowText);
        setTimestampFont(font());
    }

protected:
    void fontChanged(const QFontMetricsF &metrics) override
    {
        penWidth_ = qMax<qreal>(1.2, metrics.xHeight() * 0.11);
        // Round caps and joins extend half a pen width beyond the stroke
        // centre line, so the centre lines span the mark height minus one pen
        // width across the 7 design units between the stroke tips (y=2) and
        // the vertex (y=9).
        scale_ = qMax<qreal>(0.5, (markHeight(metrics) - penWidth_) / 7.0);
        // Match the timestamp label's line box so both share one baseline.
        setFixedSize(qCeil((designRight() - designLeft) * scale_ + penWidth_), QFontMetrics(font()).height());
    }

    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const qreal baseline = textBaseline();
        const qreal half     = penWidth_ / 2.0;
        QTransform shape;
        shape.translate(half - designLeft * scale_, baseline - half - designVertex * scale_);
        shape.scale(scale_, scale_);

        QColor color = palette().color(QPalette::Text);
        color.setAlpha(155); // Keep each narrow diagonal distinct at small sizes.
        QPen pen(color, penWidth_, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        // Transform the path, not the pen: its logical width and round caps
        // must scale with the display DPR, just like the adjacent text.
        painter.setPen(pen);

        // Keep the long rising strokes separated. The former geometry put
        // the two check vertices only 2.4 design units apart, which collapsed
        // to a blurred line at the small native-chat timestamp size.
        QPainterPath first;
        first.moveTo(designLeft, 6.0);
        first.lineTo(4.0, designVertex);
        first.lineTo(10.7, designTip);
        painter.drawPath(shape.map(first));

        if (read_) {
            // Only the short exposed portion of the second downstroke is
            // drawn. Its hidden start would fall behind the first check.
            // The second vertex and rising stroke are 4.5 units to the
            // right, making both strokes independently visible when scaled.
            QPainterPath second;
            second.moveTo(7.4, 7.9);
            second.lineTo(8.5, designVertex);
            second.lineTo(15.2, designTip);
            painter.drawPath(shape.map(second));
        }
    }

private:
    static constexpr qreal designLeft   = 1.0; // leftmost stroke point
    static constexpr qreal designTip    = 2.0; // y of the rising stroke tips
    static constexpr qreal designVertex = 9.0; // y of the check vertices
    qreal                  designRight() const { return read_ ? 15.2 : 10.7; }

    bool  read_;
    qreal penWidth_ = 1.2;
    qreal scale_    = 1.0;
};

// A Psi iconset icon (edit pencil, encryption lock) at the timestamp font
// size, centred on the delivery checks. These icons are thin shapes filling
// their 16 px box, so shrinking them to the check height made them nearly
// invisible.
class IconMark final : public TimestampMark {
public:
    IconMark(const QString &iconName, QLabel *timestamp, QWidget *parent) :
        TimestampMark(timestamp, parent), iconName_(iconName)
    {
        setTimestampFont(font());
    }

protected:
    void fontChanged(const QFontMetricsF &metrics) override
    {
        const QString &name = iconName_;
        const PsiIcon *icon = IconsetFactory::iconPtr(name);
        const int            native = icon && icon->size().height() > 0 ? icon->size().height() : 16;
        const int            target = qMax(8, QFontInfo(font()).pixelSize());
        // Within a pixel of the icon's own size, draw it unscaled and crisp.
        size_       = qAbs(target - native) <= 1 ? native : target;
        markCenter_ = markHeight(metrics) / 2.0;
        setFixedSize(size_, qMax(size_, QFontMetrics(font()).height()));

        const qreal ratio  = size_ == native ? 1.0 : devicePixelRatioF();
        QPixmap     pixmap = IconsetFactory::iconPixmap(name, QSize(qRound(size_ * ratio), qRound(size_ * ratio)));
        if (!pixmap.isNull() && pixmap.height() != qRound(size_ * ratio))
            pixmap = pixmap.scaled(qRound(size_ * ratio), qRound(size_ * ratio), Qt::KeepAspectRatio,
                                   Qt::SmoothTransformation);
        pixmap.setDevicePixelRatio(ratio);
        setPixmap(pixmap); // Keeps pixmap() meaningful for tests and tools.
    }

    void paintEvent(QPaintEvent *) override
    {
        const QPixmap icon = pixmap(Qt::ReturnByValue);
        if (icon.isNull())
            return;
        QPainter painter(this);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        // Same vertical centre as the checks beside it; whole pixels keep an
        // unscaled icon sharp.
        const int top = qRound(textBaseline() - markCenter_ - size_ / 2.0);
        painter.drawPixmap(QRect(0, top, size_, size_), icon);
    }

private:
    QString iconName_;
    int     size_       = 16;
    qreal   markCenter_ = 4.0;
};

} // namespace

// A selection or find bar is a mode of the whole visible chat, not just the
// focused message list. Accept ShortcutOverride before the enclosing close
// action can fire, then consume the corresponding KeyPress. A separate
// filter avoids forwarding unrelated application events to the row filters.
class MamChatWidget::EscapeFilter final : public QObject {
public:
    explicit EscapeFilter(MamChatWidget &owner) : owner_(owner) { }
    ~EscapeFilter() override { setActive(false); }

    void setActive(bool active)
    {
        if (active_ == active)
            return;
        active_ = active;
        if (qApp) {
            if (active)
                qApp->installEventFilter(this);
            else
                qApp->removeEventFilter(this);
        }
    }

protected:
    bool eventFilter(QObject *target, QEvent *event) override
    {
        if (event->type() != QEvent::ShortcutOverride && event->type() != QEvent::KeyPress)
            return false;

        const auto *widget = qobject_cast<QWidget *>(target);
        if (!widget || !owner_.isVisible() || widget->window() != owner_.window()
            || QApplication::activePopupWidget())
            return false;

        auto *key = static_cast<QKeyEvent *>(event);
        if (key->key() != Qt::Key_Escape || key->modifiers() != Qt::NoModifier
            || (owner_.selectedKeys_.isEmpty() && !owner_.findBarOpen_))
            return false;

        key->accept();
        if (event->type() == QEvent::KeyPress) {
            if (!owner_.selectedKeys_.isEmpty())
                owner_.cancelMessageSelection();
            else
                emit owner_.closeFindBarRequested();
        }
        return true;
    }

private:
    MamChatWidget &owner_;
    bool active_ = false;
};

MamChatWidget::~MamChatWidget() = default;

MamChatWidget::MamChatWidget(QWidget *parent)
    : Mattermost::LongListWidget(parent, [this](int index) { return estimatedItemHeight(index); })
{
    // Native chat logs should meet the splitter edge without the default
    // QAbstractScrollArea frame, in both private and group conversations.
    setFrameShape(QFrame::NoFrame);
    qRegisterMetaType<ChatReply>();
    qRegisterMetaType<MamHistorySource::Request>();
    ownedRenderer_ = theme_.renderer();
    renderer_      = ownedRenderer_.get();
    // Coalesced single-shot timer: no updates while a chat is hidden and
    // no per-second activity. Only the next visible relative-time boundary
    // schedules a wake-up.
    timestampTimer_ = new QTimer(this);
    timestampTimer_->setObjectName(QStringLiteral("mamTimestampRefresh"));
    timestampTimer_->setSingleShot(true);
    timestampTimer_->setTimerType(Qt::CoarseTimer);
    connect(timestampTimer_, &QTimer::timeout, this, [this] { updateTimestamps(); });
    // Deliberately visible in normal terminal output. The reported XMPP
    // software_version may be stale after a CMake reconfigure/rebuild.
    qCDebug(PsiMam::historyLog).noquote() << "timeline-created build=history-demand-v4 widget=" << this;
    setDefaultItemHeight(72);
    setMaterializationLimit(160);
    setViewportResidencyEnabled(true);
    setResizeAnchor(ResizeAnchor::Center);
    setRequestBlockSize(40);
    // Keep one semantic hover owner across row gaps and the viewport-owned
    // action bar, as MatterLeast does. Opaque row/text surfaces need the same
    // highlight color as the overlay painted by LongListWidget underneath.
    viewport()->installEventFilter(this);

    // MatterLeast-style floating whole-message selection controls.
    selectionToolbar_ = new QFrame(viewport());
    selectionToolbar_->setObjectName(QStringLiteral("mamSelectionToolbar"));
    selectionToolbar_->setFrameShape(QFrame::StyledPanel);
    selectionToolbar_->setAutoFillBackground(true);
    auto *tools = new QHBoxLayout(selectionToolbar_);
    tools->setContentsMargins(8, 4, 8, 4);
    tools->setSpacing(6);
    selectionCountLabel_ = new QLabel(selectionToolbar_);
    tools->addWidget(selectionCountLabel_);
    auto *copy = new QPushButton(tr("Copy"), selectionToolbar_);
    copy->setObjectName(QStringLiteral("mamCopySelected"));
    auto *remove = new QPushButton(tr("Delete locally"), selectionToolbar_);
    remove->setObjectName(QStringLiteral("mamDeleteSelectedLocally"));
    remove->setToolTip(tr("Remove selected messages from this device. Cached files are kept."));
    auto *retractSelected = new QPushButton(tr("Retract"), selectionToolbar_);
    retractSelected->setObjectName(QStringLiteral("mamRetractSelected"));
    retractSelected->setToolTip(tr("Request retraction for eligible selected messages."));
    tools->addWidget(retractSelected);
    connect(retractSelected, &QPushButton::clicked, this, &MamChatWidget::retractSelectedMessages);
    auto *cancel = new QPushButton(tr("Cancel"), selectionToolbar_);
    tools->addWidget(copy);
    tools->addWidget(remove);
    tools->addWidget(cancel);
    connect(copy, &QPushButton::clicked, this, &MamChatWidget::copySelectedMessages);
    connect(remove, &QPushButton::clicked, this, &MamChatWidget::deleteSelectedMessagesLocally);
    connect(cancel, &QPushButton::clicked, this, &MamChatWidget::cancelMessageSelection);
    selectionToolbar_->hide();
    // MatterLeast-style floating message actions: one rounded overlay frame
    // with [quick reactions | react | more]. It is anchored at its right edge,
    // so the quick-reaction slot grows leftwards and the react/more buttons
    // never move under the pointer. Rarely used and destructive actions stay
    // behind the "more" menu.
    messageActions_ = new QFrame(viewport());
    messageActions_->setObjectName(QStringLiteral("mamMessageActions"));
    messageActions_->setFrameShape(QFrame::NoFrame);
    messageActions_->setStyleSheet(QStringLiteral("QFrame#mamMessageActions { background-color: palette(base);"
                                                  " border: 1px solid palette(mid); border-radius: 5px; }"));
    messageActions_->installEventFilter(this);
    auto *toolbar = new QHBoxLayout(messageActions_);
    toolbar->setContentsMargins(3, 2, 3, 2);
    toolbar->setSpacing(0);
    const auto makeActionButton = [this](QWidget *parent, const QString &objectName, const QString &tooltip) {
        auto *button = new QPushButton(parent);
        button->setObjectName(objectName);
        button->setFlat(true);
        button->setFixedSize(28, 28);
        button->setCursor(Qt::PointingHandCursor);
        button->setToolTip(tooltip);
        button->setAccessibleName(tooltip);
        button->installEventFilter(this);
        return button;
    };

    quickReactions_ = new QWidget(messageActions_);
    quickReactions_->setObjectName(QStringLiteral("mamQuickReactions"));
    quickReactions_->setMinimumWidth(0);
    quickReactions_->setMaximumWidth(0);
    quickReactions_->installEventFilter(this);
    auto *quickLayout = new QHBoxLayout(quickReactions_);
    // The 1 px right margin separates the slot from the react button and
    // exists only while the slot is expanded.
    quickLayout->setContentsMargins(0, 0, 1, 0);
    quickLayout->setSpacing(1);
    refreshQuickReactions();
    toolbar->addWidget(quickReactions_);
    quickAnimation_ = new QPropertyAnimation(quickReactions_, "maximumWidth", this);
    quickAnimation_->setDuration(110);
    connect(quickAnimation_, &QPropertyAnimation::valueChanged, this, &MamChatWidget::positionMessageActions);
    quickHideTimer_ = new QTimer(this);
    quickHideTimer_->setSingleShot(true);
    quickHideTimer_->setInterval(180);
    connect(quickHideTimer_, &QTimer::timeout, this, [this] { setQuickReactionsExpanded(false); });

    auto *buttons       = new QWidget(messageActions_);
    auto *buttonsLayout = new QHBoxLayout(buttons);
    buttonsLayout->setContentsMargins(0, 0, 0, 0);
    buttonsLayout->setSpacing(1);
    toolbar->addWidget(buttons);

    // React is the leftmost ordinary action: the quick reactions open next
    // to it and must not appear over another button.
    chooseReaction_ = makeActionButton(buttons, QStringLiteral("mamChooseReaction"), tr("Add reaction"));
    const QPixmap smile = IconsetFactory::iconPixmap(QStringLiteral("psi/smile"), QSize(18, 18));
    if (smile.isNull()) {
        chooseReaction_->setText(QString::fromUtf8("☺"));
    } else {
        chooseReaction_->setIcon(QIcon(smile));
        chooseReaction_->setIconSize(QSize(18, 18));
    }
    buttonsLayout->addWidget(chooseReaction_);
    connect(chooseReaction_, &QPushButton::clicked, this, [this] {
        const int at = indexOfKey(actionKey_);
        if (reactionsEnabled_ && at >= 0)
            emit emojiChooserRequested(reactionKey(items_.at(at)),
                                       chooseReaction_->mapToGlobal(QPoint(0, chooseReaction_->height())));
    });

    moreActions_ = makeActionButton(buttons, QStringLiteral("mamMoreActions"), tr("More actions"));
    moreActions_->setText(QString::fromUtf8("⋯"));
    buttonsLayout->addWidget(moreActions_);
    messageMenu_ = new QMenu(this);
    messageMenu_->setObjectName(QStringLiteral("mamMessageMenu"));
    auto *retract = messageMenu_->addAction(tr("Retract message"));
    retract->setObjectName(QStringLiteral("mamRetractMessage"));
    connect(moreActions_, &QPushButton::clicked, this, [this] {
        // The overlay may hide while the menu is open; act on the row that
        // opened it, not on whatever is hovered later.
        messageMenu_->setProperty("_psiMamRowKey", actionKey_);
        messageMenu_->popup(moreActions_->mapToGlobal(QPoint(0, moreActions_->height())));
    });
    connect(retract, &QAction::triggered, this, [this] {
        retractMessage(messageMenu_->property("_psiMamRowKey").toString());
    });

    actionsOpacity_ = new QGraphicsOpacityEffect(messageActions_);
    actionsOpacity_->setOpacity(1.0);
    messageActions_->setGraphicsEffect(actionsOpacity_);
    actionsFade_ = new QPropertyAnimation(actionsOpacity_, "opacity", this);
    actionsFade_->setDuration(120);
    connect(actionsFade_, &QPropertyAnimation::finished, this, [this] {
        if (actionsFade_->endValue().toReal() <= 0.0)
            hideMessageActions();
    });
    messageActions_->hide();
    actionHideTimer_ = new QTimer(this);
    actionHideTimer_->setSingleShot(true);
    actionHideTimer_->setInterval(160);
    connect(actionHideTimer_, &QTimer::timeout, this, [this] {
        if (!messageActions_->isVisible() || messageActions_->underMouse())
            return;
        actionsFade_->stop();
        actionsFade_->setStartValue(actionsOpacity_->opacity());
        actionsFade_->setEndValue(0.0);
        actionsFade_->start();
    });
    auto *copyShortcut = new QShortcut(QKeySequence::Copy, this);
    copyShortcut->setObjectName(QStringLiteral("mamCopyShortcut"));
    copyShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    copyShortcut->setEnabled(false); // Single-message QLabel Ctrl+C stays intact.
    connect(copyShortcut, &QShortcut::activated, this, &MamChatWidget::copySelectedMessages);

    // Scrolling (e.g. with the wheel) while the left button is held moves rows
    // under a stationary pointer without any MouseMove. Re-evaluate the drag
    // selection so the rows scrolled under the cursor are selected too. This
    // runs after LongListWidget has laid out the new scroll position.
    connect(verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int) {
        // The visible row set can remain unchanged during the last few pixels
        // of scrolling. Recheck the exact bottom only while unread is pending.
        if (unreadTailPending_)
            refreshUnreadEdgeBadge();
        if (!mousePressed_ || !QGuiApplication::mouseButtons().testFlag(Qt::LeftButton))
            return;
        updateDragSelection(viewport()->mapFromGlobal(QCursor::pos()));
    });

    connect(this, &Mattermost::LongListWidget::userScrollStarted, this, [this] {
        ++archiveIntentSerial_;
        failedPayloadKeys_.clear();
        followingInitialTail_ = false;
        rangeDemandAllowed_      = true;
        historyFillTargetPixels_ = -1; // A gesture cancels the previous fill demand.
        hideMessageActions();
    });
    // Momentum advances asynchronously. Check an edge after each actual
    // user step, including an outward attempt when a scrollbar cannot move.
    connect(this, &Mattermost::LongListWidget::userScrollStep, this, [this](int direction) {
        const auto visible = visibleRange();
        auto *bar = verticalScrollBar();
        if (edgeScrollIntent_ == archiveIntentSerial_)
            return;
        if (direction < 0 && (bar->value() == bar->minimum()
                              || (visible.isValid() && visible.first <= 1))) {
            edgeScrollIntent_ = archiveIntentSerial_;
            requestOlderMessages("scroll-step");
        } else if (direction > 0 && historyBrowserMode_
                   && (bar->value() == bar->maximum()
                       || (visible.isValid() && visible.last >= itemCount() - 2))) {
            edgeScrollIntent_ = archiveIntentSerial_;
            requestNewerMessages();
        }
    });
    // actionTriggered is a user-directed scrollbar action, including an
    // outward PageUp/StepUp at value == minimum (which cannot decrease).
    // Programmatic changes during prepends/layout never emit this signal.
    auto *bar = verticalScrollBar();
    bar->installEventFilter(this); // Wheel/keyboard input can occur at an unmoving minimum.
    connect(bar, &QScrollBar::actionTriggered, this, [this, bar](int action) {
        const bool upward = action == QAbstractSlider::SliderSingleStepSub
            || action == QAbstractSlider::SliderPageStepSub
            || action == QAbstractSlider::SliderToMinimum
            || (action == QAbstractSlider::SliderMove && bar->sliderPosition() < bar->value());
        const bool downward = historyBrowserMode_ && (action == QAbstractSlider::SliderSingleStepAdd
            || action == QAbstractSlider::SliderPageStepAdd || action == QAbstractSlider::SliderToMaximum
            || (action == QAbstractSlider::SliderMove && bar->sliderPosition() > bar->value()));
        if (!upward && !downward)
            return;
        const quint64 serial = historyRequestSerial_;
        QTimer::singleShot(0, this, [this, bar, serial, upward] {
            if (historyRequestSerial_ != serial)
                return; // Another handler already consumed this action.
            const auto visible = visibleRange();
            if (upward && (bar->value() == bar->minimum() || (visible.isValid() && visible.first <= 1)))
                requestOlderMessages("scrollbar");
            else if (!upward && (bar->value() == bar->maximum()
                                  || (visible.isValid() && visible.last >= itemCount() - 2)))
                requestNewerMessages();
        });
    });

    connect(this, &MamChatWidget::historyPayloadUnavailable, this, [this] {
        if (isVisible())
            QToolTip::showText(viewport()->mapToGlobal(viewport()->rect().center()),
                               tr("Some messages could not be loaded from local history."), viewport());
    });
    connect(this, &Mattermost::LongListWidget::rangeRequested, this, &MamChatWidget::requestArchiveRange);
    connect(this, &Mattermost::LongListWidget::visibleRangeChanged, this, [this](int, int) {
        // Visibility is a geometry fact, not authorization to fetch more MAM.
        updateTimestamps();
        refreshUnreadEdgeBadge();
    });
    connect(this, &Mattermost::LongListWidget::materializedRangeChanged, this, [this](int, int) {
        updateTimestamps();
        refreshUnreadEdgeBadge();
        scheduleInitialHistoryFillCheck();
        schedulePayloadTrim();
        QTimer::singleShot(0, this, &MamChatWidget::requestVisibleReplyPayloads);
    });
}

bool MamChatWidget::updateDragSelection(const QPoint &where)
{
    const int anchor = indexOfKey(pressedKey_);
    if (anchor < 0)
        return false;
    // Until the pointer leaves the pressed row, the drag belongs to text
    // selection inside that message.
    if (!selectingByDrag_) {
        if (QWidget *row = rowWidget(anchor)) {
            const QRect rect(row->mapTo(viewport(), QPoint()), row->size());
            if (where.y() >= rect.top() && where.y() <= rect.bottom())
                return false;
        }
    }
    const int now = historySource_.knownIndex(indexAtViewportPosition(where.y()));
    if (now < 0)
        return false;
    if (!selectingByDrag_) {
        selectingByDrag_ = true;
        // The pressed row holds Qt's implicit mouse grab, but scrolling can
        // evict (hide and delete) it. Its moves and the final release would
        // then be lost. Hold an explicit grab on the viewport for the rest of
        // the gesture instead.
        if (viewport()->isVisible())
            viewport()->grabMouse();
    }
    QHash<QString, TextEdge> edges;
    if (classicSelection_ && pressedTextPosition_ >= 0) {
        const auto capture = [&](int at, bool start, int position) {
            const auto &entry = items_.at(at);
            auto *content = rowBody(rowWidget(at));
            if (!content || !content->codeBlocks().isEmpty()) {
                if (at == anchor && textEdges_.contains(entry.key))
                    edges.insert(entry.key, textEdges_.value(entry.key));
                return;
            }
            auto *body = content->text();
            if (position < 0) {
                const auto point = body->viewport()->mapFrom(viewport(), where);
                if (!body->viewport()->rect().contains(point))
                    return;
                position = body->cursorForPosition(point).position();
            }
            const int length = body->document()->characterCount() - 1;
            if (position > length)
                return;
            // The pointer can return to the pressed row after crossing a boundary.
            const int from = anchor == now ? qMin(pressedTextPosition_, position) : start ? position : 0;
            const int to = anchor == now ? qMax(pressedTextPosition_, position) : start ? length : position;
            if (to > length)
                return;
            const auto previous = textEdges_.constFind(entry.key);
            if (previous != textEdges_.cend() && previous->start == from && previous->end == to
                && previous->revision == entry.payloadRevision) {
                edges.insert(entry.key, *previous);
                return;
            }
            QTextCursor cursor(body->document());
            cursor.setPosition(from);
            cursor.setPosition(to, QTextCursor::KeepAnchor);
            QString text = cursor.selection().toPlainText();
            if (text.contains(QChar::ObjectReplacementCharacter)) {
                QTextDocument fragment;
                QTextCursor(&fragment).insertFragment(cursor.selection());
                text = PsiRichText::convertToPlainText(&fragment);
            }
            if (!from && body->document()->characterAt(0) == QChar::ObjectReplacementCharacter
                && text.startsWith(QLatin1Char(' ')))
                text.remove(0, 1); // Space after the inline message icon.
            edges.insert(entry.key, { from, to, entry.payloadRevision, text });
        };
        if (anchor != now)
            capture(anchor, anchor < now, pressedTextPosition_);
        capture(now, now < anchor, -1);
    }
    selectRange(anchor, now, std::move(edges));
    return true;
}

void MamChatWidget::finishDragSelection()
{
    pressedTextPosition_ = -1;
    mousePressed_        = false;
    selectingByDrag_     = false;
    swallowMouseRelease_ = false;
    if (QWidget::mouseGrabber() == viewport())
        viewport()->releaseMouse();
}

QWidget *MamChatWidget::rowWidget(int at) const
{
    return Mattermost::LongListWidget::itemWidget(historySource_.logicalIndex(at));
}
QVector<int> MamChatWidget::materializedRows() const
{
    QVector<int> result;
    for (int logical : Mattermost::LongListWidget::materializedIndices()) {
        const int at = historySource_.knownIndex(logical);
        if (at >= 0)
            result.append(at);
    }
    return result;
}
Mattermost::LongListWidget::Range MamChatWidget::knownVisibleRange() const
{
    const auto visible = visibleRange();
    if (!visible.isValid())
        return {};
    if (!historySource_.isVirtual())
        return { qMax(0, visible.first), qMin(int(items_.size()) - 1, visible.last) };
    const auto &positions = historySource_.positions_;
    const auto  first     = std::lower_bound(positions.cbegin(), positions.cend(), visible.first);
    const auto  end       = std::upper_bound(first, positions.cend(), visible.last);
    return first == end ? Range {} : Range { int(first - positions.cbegin()), int(end - positions.cbegin()) - 1 };
}

int MamChatWidget::draftVisualIndex(int draft) const { return historySource_.itemCount() + draft; }

QString MamChatWidget::itemIdentity(const QWidget *widget) const
{
    return widget ? widget->property("_psiMamRowKey").toString() : QString();
}
int MamChatWidget::indexOfItemIdentity(const QString &key) const
{
    for (int i = 0; i < liveDrafts_.size(); ++i)
        if (key == QStringLiteral("rtt:draft:") + liveDrafts_.at(i).key)
            return draftVisualIndex(i);
    const int source = historySource_.indexOfKey(key);
    return source;
}
bool MamChatWidget::isModelItemAvailable(int index) const
{
    return (index >= historySource_.itemCount() && index < draftVisualIndex(liveDrafts_.size()))
        || historySource_.isAvailable(index);
}
void MamChatWidget::replaceRow(int at)
{
    const int logical = historySource_.logicalIndex(at);
    if (logical >= 0)
        Mattermost::LongListWidget::replaceItem(logical);
}
void MamChatWidget::indexHistoryRow(int at)
{
    const auto &row = items_.at(at);
    if (row.message.type() != MessageView::Message)
        return;
    const auto index = [this, at](const QString &id) {
        if (id.isEmpty())
            return;
        const auto range = messageIdRows_.equal_range(id);
        if (std::find(range.first, range.second, at) == range.second)
            messageIdRows_.insert(id, at);
    };
    row.forEachStanzaId(index);
    index(reactionTarget(row.message));
    index(row.message.roomStanzaId());
    index(retractionTarget(row.message));
}

void MamChatWidget::rebuildMessageIdIndex()
{
    messageIdRows_.clear();
    messageIdRows_.reserve(items_.size());
    for (int at = 0; at < items_.size(); ++at)
        indexHistoryRow(at);
}

void MamChatWidget::insertHistoryRows(int at, int count, InsertViewportPolicy policy)
{
    const bool appending = at + count == items_.size();
    if (appending) {
        for (int i = at; i < at + count; ++i)
            indexHistoryRow(i);
    } else {
        rebuildMessageIdIndex();
        unreadCountsDirty_ = true;
    }
    if (historySource_.isVirtual()) {
        if (appending && liveDrafts_.isEmpty() && at == historySource_.positions_.size()
            && items_.size() <= 1000000) {
            // Appended live rows have no RSM rank. They follow the last
            // concrete position without reprojecting the earlier windows.
            int logical = historySource_.positions_.isEmpty() ? 0 : historySource_.positions_.constLast() + 1;
            const int first = logical;
            for (int i = at; i < at + count; ++i, ++logical) {
                historySource_.positions_.append(logical);
                historySource_.indexes_.insert(items_.at(i).key, logical);
            }
            historySource_.estimatedTotal_ = qMax(historySource_.estimatedTotal_, qint64(items_.size()));
            historySource_.logicalCount_ = qMax(historySource_.logicalCount_, logical);
            setItemCount(historySource_.logicalCount_);
            setRangeAvailable(first, logical - 1, true);
        } else {
            syncSourceLayout();
        }
    } else {
        if (at == historySource_.logicalCount_ && appending) {
            // Dense positions and earlier stable keys survive a tail append.
            for (int i = at; i < at + count; ++i)
                historySource_.indexes_.insert(items_.at(i).key, i);
            historySource_.logicalCount_ += count;
            historySource_.estimatedTotal_ = historySource_.logicalCount_;
        } else {
            historySource_.rebuild();
        }
        Mattermost::LongListWidget::insertItems(at, count, policy);
    }
    // An insertion may remove a date divider from the following row.
    // Update in place to preserve its QWidget identity and scroll anchor.
    updateAdjacentDateDivider(at + count);
}
void MamChatWidget::removeHistoryRows(int at, int count)
{
    if (!sendRetries_.isEmpty())
        for (int i = at; i < at + count; ++i)
            sendRetries_.remove(items_.at(i).payloadRevision);
    historySource_.eraseKnownRows(at, count);
    rebuildMessageIdIndex();
    unreadCountsDirty_ = true;
    if (historySource_.isVirtual())
        syncSourceLayout();
    else {
        historySource_.rebuild();
        Mattermost::LongListWidget::removeItems(at, count);
    }
    // Coalescing revisions can expose a different day at this boundary.
    updateAdjacentDateDivider(at);
}
void MamChatWidget::syncSourceLayout(bool enableVirtual)
{
    // Let the existing semantic remap transaction carry widgets and measured
    // heights. The source changes only identity -> logical-index mappings.
    for (int at : materializedRows())
        if (const auto *row = rowWidget(at))
            measuredMessageHeights_.insert(row->property("_psiMamRowKey").toString(),
                                           new QPair<int, int>(viewport()->width(), qMax(1, row->height())));
    auto previous = historySource_.positions_;
    if (!historySource_.isVirtual())
        for (int i = 0; i < historySource_.itemCount(); ++i)
            previous.append(i);
    for (int i = historySource_.itemCount(); i < itemCount(); ++i)
        previous.append(i);
    if (!followingInitialTail_ && !hasViewportLock()) {
        const int logical  = viewportCenterIndex();
        qreal     fraction = 0;
        if (Mattermost::LongListWidget::itemWidget(logical)
            && captureSemanticAnchorFraction(logical, SemanticAnchorPoint::ItemCenter, fraction))
            lockViewportToSemanticAnchor(logical, SemanticAnchorPoint::ItemCenter, fraction);
    }
    if (enableVirtual) {
        if (!historySource_.isVirtual())
            setDefaultItemHeight(qMax(1, qRound(estimatedAverageMessageHeight())));
        historySource_.enableVirtual();
    } else
        historySource_.rebuild();
    const int count = historySource_.itemCount() + liveDrafts_.size();
    if (count > itemCount())
        setItemCount(count);
    // A density refinement can shrink estimated geometry below the old seek
    // slot. Move the existing seek to the same event before setItemCount can
    // retire its generation. LongListWidget still owns all geometry/locks.
    if (archiveRangeActive_ && activeArchiveRange_.generation > 0 && count > 0)
        resolveSeekTarget(historySource_.logicalPositionForEvent(historySource_.navigationTarget()),
                          activeArchiveRange_.generation);
    if (itemCount() > 0)
        reconcileItemLayout(0, qMin(1, itemCount() - 1));
    if (count < itemCount())
        setItemCount(count);
    for (int logical : previous)
        if (logical < count && !isModelItemAvailable(logical))
            setRangeAvailable(logical, logical, false);
    for (int i = 0; i < items_.size(); ++i) {
        const int logical = historySource_.logicalIndex(i);
        setRangeAvailable(logical, logical, historySource_.isAvailable(logical), Measurement::Preserve);
    }
    if (!liveDrafts_.isEmpty())
        setRangeAvailable(historySource_.itemCount(), count - 1, true);
    qCDebug(PsiMam::historyLog) << "source-layout known=" << items_.size() << "logical=" << count
                                << "eventCount=" << historySource_.archiveCount()
                                << "visibleRatio=" << historySource_.visibleRatio()
                                << "virtual=" << historySource_.isVirtual();
}
void MamChatWidget::restoreArchiveSnapshot(int count, const QString &lastUid)
{
    historySource_.restoreSnapshot(count, lastUid);
}
void MamChatWidget::observeArchivePage(const QStringList &uids, int count, int firstIndex, const QString &before,
                                       const QString &after, bool tailChain, bool stable)
{
    QStringList rowKeys;
    for (const auto &uid : uids) {
        const int at = indexOfKey(QStringLiteral("mam:") + uid);
        rowKeys.append(at < 0 ? QString() : items_.at(at).key);
    }
    historySource_.observePage(uids, rowKeys, count, firstIndex, before, after, tailChain, stable);
    if (historySource_.isVirtual() || (!followingInitialTail_ || initialFillFinished_))
        syncSourceLayout(true);
}
void MamChatWidget::requestArchiveRange(int first, int last, RequestReason reason, quint64 generation)
{
    if (requestEvictedRange(first, last))
        return;
    if (!historySource_.isVirtual() || !rangeDemandAllowed_) {
        finishRangeRequest(first, last);
        return;
    }
    const auto request = historySource_.requestForRange(first, last, suggestedOlderHistoryPageSize(), generation,
                                                        reason == RequestReason::Seek);
    if (request.kind == MamHistorySource::Request::None) {
        finishRangeRequest(first, last);
        return;
    }
    if (archiveRangeActive_) {
        // Density/layout changes can move the same seek far from its old
        // estimated slots. They join its existing navigation; only a new
        // physical/programmatic intent may cancel it for a different area.
        if (activeArchiveIntent_ == archiveIntentSerial_
            || (first <= activeArchiveRange_.last + 1 && last >= activeArchiveRange_.first - 1)) {
            const auto waiter = qMakePair(first, last);
            if (!archiveRangeWaiters_.contains(waiter))
                archiveRangeWaiters_.append(waiter);
            return;
        }
        emit archiveRangeCancelled();
        for (const auto &waiter : archiveRangeWaiters_)
            finishRangeRequest(waiter.first, waiter.second);
    }
    activeArchiveIntent_ = archiveIntentSerial_;
    archiveNavigationKeys_.clear();
    archiveNavigationPixels_ = 0;
    archiveNavigationGoal_   = qMax(1, viewport()->height() * (reason == RequestReason::Seek ? 3 : 1) / 2);
    historySource_.beginNavigation(request);
    activeArchiveRange_  = request;
    archiveRangeWaiters_ = { qMakePair(first, last) };
    archiveRangeActive_  = true;
    qCDebug(PsiMam::historyLog) << "source-demand range=" << first << last << "kind=" << request.kind
                                << "index=" << request.index << "cursor=" << request.cursor << "limit=" << request.limit
                                << "generation=" << generation;
    emit archiveRangeRequested(request);
}
void MamChatWidget::cancelArchiveRanges()
{
    archiveRangeActive_ = archiveRangePaused_ = false;
    rangeDemandAllowed_                       = false;
    emit       archiveRangeCancelled();
    const auto waiters = archiveRangeWaiters_;
    archiveRangeWaiters_.clear();
    for (const auto &waiter : waiters)
        finishRangeRequest(waiter.first, waiter.second);
    setHistoryLoading(false);
}
void MamChatWidget::completeArchiveRange(const MamHistorySource::Request &request, bool success, const QString &error,
                                         bool queryComplete)
{
    if (!archiveRangeActive_ || request.generation != activeArchiveRange_.generation
        || request.kind != activeArchiveRange_.kind || request.index != activeArchiveRange_.index
        || request.cursor != activeArchiveRange_.cursor)
        return;
    QString failure = error;
    if (success && request.kind == MamHistorySource::Request::Index && !historySource_.lastPageWasIndexed()) {
        success = false;
        failure = tr("Archive response omitted the requested index");
    }
    if (success) {
        for (const auto &key : historySource_.lastPageMessageKeys()) {
            if (archiveNavigationKeys_.contains(key))
                continue;
            archiveNavigationKeys_.insert(key);
            const int   at  = indexOfKey(key);
            const auto *row = at >= 0 ? rowWidget(at) : nullptr;
            archiveNavigationPixels_ += row ? qMax(1, row->height()) : qMax(1, qCeil(estimatedAverageMessageHeight()));
        }
        const auto next = historySource_.continueNavigation(request, queryComplete,
                                                            archiveNavigationPixels_ < archiveNavigationGoal_);
        if (next.kind != MamHistorySource::Request::None) {
            activeArchiveRange_ = next;
            qCDebug(PsiMam::historyLog) << "source-continue protocol-only kind=" << next.kind
                                        << "cursor=" << next.cursor << "generation=" << next.generation;
            if (isVisible())
                emit archiveRangeRequested(next);
            else {
                archiveRangePaused_ = true;
                setHistoryLoading(false);
            }
            return;
        }
    }
    archiveRangeActive_ = false;
    // One gesture authorizes this navigation, including its protocol-only
    // continuations. Layout/materialization afterwards cannot start another
    // independent scan of every still-estimated slot around the viewport.
    rangeDemandAllowed_ = false;
    setHistoryLoading(false);
    if (!success) {
        stopHistoryFill();
        if (request.kind == MamHistorySource::Request::Index) {
            historySource_.rejectIndex();
            syncSourceLayout();
            emit archiveSeekUnavailable(failure);
        }
    } else if (request.generation > 0) {
        const auto key = historySource_.closestKnownKey(historySource_.navigationTarget());
        const int  at  = historySource_.indexOfKey(key);
        if (at >= 0)
            resolveSeekTarget(at, request.generation);
        if (historySource_.navigationStalled())
            qCWarning(PsiMam::historyLog) << "source-stop repeated navigation cursor";
    }
    const auto waiters = archiveRangeWaiters_;
    archiveRangeWaiters_.clear();
    for (const auto &waiter : waiters)
        finishRangeRequest(waiter.first, waiter.second);
}

int MamChatWidget::estimatedItemHeight(int index) const
{
    const int at = historySource_.knownIndex(index);
    if (at >= 0) {
        const auto *saved = measuredMessageHeights_.object(items_.at(at).key);
        if (saved && saved->first == viewport()->width() && saved->second > 0)
            return saved->second;
    }
    return defaultItemHeight();
}

namespace {
// QLayout's preferred height uses its preferred width. For a wrapped document
// that width can be much narrower than the timeline, inflating the whole row.
// LongListWidget measures at the viewport width, so report the same height here.
class ChatMessageRow : public QFrame {
public:
    QSize sizeHint() const override { return QSize(0, qMax(1, heightForWidth(qMax(1, width())))); }

    // What the renderer was told and asked for when this row was built.
    NativeChatMessageInfo info;
    NativeChatPartOptions options;
    quint64               rendererGeneration = 0;
    QPointer<QWidget>     actionAnchor;
    QColor                bodyTextColor;
    // The body's palette as Psi last set it, apart from the surface.
    std::optional<QPalette> bodyDefaults;
    ChatMessageBody        *body = nullptr;
};

ChatMessageRow *messageRow(QWidget *widget) { return dynamic_cast<ChatMessageRow *>(widget); }

ChatMessageBody *rowBody(QWidget *row)
{
    auto *message = messageRow(row);
    return message ? message->body : nullptr;
}

// The message body handed to renderers: reply preview, text, file cards and
// reactions in one column. Its size hint reports the natural width of the
// content, so a renderer can shrink a bubble to the text with ordinary layouts.
class MessageBodyPart final : public QWidget {
public:
    explicit MessageBodyPart(QWidget *parent) : QWidget(parent)
    {
        setObjectName(QStringLiteral("mamBodyPart"));
        // As ChatMessageText: the row measures heights with heightForWidth().
        // The height may shrink below the size hint, which is the height at
        // the natural width: a large picture is scaled down to the row, and
        // a minimum height taken from its full size would leave a gap below.
        auto policy = QSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        policy.setHeightForWidth(true);
        setSizePolicy(policy);
        column_ = new QVBoxLayout(this);
        column_->setContentsMargins(0, 0, 0, 0);
        column_->setSpacing(4);
    }

    QVBoxLayout *column() const { return column_; }

    QSize sizeHint() const override
    {
        int width = 0;
        for (int i = 0; i < column_->count(); ++i) {
            QLayoutItem *item   = column_->itemAt(i);
            QWidget     *widget = item->widget();
            if (widget && widget->isHidden())
                continue;
            if (auto *body = qobject_cast<ChatMessageBody *>(widget))
                width = qMax(width, body->naturalWidth());
            else if (auto *preview = qobject_cast<MessagePreview *>(widget))
                width = qMax(width, preview->naturalWidth());
            else
                width = qMax(width, item->sizeHint().width());
        }
        const QMargins margins = column_->contentsMargins();
        width += margins.left() + margins.right();
        return QSize(width, hasHeightForWidth() ? heightForWidth(width) : QWidget::sizeHint().height());
    }

private:
    QVBoxLayout *column_ = nullptr;
};

// The row under construction, as seen by a NativeChatMessageRenderer.
class RowCanvas final : public NativeChatMessageCanvas {
public:
    explicit RowCanvas(ChatMessageRow *row) : row_(row) { }
    void     add(Part part, QWidget *widget) { parts_.insert(part, widget); }
    QWidget *row() const override { return row_; }
    QWidget *take(Part part) override
    {
        QWidget *widget = parts_.value(part, nullptr);
        if (widget)
            taken_.insert(part);
        return widget;
    }
    bool wasTaken(Part part) const { return taken_.contains(part); }
    void setActionAnchor(QWidget *anchor) override { row_->actionAnchor = anchor; }
    void setBodyTextColor(const QColor &color) override { row_->bodyTextColor = color; }
    // Parts left out of the renderer's layout stay hidden children of the
    // row, also when Psi would otherwise show them (the selection check box).
    void hideUntaken()
    {
        for (auto it = parts_.cbegin(); it != parts_.cend(); ++it)
            if (!taken_.contains(it.key())) {
                it.value()->setProperty("_psiMamUnplaced", true);
                it.value()->hide();
            }
    }

private:
    ChatMessageRow                *row_;
    QHash<int, QWidget *>          parts_;
    QSet<int>                      taken_;
};

}

void MamChatWidget::scrollToIndex(int index, Mattermost::LongListWidget::Alignment alignment)
{
    ++archiveIntentSerial_;
    failedPayloadKeys_.clear();
    followingInitialTail_ = false;
    rangeDemandAllowed_   = true;
    Mattermost::LongListWidget::scrollToIndex(index, alignment);
}

QString MamChatWidget::searchablePlainText(const Row &row)
{
    // Virtualized rows have no QTextDocument. Reuse recently parsed text,
    // but never retain a second unbounded copy of the entire history.
    if (const auto *cached = searchPlainTextCache_.object(row.key))
        return *cached;
    const QString plain = plainMessage(row);
    const qint64 cost = SearchCacheEntryCharge + qint64(plain.size()) * sizeof(QChar);
    if (cost <= SearchCacheBudget)
        searchPlainTextCache_.insert(row.key, new QString(plain), int(cost));
    return plain;
}

bool MamChatWidget::findText(const QString &text, bool backward, bool caseSensitive, bool restart,
                             bool fromEdge, bool wrap)
{
    if (text.isEmpty()) {
        clearTextSearch();
        return true;
    }

    const bool continuing = !restart && searchText_ == text && searchCaseSensitive_ == caseSensitive;
    const int  oldIndex   = indexOfKey(searchKey_);
    const int  resume     = continuing ? oldIndex : -1;
    if (!continuing) {
        searchKey_.clear();
        searchMatchStart_ = -1;
        searchMatchEnd_   = -1;
        searchOrdinal_    = 0;
        if (oldIndex >= 0)
            updateTextSearchHighlight(oldIndex, rowWidget(oldIndex));
    }
    searchText_          = text;
    searchCaseSensitive_ = caseSensitive;
    if (items_.isEmpty())
        return false;

    const int count = items_.size();
    const auto visible = knownVisibleRange();
    const int initial  = resume >= 0 ? resume
        : fromEdge ? (backward ? count - 1 : 0)
        : visible.isValid() ? qBound(0, backward ? visible.last : visible.first, count - 1)
                            : (backward ? count - 1 : 0);
    auto scan = std::make_shared<PayloadSearch>();
    scan->text = text;
    scan->backward = backward;
    scan->caseSensitive = caseSensitive;
    scan->resume = resume;
    scan->serial = ++payloadSearchSerial_;
    const int attempts = wrap ? count + (resume >= 0 ? 1 : 0) : (backward ? initial + 1 : count - initial);
    scan->keys.reserve(attempts);
    for (int step = 0; step < attempts; ++step) {
        const int index = (initial + count - (backward ? step % count : 0) + (backward ? 0 : step % count)) % count;
        scan->keys.append(items_.at(index).key);
    }
    if (payloadSearchInFlight_) {
        deferredPayloadSearch_ = scan;
        return true;
    }
    return continuePayloadSearch(scan);
}

bool MamChatWidget::continuePayloadSearch(const std::shared_ptr<PayloadSearch> &scan)
{
    if (scan->serial != payloadSearchSerial_)
        return false;
    const auto sensitivity = scan->caseSensitive ? Qt::CaseSensitive : Qt::CaseInsensitive;
    while (scan->step < scan->keys.size()) {
        const int index = indexOfKey(scan->keys.at(scan->step));
        if (index < 0) { ++scan->step; continue; }
        if (items_.at(index).payloadEvicted) {
            QStringList batch;
            for (int i = scan->step; i < scan->keys.size() && batch.size() < 40; ++i) {
                const int at = indexOfKey(scan->keys.at(i));
                if (at >= 0 && items_.at(at).payloadEvicted && !batch.contains(scan->keys.at(i)))
                    batch.append(scan->keys.at(i));
                if (i - scan->step >= 39)
                    break;
            }
            payloadSearchInFlight_ = true;
            restorePayloadBatch(batch, [this, scan](bool ok) {
                payloadSearchInFlight_ = false;
                if (scan->serial != payloadSearchSerial_) {
                    auto deferred = std::exchange(deferredPayloadSearch_, {});
                    if (deferred)
                        continuePayloadSearch(deferred);
                    return;
                }
                if (!ok) {
                    emit historyPayloadUnavailable();
                    emit textSearchCompleted(false);
                    return;
                }
                const bool found = continuePayloadSearch(scan);
                // A new pending batch returns true; only terminal results
                // are emitted by the scan itself.
                Q_UNUSED(found);
                schedulePayloadTrim();
            });
            return true;
        }
        const QString plain = searchablePlainText(items_.at(index));
        int matchStart = -1;
        if (scan->resume >= 0 && scan->step == 0) {
            if (scan->backward) {
                if (searchMatchStart_ > 0)
                    matchStart = plain.lastIndexOf(scan->text, searchMatchStart_ - 1, sensitivity);
            } else if (searchMatchEnd_ <= plain.size()) {
                matchStart = plain.indexOf(scan->text, searchMatchEnd_, sensitivity);
            }
        } else {
            matchStart = scan->backward ? plain.lastIndexOf(scan->text, -1, sensitivity)
                                        : plain.indexOf(scan->text, 0, sensitivity);
        }
        ++scan->step;
        if (matchStart < 0)
            continue;
        int ordinal = 0;
        for (int at = plain.indexOf(scan->text, 0, sensitivity); at >= 0 && at < matchStart;
             at = plain.indexOf(scan->text, at + scan->text.size(), sensitivity))
            ++ordinal;
        const int previousIndex = indexOfKey(searchKey_);
        searchKey_ = items_.at(index).key;
        searchMatchStart_ = matchStart;
        searchMatchEnd_ = matchStart + scan->text.size();
        searchOrdinal_ = ordinal;
        if (previousIndex >= 0 && previousIndex != index)
            updateTextSearchHighlight(previousIndex, rowWidget(previousIndex));
        Mattermost::LongListWidget::scrollToIndex(historySource_.logicalIndex(index), Alignment::Center);
        updateTextSearchHighlight(index, rowWidget(index));
        emit textSearchCompleted(true);
        schedulePayloadTrim();
        return true;
    }
    emit textSearchCompleted(false);
    schedulePayloadTrim();
    return false;
}

void MamChatWidget::clearTextSearch()
{
    const int previousIndex = indexOfKey(searchKey_);
    ++payloadSearchSerial_;
    deferredPayloadSearch_.reset();
    searchKey_.clear();
    searchText_.clear();
    searchMatchStart_ = -1;
    searchMatchEnd_ = -1;
    searchOrdinal_ = 0;
    if (previousIndex >= 0)
        updateTextSearchHighlight(previousIndex, rowWidget(previousIndex));
    schedulePayloadTrim();
}

int MamChatWidget::currentSearchIndex() const
{
    return indexOfKey(searchKey_);
}

std::optional<MessageView> MamChatWidget::focusedHistoryMessage() const
{
    if (selectedKeys_.size() == 1) {
        const int index = indexOfKey(*selectedKeys_.cbegin());
        if (index >= 0 && !items_.at(index).payloadEvicted)
            return items_.at(index).message;
    }
    const int index = currentSearchIndex();
    if (index >= 0 && !items_.at(index).payloadEvicted)
        return items_.at(index).message;
    return std::nullopt;
}

bool MamChatWidget::scrollToArchiveMessage(const QString &uid)
{
    for (int i = 0; i < items_.size(); ++i) {
        if (items_.at(i).message.archiveId() == uid && !uid.isEmpty()) {
            scrollToIndex(historySource_.logicalIndex(i), Alignment::Center);
            return true;
        }
    }
    return false;
}

void MamChatWidget::updateTextSearchHighlight(int index, QWidget *row)
{
    if (!row)
        return;
    auto *body = row->findChild<ChatMessageText *>(QStringLiteral("mamBody"));
    if (!body)
        return;
    QList<QTextEdit::ExtraSelection> selections;
    if (index >= 0 && index < items_.size() && items_.at(index).key == searchKey_ && !searchText_.isEmpty()) {
        QTextDocument::FindFlags flags;
        if (searchCaseSensitive_)
            flags |= QTextDocument::FindCaseSensitively;
        QTextCursor match = body->document()->find(searchText_, 0, flags);
        for (int i = 0; i < searchOrdinal_ && !match.isNull(); ++i)
            match = body->document()->find(searchText_, match.selectionEnd(), flags);
        if (!match.isNull()) {
            QTextEdit::ExtraSelection selection;
            selection.cursor = match;
            selection.format.setBackground(palette().color(QPalette::Highlight));
            selection.format.setForeground(palette().color(QPalette::HighlightedText));
            selections.append(selection);
        }
    }
    const auto edge = textEdges_.constFind(row->property("_psiMamRowKey").toString());
    if (edge != textEdges_.cend() && edge->end < body->document()->characterCount()
        && index >= 0 && index < items_.size() && edge->revision == items_.at(index).payloadRevision) {
        QTextEdit::ExtraSelection part;
        part.cursor = QTextCursor(body->document());
        part.cursor.setPosition(edge->start);
        part.cursor.setPosition(edge->end, QTextCursor::KeepAnchor);
        part.format.setBackground(palette().color(QPalette::Highlight));
        part.format.setForeground(palette().color(QPalette::HighlightedText));
        selections.append(part);
    }
    body->setExtraSelections(selections);
}

bool MamChatWidget::sameSender(const MessageView &a, const MessageView &b) const
{
    return a.isLocal() == b.isLocal()
        && (!groupChat_ || (a.nick() == b.nick() && MucMessageAuthor::same(a.mucAuthor(), b.mucAuthor())));
}

namespace {
QByteArray forwardFileIdentity(const MessageView &message)
{
    const auto file = message.forwardFiles();
    if (!file)
        return {};
    QByteArray bytes;
    QDataStream out(&bytes, QIODevice::WriteOnly);
    out << file->caption;
    for (const auto &item : file->items)
        out << item.sha256 << item.sha1 << item.size << item.name << item.mime;
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
}

bool sameForward(const MessageView &a, const MessageView &b)
{
    if (a.stylingDisabled() != b.stylingDisabled() || a.forwardStyles() != b.forwardStyles()
        || forwardFileIdentity(a) != forwardFileIdentity(b))
        return false;
    const auto &left = a.forwardedQuote();
    const auto &right = b.forwardedQuote();
    if (!left.contentFingerprint.isEmpty() || !right.contentFingerprint.isEmpty())
        return left.contentFingerprint == right.contentFingerprint
            && a.forwardSource().isEmpty() == b.forwardSource().isEmpty();
    return left.author == right.author && left.text == right.text && left.timestamp == right.timestamp
        && a.forwardSource().isNull() == b.forwardSource().isNull() && a.forwardSource() == b.forwardSource();
}

quint64 historyTextHash(const MessageView &message)
{
    auto text = message.text();
    if (message.forwardFiles())
        text += QLatin1Char(0) + QString::fromLatin1(forwardFileIdentity(message).toHex());
    if (message.stylingDisabled())
        text += QLatin1Char('\1');
    if (!message.forwardStyles().isEmpty())
        text += QLatin1Char('\0') + QString::fromLatin1(message.forwardStyles().toHex());
    const auto &quote = message.forwardedQuote();
    if (!quote.contentFingerprint.isEmpty()) {
        text += QLatin1Char('\0') + QString::fromLatin1(quote.contentFingerprint.toHex());
        if (message.forwardSource().isEmpty())
            text += QLatin1Char('\0');
    } else if (!message.forwardSource().isNull()) {
        text += QLatin1Char('\0') + message.forwardSource();
    }
    if (quote.isValid() && quote.contentFingerprint.isEmpty())
        text += QLatin1Char('\0') + quote.author + QLatin1Char('\0') + quote.timestamp.toString(Qt::ISODateWithMs)
            + QLatin1Char('\0') + quote.text;
    const auto bytes = QByteArray::fromRawData(reinterpret_cast<const char *>(text.utf16()),
                                              text.size() * sizeof(QChar));
    const auto hash = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
    quint64 value;
    std::memcpy(&value, hash.constData(), sizeof(value));
    return value;
}
}

bool MamChatWidget::canMergeDelivery(const Row &row, const MessageView &incoming) const
{
    const auto &previous = row.message;
    if (sameSender(previous, incoming))
        return true;
    // We can still deduplicate a delivery received before room discovery.
    if (!groupChat_ || previous.isLocal() != incoming.isLocal() || previous.nick() != incoming.nick()
        || (!previous.mucAuthor().isEmpty() && !incoming.mucAuthor().isEmpty()))
        return false;
    const bool sameRecord = previous.historyId() > 0 && previous.historyId() == incoming.historyId();
    const bool sameArchive = !previous.archiveId().isEmpty() && previous.archiveId() == incoming.archiveId();
    const bool sameRoomId = !previous.roomStanzaId().isEmpty() && previous.roomStanzaId() == incoming.roomStanzaId();
    // A verified SQL root can already project the newest revision instead
    // of the original body. Only the stored flag proves the link here.
    if ((sameRecord || sameArchive) && incoming.historyId() > 0 && !incoming.mucAuthor().isEmpty()
        && incoming.messageState().testFlag(MessageState::Edited))
        return true;
    if (previous.messageId() != incoming.messageId() || previous.replaceId() != incoming.replaceId())
        return false;
    if (!sameRecord && !sameArchive && !sameRoomId && previous.mucAuthor() != incoming.mucAuthor()) {
        // A delayed replay from a legacy room can carry the client ID
        // without the original visit. Require a saved or live counterpart
        // and allow a few seconds for receipt time vs. server delay stamps.
        // This is display deduplication only, never revision authorization.
        const auto &replay = previous.mucAuthor().isEmpty() ? previous : incoming;
        if (!replay.isSpooled() || incoming.messageId().isEmpty()
            || (previous.isSpooled() && incoming.isSpooled() && previous.historyId() <= 0 && incoming.historyId() <= 0)
            || !incoming.replaceId().isEmpty() || previous.isEdited() || incoming.isEdited()
            || !previous.roomStanzaId().isEmpty() || !incoming.roomStanzaId().isEmpty()
            || !previous.archiveId().isEmpty() || !incoming.archiveId().isEmpty()
            || incoming.userId().isEmpty() || previous.userId() != incoming.userId()
            || !previous.dateTime().isValid() || !incoming.dateTime().isValid()
            || qAbs(previous.dateTime().msecsTo(incoming.dateTime())) > 5000)
            return false;
    }
    if (!previous.archiveId().isEmpty() && !incoming.archiveId().isEmpty() && !sameArchive)
        return false;
    return row.payloadEvicted ? historyTextHash(incoming) == row.evictedTextHash
                              : incoming.formattedText() == previous.formattedText() && sameForward(incoming, previous);
}

int MamChatWidget::findRelatedMessage(const MessageView &incoming, bool allowHistory) const
{
    if (incoming.type() != MessageView::Message)
        return -1;
    int found = -1;
    if (allowHistory && incoming.historyId() > 0) {
        // Local page ingestion is bounded. The live path only uses exact
        // candidate IDs and does not scan all earlier rows.
        for (int i = items_.size() - 1; i >= 0; --i) {
            const auto &previous = items_.at(i).message;
            if (previous.historyId() == incoming.historyId() && canMergeDelivery(items_.at(i), incoming)) {
                found = i;
                break;
            }
        }
    }
    if (!incoming.archiveId().isEmpty()) {
        const int at = indexOfKey(QStringLiteral("mam:") + incoming.archiveId());
        if (at >= 0 && canMergeDelivery(items_.at(at), incoming))
            found = qMax(found, at);
    }
    // An EDB delivery can already have a room-issued stanza ID before it
    // has a MAM mapping. Match that ID in either arrival order, separately
    // from the untrusted client IDs in the same index. Never use it to
    // authorize a correction or retraction.
    if (groupChat_ && !incoming.roomStanzaId().isEmpty()) {
        const auto matches = messageIdRows_.equal_range(incoming.roomStanzaId());
        for (auto it = matches.first; it != matches.second; ++it) {
            const auto &row = items_.at(*it);
            if (*it > found && row.message.roomStanzaId() == incoming.roomStanzaId()
                && row.message.messageId() == incoming.messageId() && row.message.replaceId() == incoming.replaceId()
                && canMergeDelivery(row, incoming))
                found = *it;
        }
    }
    const auto correction = messageIdRows_.equal_range(incoming.replaceId());
    for (auto it = correction.first; it != correction.second; ++it) {
        const auto &row = items_.at(*it);
        if (*it > found && row.hasStanzaId(incoming.replaceId()) && sameSender(row.message, incoming))
            found = *it;
    }
    const auto matchingId = messageIdRows_.equal_range(incoming.messageId());
    for (auto it = matchingId.first; it != matchingId.second; ++it) {
        const auto &row = items_.at(*it);
        const auto &previous = row.message;
        if (*it <= found || !row.hasStanzaId(incoming.messageId()) || !canMergeDelivery(row, incoming))
            continue;
        if (incoming.messageId() != previous.messageId()) {
            found = *it; // Already known as another revision of this row.
            continue;
        }
        if (groupChat_ && !previous.roomStanzaId().isEmpty() && !incoming.roomStanzaId().isEmpty()
            && previous.roomStanzaId() != incoming.roomStanzaId())
            continue; // Distinct room deliveries can reuse the same client ID.
        const auto &time = incoming.dateTime();
        const auto &oldTime = previous.dateTime();
        if (!time.isValid() || !oldTime.isValid() || qAbs(oldTime.secsTo(time)) > 300)
            continue;
        if (row.payloadEvicted ? historyTextHash(incoming) == row.evictedTextHash
                               : incoming.formattedText() == previous.formattedText() && sameForward(incoming, previous))
            found = *it;
    }
    return found;
}

MamChatWidget::Row MamChatWidget::newRow(const QString &key, const MessageView &message)
{
    Row row { key, message, {} };
    if (message.type() == MessageView::Message) {
        row.payloadRevision = ++payloadRevisionSerial_;
        // An unmatched MUC correction is a separate message. Keep its reference
        // for an older page, but show an edit only after a merge or a DB flag.
        if (groupChat_ && !message.replaceId().isEmpty())
            row.message.setEdited(false);
    }
    return row;
}

quint64 MamChatWidget::mergeMessage(int index, const MessageView &incoming, const QString &sourceKey)
{
    Row       &row      = items_[index];
    const auto previous = row.message;
    const bool repeated = groupChat_ && previous.messageId() == incoming.messageId()
        && previous.replaceId() == incoming.replaceId();
    const bool edited = previous.isEdited()
        || (!repeated && (incoming.isEdited() || !previous.replaceId().isEmpty() || !incoming.replaceId().isEmpty()));
    const auto messageState = previous.messageState() | incoming.messageState();
    // An archive fetch after a live edit must not overwrite the latest
    // revision with the old text or the raw JID nick from history.
    const bool projectionChanged = !sourceKey.isEmpty() && incoming.messageId() == previous.messageId()
        && incoming.revisionTime() == previous.revisionTime()
        && (row.payloadEvicted ? historyTextHash(incoming) != row.evictedTextHash
            : incoming.formattedText() != previous.formattedText() || !sameForward(incoming, previous)
                || incoming.formattedUserText() != previous.formattedUserText()
                || (incoming.reply().isValid() && (incoming.reply().id != previous.reply().id
                                                   || incoming.reply().to != previous.reply().to)));
    const bool newer = projectionChanged
        || (incoming.revisionTime().isValid()
            && (!previous.revisionTime().isValid() || incoming.revisionTime() > previous.revisionTime()
                || (incoming.messageId() != previous.messageId() && incoming.replaceId() == previous.messageId())));
    // Reaction/retraction targets name the original message. A live MUC row
    // may lack the room-assigned stanza-id that its archived copy carries, so
    // learn a missing target from any revision without replacing a known one.
    const QString reactionId   = !previous.reactionTargetId().isEmpty() ? previous.reactionTargetId()
                                                                        : incoming.reactionTargetId();
    const QString retractionId = !previous.retractionTargetId().isEmpty() ? previous.retractionTargetId()
                                                                          : incoming.retractionTargetId();
    const QString roomStanzaId = !previous.roomStanzaId().isEmpty() ? previous.roomStanzaId() : incoming.roomStanzaId();
    const QString mucAuthor = previous.mucAuthor().isEmpty() ? incoming.mucAuthor() : previous.mucAuthor();
    const QString mdsId = !previous.displayedSyncId().isEmpty() ? previous.displayedSyncId() : incoming.displayedSyncId();

    quint64 installedRevision = 0;
    bool refresh = false;
    if (newer) {
        MessageView updated = incoming;
        // Preserve the actual revision timestamp before restoring the
        // original row's chronological position.
        updated.setRevisionTime(incoming.revisionTime());
        updated.setRoomStanzaId(roomStanzaId);
        updated.setMucAuthor(mucAuthor);
        updated.setDisplayedSyncId(mdsId);
        updated.setDateTime(previous.dateTime()); // Editing never moves the original row.
        updated.setReactionTargetId(reactionId);
        updated.setRetractionTargetId(retractionId);
        // Keep a known encryption state (e.g. the live copy) over an unknown one.
        if (!updated.isSecurityKnown() && previous.isSecurityKnown())
            updated.setEncrypted(previous.isEncrypted(), previous.encryptionProtocol());
        updated.setEdited(edited);
        updated.setMessageState(messageState);
        if (!updated.reply().isValid() && previous.reply().isValid()) {
            updated.setReply(previous.reply());
            updated.preserveHistoryPayload(); // The committed edit cannot recreate this inherited fallback.
        }
        if (!groupChat_ && !previous.nick().isEmpty())
            updated.setNick(previous.nick());
        if (updated.archiveId().isEmpty())
            updated.setArchiveId(previous.archiveId());
        if (updated.historyId() <= 0)
            updated.setHistoryId(previous.historyId());
        sendRetries_.remove(row.payloadRevision);
        row.replaceMessage(updated);
        installedRevision = row.payloadRevision = ++payloadRevisionSerial_;
        row.committedRevisionId = sourceKey.isEmpty() ? 0 : incoming.revisionEventId();
        row.payloadEvicted = false;
        searchPlainTextCache_.remove(row.key);
        refresh = true;
    } else if (messageState != previous.messageState() || (edited && !previous.isEdited()) || reactionId != previous.reactionTargetId()
               || retractionId != previous.retractionTargetId() || roomStanzaId != previous.roomStanzaId()
               || mdsId != previous.displayedSyncId() || mucAuthor != previous.mucAuthor()
               || (!previous.isSecurityKnown() && incoming.isSecurityKnown())) {
        if (!previous.isSecurityKnown() && incoming.isSecurityKnown())
            row.message.setEncrypted(incoming.isEncrypted(), incoming.encryptionProtocol());
        row.message.setEdited(edited);
        row.message.setMessageState(messageState);
        row.message.setReactionTargetId(reactionId);
        row.message.setRetractionTargetId(retractionId);
        row.message.setRoomStanzaId(roomStanzaId);
        row.message.setMucAuthor(mucAuthor);
        row.message.setDisplayedSyncId(mdsId);
        searchPlainTextCache_.remove(row.key);
        refresh = true;
    }

    row.addStanzaId(incoming.messageId());
    row.addStanzaId(incoming.replaceId());
    row.addDisplayedId(incoming.displayedSyncId());
    indexHistoryRow(index);
    trackResidentPayload(row);
    // Multiple MAM archive UIDs (one per edit) and any local EDB key belong
    // to this one row; never replace its stable selection/scroll anchor key.
    if (!sourceKey.isEmpty() && sourceKey != row.key) {
        sourceAliases_.insert(sourceKey, row.key);
    }
    if (refresh)
        replaceRow(index);
    if (newer)
        refreshReplyPreviews(true);
    unreadCountsDirty_ = true;
    refreshUnreadEdgeBadge();
    return installedRevision;
}

void MamChatWidget::coalesceRevisionRows()
{
    // Connecting an earlier EDB original and a live correction may require
    // merging two rows when intermediate edits arrive out of order. Index
    // stanza IDs once instead of comparing every row against every other row
    // on a long history (linear in rows and revision IDs).
    QHash<QString, int> seen;
    for (int i = 0; i < items_.size();) {
        const Row &candidate = items_.at(i);
        if (candidate.message.type() != MessageView::Message
            || (groupChat_ && candidate.message.mucAuthor().isEmpty())) {
            ++i;
            continue;
        }
        const QString sender = (candidate.message.isLocal() ? QStringLiteral("local:") : QStringLiteral("remote:"))
            + (groupChat_ ? candidate.message.nick() + QLatin1Char('\x1f') + candidate.message.mucAuthor() : QString());
        const auto identityKey = [&sender](const QString &id) { return sender + QLatin1Char('\x1f') + id; };

        int keeper = -1;
        candidate.forEachStanzaId([&](const QString &id) {
            const int prior = seen.value(identityKey(id), -1);
            if (keeper >= 0 || prior < 0 || prior >= i)
                return;
            const auto &previous = items_.at(prior).message;
            // Both deliveries may have arrived before disco. Neither has
            // an edit marker until MAM independently verifies both authors.
            const bool linked = groupChat_ && ((id == previous.messageId() && id == candidate.message.replaceId())
                || (id == previous.replaceId() && id == candidate.message.messageId()));
            if ((linked || previous.isEdited() || candidate.message.isEdited()) && sameSender(previous, candidate.message))
                keeper = prior;
        });

        if (keeper < 0) {
            candidate.forEachStanzaId([&](const QString &id) { seen.insert(identityKey(id), i); });
            ++i;
            continue;
        }

        const QString survivingKey   = items_.at(keeper).key;
        const QString removedKey     = candidate.key;
        Row           merged         = items_.at(keeper);
        const auto    messageState   = merged.message.messageState() | candidate.message.messageState();
        const auto    originalTime   = merged.message.dateTime();
        const auto    originalTarget = !merged.message.reactionTargetId().isEmpty()
               ? merged.message.reactionTargetId()
               : candidate.message.reactionTargetId();
        const auto    retractTarget  = !merged.message.retractionTargetId().isEmpty()
             ? merged.message.retractionTargetId()
             : candidate.message.retractionTargetId();
        const QString roomStanzaId = !merged.message.roomStanzaId().isEmpty()
            ? merged.message.roomStanzaId() : candidate.message.roomStanzaId();
        const QString mdsId = !merged.message.displayedSyncId().isEmpty()
            ? merged.message.displayedSyncId() : candidate.message.displayedSyncId();

        if (candidate.message.revisionTime().isValid()
            && (!merged.message.revisionTime().isValid()
                || candidate.message.revisionTime() > merged.message.revisionTime()
                || (groupChat_ && !candidate.message.replaceId().isEmpty()
                    && candidate.message.replaceId() == merged.message.messageId()))) {
            const auto originalId = merged.message.historyId();
            merged.replaceMessage(candidate.message);
            if (merged.message.historyId() <= 0)
                merged.message.setHistoryId(originalId);
            merged.payloadRevision = candidate.payloadRevision;
            merged.committedRevisionId = candidate.committedRevisionId;
            merged.payloadEvicted = candidate.payloadEvicted;
            merged.evictedTextHash = candidate.evictedTextHash;
        }
        merged.message.setRevisionTime(merged.message.revisionTime());
        if (originalTime.isValid())
            merged.message.setDateTime(originalTime);
        merged.message.setRoomStanzaId(roomStanzaId);
        merged.message.setDisplayedSyncId(mdsId);
        merged.message.setReactionTargetId(originalTarget);
        merged.message.setRetractionTargetId(retractTarget);
        merged.message.setEdited();
        merged.message.setMessageState(messageState);
        if (candidate.archiveRank >= 0 && (merged.archiveRank < 0 || candidate.archiveRank < merged.archiveRank))
            merged.setArchiveRank(candidate.archiveRank, candidate.archiveCursor());
        if (candidate.archiveSampled && !merged.archiveSampled) {
            merged.archiveSampled = true;
            ++historySource_.sampledMessageCount_;
        }
        candidate.forEachStanzaId([&](const QString &id) { merged.addStanzaId(id); });
        candidate.forEachDisplayedId([&](const QString &id) { merged.addDisplayedId(id); });
        if (merged.payloadRevision != items_.at(keeper).payloadRevision)
            sendRetries_.remove(items_.at(keeper).payloadRevision);
        items_[keeper] = merged;
        trimmablePayloads_.remove(removedKey);
        trackResidentPayload(merged);
        searchPlainTextCache_.remove(survivingKey);
        searchPlainTextCache_.remove(removedKey);

        for (auto it = sourceAliases_.begin(); it != sourceAliases_.end(); ++it)
            if (it.value() == removedKey)
                it.value() = survivingKey;
        sourceAliases_.insert(removedKey, survivingKey);
        if (selectedKeys_.remove(removedKey))
            selectedKeys_.insert(survivingKey);
        if (selectionAnchorKey_ == removedKey)
            selectionAnchorKey_ = survivingKey;
        if (pressedKey_ == removedKey)
            pressedKey_ = survivingKey;
        if (unreadBoundaryKey_ == removedKey)
            unreadBoundaryKey_ = survivingKey;
        if (unreadReadProgressKey_ == removedKey)
            unreadReadProgressKey_ = survivingKey;
        if (displayedSyncKey_ == removedKey)
            displayedSyncKey_ = survivingKey;

        // These indices are all before i; removing i never invalidates them.
        merged.forEachStanzaId([&](const QString &id) { seen.insert(identityKey(id), keeper); });
        if (merged.payloadRevision == candidate.payloadRevision)
            items_[i].payloadRevision = 0; // Ownership moved to the surviving row.
        removeHistoryRows(i, 1);
        replaceRow(keeper);
        // Re-check the same index: it now contains the next logical row.
    }
    unreadCountsDirty_ = true;
    refreshUnreadEdgeBadge();
}

QString MamChatWidget::reactionTarget(const MessageView &view) const
{
    return !view.reactionTargetId().isEmpty() ? view.reactionTargetId() : groupChat_ ? QString() : view.messageId();
}

namespace {
// Rooms on servers without XEP-0359 stanza-ids (e.g. old ejabberd without MAM)
// give no XEP-0444 reaction target. As a deliberate, bounded deviation we let
// reactions address message@id, but only within the last few messages, where
// both sides can disambiguate it the same way. Such rows store their reactions
// under a local key, never sent on the wire.
const QString LegacyReactionPrefix = QStringLiteral("legacy-row:");
constexpr int LegacyReactionWindow = 10;
}

QString MamChatWidget::reactionKey(const Row &row) const
{
    const QString target = reactionTarget(row.message);
    if (!target.isEmpty() || !groupChat_ || row.message.type() != MessageView::Message
        || row.message.messageId().isEmpty())
        return target;
    return LegacyReactionPrefix + row.key;
}

int MamChatWidget::legacyReactionTarget(const QString &messageId, const QDateTime &before) const
{
    if (!groupChat_ || messageId.isEmpty())
        return -1;
    // Walk back from the newest message. The first message@id match wins, so
    // a reused id further up can never be addressed by mistake. Messages newer
    // than the reaction itself (e.g. when history is replayed) do not count.
    int seen = 0;
    for (int i = items_.size() - 1; i >= 0 && seen < LegacyReactionWindow; --i) {
        const auto &message = items_.at(i).message;
        if (message.type() != MessageView::Message)
            continue;
        if (before.isValid() && message.dateTime().isValid() && message.dateTime() > before)
            continue;
        ++seen;
        if (message.messageId() == messageId)
            return reactionTarget(message).isEmpty() ? i : -1;
    }
    return -1;
}

bool MamChatWidget::canSendLegacyReaction(int index) const
{
    if (!groupChat_ || index < 0 || index >= items_.size())
        return false;
    const auto &message = items_.at(index).message;
    if (message.type() != MessageView::Message || !reactionTarget(message).isEmpty())
        return false;
    // Only when receivers walking back from their newest message will find
    // this very row first: within the window, and no newer message reuses its id.
    return legacyReactionTarget(message.messageId(), {}) == index;
}

QString MamChatWidget::retractionTarget(const MessageView &view) const
{
    // XEP-0424: a direct chat retracts message@id, which may differ from the
    // origin-id used by reactions. A MUC uses the room-assigned stanza-id.
    if (!view.retractionTargetId().isEmpty())
        return view.retractionTargetId();
    return groupChat_ ? QString() : view.messageId();
}

bool MamChatWidget::isRetracted(const Row &row) const
{
    if (row.message.messageState().testFlag(MessageState::Retracted)
        || (groupChat_ && !row.message.roomStanzaId().isEmpty()
            && moderatedRetractions_.contains(row.message.roomStanzaId())))
        return true;
    // Also accept the reaction target: earlier XEP-0424 revisions and some
    // clients address retractions by origin-id.
    auto events = retractions_.value(retractionTarget(row.message));
    if (reactionTarget(row.message) != retractionTarget(row.message))
        events.append(retractions_.value(reactionTarget(row.message)));
    row.forEachStanzaId([&](const QString &id) { events.append(retractions_.value(id)); });
    for (const auto &event : events) {
        if (event.local != row.message.isLocal())
            continue;
        if (groupChat_ && event.nick != row.message.nick())
            continue;
        if (!groupChat_ || (!event.sender.isEmpty() && event.sender == row.message.userId()
                            && MucMessageAuthor::same(event.mucAuthor, row.message.mucAuthor())))
            return true;
        // Locally requested retractions have already been tied to their row.
        if (event.local && event.sender.isEmpty() && event.mucAuthor == row.message.mucAuthor())
            return true;
    }
    return false;
}

int MamChatWidget::displayedTargetIndex() const
{
    return lastDisplayedRowKey_.isEmpty() ? -1 : indexOfKey(lastDisplayedRowKey_);
}

void MamChatWidget::resolveDisplayedMarkers()
{
    for (auto it = unresolvedSentDisplayedIds_.begin(); it != unresolvedSentDisplayedIds_.end();) {
        int target = -1;
        for (int i = 0; i < items_.size(); ++i) {
            const auto &message = items_.at(i).message;
            if (message.type() == MessageView::Message && !message.isLocal() && items_.at(i).hasStanzaId(*it)) {
                if (target >= 0) {
                    target = -1; // An ambiguous peer ID is not a read position.
                    break;
                }
                target = i;
            }
        }
        if (target < 0) {
            ++it;
            continue;
        }
        rememberDisplayedIncoming(target);
        it = unresolvedSentDisplayedIds_.erase(it);
    }
    if (unresolvedDisplayedIds_.isEmpty())
        return;

    int highest = displayedTargetIndex();
    int changed = -1;
    for (auto it = unresolvedDisplayedIds_.begin(); it != unresolvedDisplayedIds_.end();) {
        int target = -1;
        for (int i = 0; i < items_.size(); ++i) {
            if (items_.at(i).message.isLocal() && items_.at(i).hasStanzaId(*it)) {
                target = i;
                break;
            }
        }
        if (target < 0) {
            ++it;
            continue;
        }
        if (target > highest) {
            highest = target;
            lastDisplayedRowKey_ = items_.at(target).key;
            changed = highest;
        }
        it = unresolvedDisplayedIds_.erase(it);
    }
    if (changed >= 0) {
        for (const int index : materializedRows()) {
            if (index <= changed && items_.at(index).message.isLocal())
                replaceRow(index);
        }
    }
}

void MamChatWidget::restoreDisplayedIncoming(const QString &id, const QDateTime &time, qint64 historyId)
{
    if (groupChat_ || id.isEmpty())
        return;
    if (time.isValid()
        && (!lastMarkedIncomingTime_.isValid() || time > lastMarkedIncomingTime_
            || (time == lastMarkedIncomingTime_ && historyId > lastMarkedIncomingHistoryId_))) {
        lastMarkedIncomingTime_      = time;
        lastMarkedIncomingHistoryId_ = historyId;
    }
    unresolvedSentDisplayedIds_.insert(id);
    resolveDisplayedMarkers();
}

void MamChatWidget::rememberDisplayedIncoming(int index)
{
    const int previous = lastMarkedIncomingRowKey_.isEmpty() ? -1 : indexOfKey(lastMarkedIncomingRowKey_);
    if (index > previous)
        lastMarkedIncomingRowKey_ = items_.at(index).key;
    const auto &message = items_.at(index).message;
    if (message.dateTime().isValid()
        && (!lastMarkedIncomingTime_.isValid() || message.dateTime() > lastMarkedIncomingTime_
            || (message.dateTime() == lastMarkedIncomingTime_ && message.historyId() > lastMarkedIncomingHistoryId_))) {
        lastMarkedIncomingTime_      = message.dateTime();
        lastMarkedIncomingHistoryId_ = message.historyId();
    }
}

QString MamChatWidget::takeVisibleMarkableIncomingId()
{
    if (historyBrowserMode_ || !isVisible() || window()->isMinimized() || groupChat_)
        return {};
    const auto range = knownVisibleRange();
    if (!range.isValid())
        return {};
    const int previouslyMarked = lastMarkedIncomingRowKey_.isEmpty() ? -1 : indexOfKey(lastMarkedIncomingRowKey_);
    for (int i = range.last; i >= range.first; --i) {
        const auto &message = items_.at(i).message;
        if (message.type() != MessageView::Message || message.isLocal() || !message.isMarkable()
            || message.messageId().isEmpty() || message.messageState().testFlag(MessageState::Displayed))
            continue;
        // Independently loaded pages can insert equal-timestamp rows before
        // the current row. Prefer their durable EDB order when it is known.
        const bool newerHistory = lastMarkedIncomingTime_.isValid() && message.dateTime() == lastMarkedIncomingTime_
            && lastMarkedIncomingHistoryId_ > 0 && message.historyId() > lastMarkedIncomingHistoryId_;
        if (previouslyMarked >= i && !newerHistory)
            continue; // XEP-0333 markers advance only.
        if (unresolvedSentDisplayedIds_.contains(message.messageId())
            || (lastMarkedIncomingTime_.isValid() && message.dateTime().isValid()
                && (message.dateTime() < lastMarkedIncomingTime_
                    || (message.dateTime() == lastMarkedIncomingTime_ && message.historyId() > 0
                        && message.historyId() <= lastMarkedIncomingHistoryId_))))
            continue;
        auto *row = rowWidget(i);
        if (row && row->isVisibleTo(viewport())
            && QRect(row->mapTo(viewport(), QPoint()), row->size()).intersects(viewport()->rect()))
        {
            rememberDisplayedIncoming(i);
            return message.messageId();
        }
    }
    return {};
}

bool MamChatWidget::applyDisplayedSync(const QStringList &ids)
{
    if (historyBrowserMode_ || ids.isEmpty())
        return false;
    const int previous = indexOfKey(displayedSyncKey_);
    int target = -1;
    for (int i = items_.size() - 1; i > previous; --i) {
        const auto &message = items_.at(i).message;
        if (message.type() != MessageView::Message
            || !std::any_of(ids.cbegin(), ids.cend(), [this, i](const QString &id) {
                return items_.at(i).hasDisplayedId(id);
            }))
            continue;
        if (previous < 0 && displayedSyncTime_.isValid() && message.dateTime() <= displayedSyncTime_)
            continue;
        target = i;
        break;
    }
    if (target < 0)
        return false;
    displayedSyncKey_ = items_.at(target).key;
    displayedSyncTime_ = items_.at(target).message.dateTime();
    const int boundary = indexOfKey(unreadBoundaryKey_);
    if (target > boundary) {
        unreadBoundaryAtStart_ = false;
        unreadBoundaryKey_ = displayedSyncKey_;
        if (boundary >= 0 && rowWidget(boundary))
            replaceRow(boundary);
        if (rowWidget(target))
            replaceRow(target);
    }
    if (target > indexOfKey(unreadReadProgressKey_))
        unreadReadProgressKey_ = displayedSyncKey_;
    refreshUnreadEdgeBadge(true);
    return true;
}

QPair<QString, QDateTime> MamChatWidget::displayedSyncPosition() const
{
    const int at = indexOfKey(displayedSyncKey_);
    if (at < 0)
        return {};
    const auto &message = items_.at(at).message;
    return { message.displayedSyncId(), message.dateTime() };
}

int MamChatWidget::unreadIncomingAlertCount() const
{
    const int from = qMax(indexOfKey(unreadBoundaryKey_), indexOfKey(unreadReadProgressKey_)) + 1;
    int count = 0;
    for (int i = from; i < items_.size(); ++i) {
        const auto &message = items_.at(i).message;
        if (message.type() == MessageView::Message && !message.isLocal() && message.isAlert())
            ++count;
    }
    return count;
}

QPair<QString, QDateTime> MamChatWidget::visibleDisplayedSyncPosition(const QDateTime &knownTime) const
{
    if (historyBrowserMode_ || !isVisible() || !window()->isActiveWindow() || window()->isMinimized()
        || historyLoading_)
        return {};
    const auto range = knownVisibleRange();
    if (!range.isValid())
        return {};
    const int previous = indexOfKey(displayedSyncKey_);
    for (int i = range.last; i >= range.first && i > previous; --i) {
        const auto &message = items_.at(i).message;
        if (message.type() != MessageView::Message || message.isLocal() || message.displayedSyncId().isEmpty()
            || (previous < 0 && displayedSyncTime_.isValid() && message.dateTime() <= displayedSyncTime_)
            || (knownTime.isValid() && (message.dateTime() < knownTime
                || (previous < 0 && message.dateTime() == knownTime))))
            continue;
        const auto *row = rowWidget(i);
        if (row && row->isVisibleTo(viewport())
            && QRect(row->mapTo(viewport(), QPoint()), row->size()).intersects(viewport()->rect()))
            return { message.displayedSyncId(), message.dateTime() };
    }
    return {};
}

bool MamChatWidget::applyProtocolEvent(const MessageView &event)
{
    if (event.type() == MessageView::Message && event.isModeratedRetraction()) {
        // A verified MAM tombstone can omit the original occupant's identity.
        applyModeratedRetraction(event.roomStanzaId());
        return false; // Keep its own visible row if the original is not loaded.
    }
    QString target;
    if (event.type() == MessageView::MessageSecurity) {
        // Outgoing encryption outcome; it may arrive before the local row.
        if (event.messageId().isEmpty() || !event.isSecurityKnown())
            return true;
        target = event.messageId();
        security_.insert(target, qMakePair(event.isEncrypted(), event.encryptionProtocol()));
    } else if (event.type() == MessageView::DeliveryReceipt) {
        if (event.isLocal())
            return true;
        target = event.messageId();
        receipts_.insert(target);
    } else if (event.type() == MessageView::DisplayedMarker) {
        if (groupChat_ || event.messageId().isEmpty())
            return true;
        if (event.isLocal()) {
            restoreDisplayedIncoming(event.messageId());
            return true;
        }
        // MAM can deliver a marker before the referenced older page. Do not
        // claim any message was read until its id is actually known. Keep only
        // a small bounded set of unresolved references for later pages.
        if (!unresolvedDisplayedIds_.contains(event.messageId())) {
            unresolvedDisplayedIds_.append(event.messageId());
            if (unresolvedDisplayedIds_.size() > 64)
                unresolvedDisplayedIds_.removeFirst();
        }
        resolveDisplayedMarkers();
        return true;
    } else if (event.type() == MessageView::Reactions) {
        target = event.reactionsId();
        if (groupChat_ && !target.isEmpty()) {
            // Only the
            // room-assigned reaction target counts as a regular match here.
            bool known = false;
            for (const auto &row : items_) {
                if (reactionTarget(row.message) == target) {
                    known = true;
                    break;
                }
            }
            if (!known) {
                const int at = legacyReactionTarget(target, event.dateTime());
                if (at >= 0)
                    target = reactionKey(items_.at(at));
            }
        }
        const QString actor = event.isLocal() ? QStringLiteral("self")
            : groupChat_                      ? event.userId().isEmpty() ? event.nick() : event.userId()
                                              : QStringLiteral("peer");
        auto &actors = reactionEvents_[target];
        const auto saved = actors.constFind(actor);
        if (saved != actors.cend() && (saved->time > event.dateTime()
            || (saved->time == event.dateTime() && !saved->spooled && event.isSpooled())))
            return true;
        actors.insert(actor, { event.reactions(), event.nick(), event.dateTime(), event.isLocal(), event.isSpooled() });
        if (!reactionsEnabled_)
            return true; // Preserve state for re-enabling without rebuilding the row.
    } else if (event.type() == MessageView::MessageRetraction) {
        if (event.isModeratedRetraction()) {
            applyModeratedRetraction(event.retractionId());
            return true;
        }
        target = event.retractionId();
        if (groupChat_ && !(event.isLocal() && event.userId().isEmpty())
            && !MucMessageAuthor::canRetract(event.mucAuthor()))
            return true;
        auto &states = retractions_[target];
        const RetractionState state { event.userId(), event.nick(), event.mucAuthor(), event.isLocal() };
        if (!states.contains(state))
            states.append(state);
    } else
        return false;
    hideMessageActions();
    for (int i = 0; i < items_.size(); ++i) {
        if (reactionKey(items_.at(i)) == target || retractionTarget(items_.at(i).message) == target
            || items_.at(i).hasStanzaId(target)) {
            if (event.type() == MessageView::MessageRetraction)
                searchPlainTextCache_.remove(items_.at(i).key);
            replaceRow(i);
        }
    }
    if (event.type() == MessageView::MessageRetraction)
        refreshReplyPreviews(true);
    return true;
}

void MamChatWidget::toggleReaction(const QString &target, const QString &emoji)
{
    if (!reactionsEnabled_ || historyBrowserMode_ || target.isEmpty() || emoji.isEmpty())
        return;
    QString wireTarget = target;
    if (target.startsWith(LegacyReactionPrefix)) {
        // The row may have left the legacy window since its actions were shown.
        const int at = indexOfKey(target.mid(LegacyReactionPrefix.size()));
        if (!canSendLegacyReaction(at))
            return;
        wireTarget = items_.at(at).message.messageId();
    }
    auto set = reactionEvents_.value(target).value(QStringLiteral("self")).emojis;
    const bool adding = !set.contains(emoji);
    if (adding)
        set.insert(emoji);
    else
        set.remove(emoji);
    MessageView event(MessageView::Reactions);
    event.setLocal(true);
    event.setReactionsId(wireTarget);
    event.setReactions(set);
    emit outgoingReactions(wireTarget, set);
    appendMessage(event);
    if (adding && recordReactionUse_)
        recordReactionUse_(emoji);
}

void MamChatWidget::hideMessageActions()
{
    if (actionHideTimer_)
        actionHideTimer_->stop();
    if (actionsFade_)
        actionsFade_->stop();
    if (quickHideTimer_)
        quickHideTimer_->stop();
    if (quickAnimation_)
        quickAnimation_->stop();
    if (quickReactions_)
        quickReactions_->setMaximumWidth(0);
    if (messageActions_)
        messageActions_->hide();
    actionKey_.clear();
}

void MamChatWidget::showMessageActions(QFrame *row)
{
    if (historyBrowserMode_ || !row || !selectedKeys_.isEmpty() || mousePressed_ || selectingByDrag_)
        return;
    // A synthetic row enter / row replacement must not resurrect the hover
    // toolbar while the pointer is in the overlay navigation exclusion zone.
    auto *atPointer = childAt(mapFromGlobal(QCursor::pos()));
    if (Mattermost::OverlayScrollBarManager::isEdgeNavigationExclusion(atPointer))
        return;
    const int at = indexOfKey(row->property("_psiMamRowKey").toString());
    if (at < 0 || items_.at(at).message.type() != MessageView::Message || isRetracted(items_.at(at)))
        return;
    const auto &message    = items_.at(at).message;
    const bool  canReact   = reactionsEnabled_ && (!reactionTarget(message).isEmpty() || canSendLegacyReaction(at));
    const bool  canRetract = canRetractMessage(items_.at(at));
    if (!canReact && !canRetract)
        return;
    actionHideTimer_->stop();
    const bool sameRow = messageActions_->isVisible() && actionKey_ == items_.at(at).key;
    if (!sameRow) {
        quickHideTimer_->stop();
        quickAnimation_->stop();
        quickReactions_->setMaximumWidth(0);
    }
    actionKey_ = items_.at(at).key;
    chooseReaction_->setVisible(canReact);
    moreActions_->setVisible(canRetract);
    positionMessageActions();
    if (!messageActions_->isVisible()) {
        actionsOpacity_->setOpacity(0.0);
        messageActions_->show();
    }
    messageActions_->raise();
    if (actionsFade_->state() != QAbstractAnimation::Running || actionsFade_->endValue().toReal() < 1.0) {
        actionsFade_->stop();
        actionsFade_->setStartValue(actionsOpacity_->opacity());
        actionsFade_->setEndValue(1.0);
        actionsFade_->start();
    }
}

void MamChatWidget::positionMessageActions()
{
    const int at  = indexOfKey(actionKey_);
    auto     *row = at >= 0 ? rowWidget(at) : nullptr;
    if (!row)
        return;
    // The renderer may anchor the actions to e.g. a bubble instead of the row.
    QWidget *anchor = row;
    if (auto *message = messageRow(row); message && message->actionAnchor && !message->actionAnchor->isHidden())
        anchor = message->actionAnchor;
    messageActions_->adjustSize();
    // Float across the anchor's top edge at its right side, clamped to the view.
    const QPoint topLeft = anchor->mapTo(viewport(), QPoint(0, 0));
    const int    maxX    = qMax(0, viewport()->width() - messageActions_->width() - 4);
    const int    maxY    = qMax(0, viewport()->height() - messageActions_->height());
    messageActions_->move(qBound(0, topLeft.x() + anchor->width() - messageActions_->width() - 8, maxX),
                          qBound(0, topLeft.y() - messageActions_->height() / 2, maxY));
}

void MamChatWidget::setReactionRanking(std::function<QStringList()> names,
                                       std::function<QPixmap(const QString &)> image,
                                       std::function<void(const QString &)> record)
{
    rankedReactionNames_ = std::move(names);
    rankedReactionImage_ = std::move(image);
    recordReactionUse_ = std::move(record);
    refreshQuickReactions();
}

void MamChatWidget::refreshQuickReactions()
{
    const QStringList names = rankedReactionNames_ ? rankedReactionNames_().mid(0, 10)
        : QStringList { QString::fromUtf8("👍"), QString::fromUtf8("🔥"), QString::fromUtf8("❤️") };
    auto *layout = quickReactions_->layout();
    if (names != quickReactionNames_) {
        while (auto *item = layout->takeAt(0)) {
            delete item->widget();
            delete item;
        }
        QFont font = quickReactions_->font();
        EmojiSupport::applyLegacyFamily(font);
        font.setPixelSize(18);
        for (const auto &emoji : names) {
            auto *button = new QPushButton(quickReactions_);
            button->setObjectName(QStringLiteral("mamQuickReaction"));
            button->setFlat(true);
            button->setFixedSize(28, 28);
            button->setCursor(Qt::PointingHandCursor);
            const auto description = EmojiSupport::description(emoji);
            button->setToolTip(description);
            button->setAccessibleName(description);
            button->setFont(font);
            button->setIconSize(QSize(18, 18));
            button->installEventFilter(this);
            layout->addWidget(button);
            connect(button, &QPushButton::clicked, this, [this, emoji] {
                const int at = indexOfKey(actionKey_);
                if (at >= 0)
                    toggleReaction(reactionKey(items_.at(at)), emoji);
                setQuickReactionsExpanded(false);
            });
        }
        quickReactionNames_ = names;
    }
    // The active pack can change without the order changing. Resolve from the
    // shared picker on every expansion, not from a per-chat pack snapshot.
    for (int i = 0; i < names.size(); ++i) {
        auto *button = static_cast<QPushButton *>(layout->itemAt(i)->widget());
        const auto pixmap = rankedReactionImage_ ? rankedReactionImage_(names.at(i)) : QPixmap();
        button->setIcon(pixmap.isNull() ? QIcon() : QIcon(pixmap));
        button->setText(pixmap.isNull() ? names.at(i) : QString());
    }
}

void MamChatWidget::setQuickReactionsExpanded(bool expanded)
{
    if (expanded && (quickReactions_->maximumWidth() == 0 || quickAnimation_->endValue().toInt() == 0))
        refreshQuickReactions();
    quickHideTimer_->stop();
    const int end = expanded ? quickReactions_->layout()->sizeHint().width() : 0;
    if (quickReactions_->maximumWidth() == end)
        return;
    quickAnimation_->stop();
    quickAnimation_->setStartValue(quickReactions_->maximumWidth());
    quickAnimation_->setEndValue(end);
    quickAnimation_->setEasingCurve(expanded ? QEasingCurve::OutCubic : QEasingCurve::InCubic);
    quickAnimation_->start();
}

#ifdef PSI_RC_MUC_RUNTIME_TEST
bool MamChatWidget::rcSeekEvictedMessage(const QString &messageId)
{
    for (int at = 0; at < items_.size(); ++at) {
        const auto &row = items_.at(at);
        if (row.message.messageId() == messageId && row.payloadEvicted) {
            scrollToIndex(historySource_.logicalIndex(at), Alignment::Center);
            return true;
        }
    }
    return false;
}

QString MamChatWidget::rcMemoryStats() const
{
    QStringList stats;
    const auto add = [&stats](const char *name, qint64 value) {
        stats.append(QString::fromLatin1(name) + QLatin1Char('=') + QString::number(value));
    };
    qint64 bodyUnits = 0, userTextUnits = 0, searchUnits = 0, rowIds = 0, displayedIds = 0;
    for (const auto &row : items_) {
        bodyUnits += row.message.text().size() + row.message.forwardedQuote().text.size() + row.message.forwardSource().size()
            + (row.message.forwardStyles().size() + row.message.forwardedQuote().styles.size() + 1) / 2;
        userTextUnits += row.message.userText().size();
        row.forEachStanzaId([&](const QString &) { ++rowIds; });
        row.forEachDisplayedId([&](const QString &) { ++displayedIds; });
    }
    searchUnits = (searchPlainTextCache_.totalCost()
                   - qint64(searchPlainTextCache_.size()) * SearchCacheEntryCharge) / sizeof(QChar);
    add("rows", items_.size());
    add("resident_messages", residentMessageCount());
    qint64 committed = 0, sessionOnly = 0;
    for (const auto &row : items_) {
        committed += row.committedRevisionId > 0;
        sessionOnly += row.message.sessionOnlyHistory();
    }
    add("committed_messages", committed);
    add("session_only_messages", sessionOnly);
    add("row_object_bytes", qint64(items_.size()) * sizeof(Row));
    // UTF-16 content lengths, not a heap-size estimate: Qt can share strings
    // and allocate extra capacity. Do not sum these with the allocator counters.
    add("body_utf16_units", bodyUnits);
    add("user_text_utf16_units", userTextUnits);
    add("search_utf16_units", searchUnits);
    add("row_stanza_ids", rowIds);
    add("row_displayed_ids", displayedIds);
    add("keys", historySource_.indexes_.size());
    add("aliases", sourceAliases_.size());
    add("uid_ranks", historySource_.uidRanks_.size());
    add("rank_uids", historySource_.rankUids_.size());
    add("sampled_rows", historySource_.sampledMessageCount_);
    add("positions", historySource_.positions_.size());
    add("message_id_index", messageIdRows_.size());
    add("payload_pins", payloadPins_.size());
    add("indexes", historySource_.indexes_.size());
    add("windows", historySource_.windows_.size());
    add("search_cache", searchPlainTextCache_.size());
    add("search_cache_cost_bytes", searchPlainTextCache_.totalCost());
    add("height_cache", measuredMessageHeights_.size());
    add("reaction_targets", reactionEvents_.size());
    add("retraction_targets", retractions_.size());
    add("moderated_retractions", moderatedRetractions_.size());
    add("receipts", receipts_.size());
    add("security", security_.size());
    add("unread_prefix", unreadIncomingPrefix_.size());
    add("materialized", materializedRows().size());
    return stats.join(QLatin1Char(' '));
}
#endif

QString MamChatWidget::appendMessage(const MessageView &view, quint64 *payloadRevision)
{
    if (payloadRevision)
        *payloadRevision = 0;
    if (applyProtocolEvent(view))
        return {};
    if (((view.type() == MessageView::MUCJoin || view.type() == MessageView::MUCPart) && view.isJoinLeaveHidden())
        || (view.type() == MessageView::Status && view.isStatusChangeHidden()))
        return {};

    if (view.historyId() > 0) {
        prependArchivePage({ qMakePair(view.archiveId(), view) });
        return {};
    }

    // Only new sends may pull a reader away from older messages.
    const bool scrollOnSend = scrollOnSend_ && view.type() == MessageView::Message && view.isLocal()
        && !view.isSpooled() && view.replaceId().isEmpty();
    if (view.type() == MessageView::Message) {
        const int existing = findRelatedMessage(view, false);
        if (existing >= 0) {
            const QString key = items_.at(existing).key;
            const auto revision = mergeMessage(existing, view);
            if (payloadRevision)
                *payloadRevision = revision;
            resolveDisplayedMarkers();
            if (scrollOnSend)
                scrollToEnd();
            return key;
        }
    }

    const QString key = !view.archiveId().isEmpty()
        ? QStringLiteral("mam:") + view.archiveId()
        : QStringLiteral("live:generated:") + QString::number(++generatedKey_);
    if (hasHistoryKey(key))
        return {};

    const bool followTail = followingInitialTail_ || isAtEnd() || scrollOnSend;
    // An active reader may be browsing older rows. New MUC traffic is unread
    // until the live tail is actually viewed, not merely until tab activation.
    if (groupChat_ && view.type() == MessageView::Message && !view.isLocal() && !view.isSpooled()
        && !followTail && unreadIncomingCount_ == 0)
        markUnreadBoundary();
    const auto row = newRow(key, view);
    if (payloadRevision)
        *payloadRevision = row.payloadRevision;
    int at = items_.size();
    // Delayed MUC join/rejoin history can arrive after the local or MAM
    // tail is already visible. It is historical even without a committed
    // EDB ID or a room stanza ID; do not append it after newer messages.
    if (groupChat_ && view.isSpooled() && view.dateTime().isValid()) {
        while (at > 0 && items_.at(at - 1).message.dateTime() > view.dateTime())
            --at;
    }
    const bool historicalInsertion = at < items_.size();
    items_.insert(at, row);
    trackResidentPayload(row);
    schedulePayloadTrim();
    if (historicalInsertion)
        insertHistoryRows(at, 1, InsertViewportPolicy::PreserveVisibleContent);
    else
        insertHistoryRows(at, 1);
    if (!historySource_.isVirtual())
        setRangeAvailable(historySource_.logicalIndex(at), historySource_.logicalIndex(at), true);
    resolveDisplayedMarkers();
    if (followTail)
        scrollToEnd();
    refreshReplyPreviews();
    refreshUnreadEdgeBadge();
    return key;
}

int MamChatWidget::deliveryIndex(quint64 generation, const QString &key, quint64 payloadRevision) const
{
    if (generation != historyGeneration_ || key.isEmpty() || payloadRevision == 0)
        return -1;
    const auto canonical = sourceAliases_.value(key, key);
    const int at = historySource_.knownIndex(historySource_.indexOfKey(canonical));
    if (at < 0 || at >= items_.size())
        return -1;
    const auto &row = items_.at(at);
    return row.message.type() == MessageView::Message && row.payloadRevision == payloadRevision ? at : -1;
}

bool MamChatWidget::offerSendRetry(quint64 generation, const QString &key, quint64 payloadRevision,
                                  std::function<bool()> retry)
{
    const int at = deliveryIndex(generation, key, payloadRevision);
    if (at < 0 || !retry || !items_.at(at).message.isLocal() || items_.at(at).committedRevisionId > 0
        || isRetracted(items_.at(at)))
        return false;
    sendRetries_.insert(payloadRevision, std::move(retry));
    replaceRow(at);
    return true;
}

void MamChatWidget::confirmHistoryId(quint64 generation, const QString &key, quint64 payloadRevision,
                                     qint64 eventId, bool sessionOnly)
{
    if (eventId <= 0 && !sessionOnly)
        return;
    const int at = deliveryIndex(generation, key, payloadRevision);
    if (at < 0)
        return; // Superseded revision, removed row or an unrelated reused key.
    auto &row = items_[at];
    if (row.committedRevisionId > 0)
        return;
    if (sessionOnly && eventId <= 0) {
        row.message.setSessionOnlyHistory(true);
        trackResidentPayload(row);
        schedulePayloadTrim();
        return;
    }
    row.message.setSessionOnlyHistory(false);
    if (row.message.historyId() <= 0)
        row.message.setHistoryId(eventId);
    row.committedRevisionId = eventId;
    trackResidentPayload(row);
    schedulePayloadTrim();
}

int MamChatWidget::prependArchivePage(const QList<QPair<QString, MessageView>> &page)
{
    const bool followTail = historyBrowserMode_ ? items_.isEmpty() && followingInitialTail_
        : followingInitialTail_ || (isAtEnd() && historyFillTargetPixels_ < 0);
    int        added              = 0;
    int        floor              = 0;
    bool       containsCorrection = false;
    for (const auto &entry : page)
        containsCorrection |= entry.second.isEdited();
    const auto mergeDelivery = [&](int index, const MessageView &incoming, const QString &key) {
        // The correction may already be on screen when a later page
        // supplies the missing author of the original.
        if (groupChat_ && items_.at(index).message.mucAuthor().isEmpty() && !incoming.mucAuthor().isEmpty())
            containsCorrection = true;
        mergeMessage(index, incoming, key);
    };
    // Reconcile revisions backwards FIRST: the live row might be revision 8,
    // while this historical page starts at revision 6. Doing only an
    // ascending pass inserts 6 before learning from 7 that it belongs to 8.
    QSet<QString> preMergedKeys;
    for (auto it = page.crbegin(); it != page.crend(); ++it) {
        const auto &incoming = it->second;
        if (incoming.type() != MessageView::Message || (it->first.isEmpty() && incoming.historyId() <= 0))
            continue;
        const QString key = !it->first.isEmpty() ? QStringLiteral("mam:") + it->first
                                                 : QStringLiteral("edb:") + QString::number(incoming.historyId());
        if (hasHistoryKey(key))
            continue;
        const int existing = findRelatedMessage(incoming, true);
        if (existing < 0)
            continue;
        mergeDelivery(existing, incoming, key);
        preMergedKeys.insert(key);
    }
    // Then insert genuinely new messages in chronological page order.
    // Pre-merged corrections must not move the ordering floor to a live
    // tail row, otherwise older unrelated messages land after the tail.
    for (const auto &entry : page) {
        const auto &incoming = entry.second;
        if (applyProtocolEvent(incoming))
            continue;
        if (entry.first.isEmpty() && incoming.historyId() <= 0)
            continue;
        const QString key = !entry.first.isEmpty() ? QStringLiteral("mam:") + entry.first
                                                   : QStringLiteral("edb:") + QString::number(incoming.historyId());
        if (hasHistoryKey(key)) {
            const int existing = indexOfKey(key);
            if (existing >= 0 && incoming.type() == MessageView::Message
                && (!groupChat_ || canMergeDelivery(items_.at(existing), incoming)))
                mergeDelivery(existing, incoming, key);
            if (existing >= 0 && !preMergedKeys.contains(key))
                floor = qMax(floor, existing + 1);
            continue;
        }

        const int existing = findRelatedMessage(incoming, true);
        if (existing >= 0) {
            mergeDelivery(existing, incoming, key);
            floor = qMax(floor, existing + 1);
            continue;
        }
        int at = floor;
        while (at < items_.size() && items_.at(at).message.dateTime() < incoming.dateTime())
            ++at;
        auto row = newRow(key, incoming);
        if (incoming.type() == MessageView::Message)
            row.committedRevisionId = incoming.revisionEventId();
        items_.insert(at, row);
        trackResidentPayload(row);
        schedulePayloadTrim();
        unreadCountsDirty_ = true;
        insertHistoryRows(at, 1, InsertViewportPolicy::PreserveVisibleContent);
        if (!historySource_.isVirtual())
            setRangeAvailable(at, at, true);
        floor = at + 1;
        ++added;
    }
    if (containsCorrection)
        coalesceRevisionRows();
    resolveDisplayedMarkers();
    if (followTail && !page.isEmpty())
        scrollToEnd();
    if (historyBrowserMode_ && !items_.isEmpty())
        followingInitialTail_ = false;
    refreshReplyPreviews();
    refreshUnreadEdgeBadge();
    return added;
}

QList<QPointer<FileSharingItem>> MamChatWidget::loadedMediaItems() const
{
    QList<QPointer<FileSharingItem>> files;
    QSet<FileSharingItem *> seen;
    for (const auto &row : items_) {
        if (row.message.type() != MessageView::Message || isRetracted(row))
            continue;
        for (auto *item : row.message.references()) {
            if (!item || seen.contains(item))
                continue;
            seen.insert(item);
            files.append(QPointer<FileSharingItem>(item));
        }
    }
    return files;
}

void MamChatWidget::setMediaOpener(FileSharingDeviceOpener *opener)
{
    if (mediaOpener_ == opener)
        return;
    mediaOpener_ = opener;
    for (int i = 0; i < items_.size(); ++i)
        if (rowWidget(i))
            replaceRow(i);
}

void MamChatWidget::removeLocallyDeleted(const QList<qint64> &events, const QStringList &incomingIds,
                                         const QStringList &outgoingIds)
{
    hideMessageActions();
    for (auto *menu : findChildren<QMenu *>(QStringLiteral("mamMessageContextMenu")))
        menu->close();
    cancelArchiveRanges();
    cancelMessageSelection();
    clearTextSearch();
    QSet<qint64>  removedEvents;
    QSet<QString> incoming, outgoing;
    for (const auto id : events)
        removedEvents.insert(id);
    for (const auto &id : incomingIds)
        incoming.insert(id);
    for (const auto &id : outgoingIds)
        outgoing.insert(id);
    for (int at = items_.size() - 1; at >= 0; --at) {
        const auto &row     = items_.at(at);
        const auto &ids     = row.message.isLocal() ? outgoing : incoming;
        bool matched = false;
        row.forEachStanzaId([&](const QString &id) { matched |= ids.contains(id); });
        if (!removedEvents.contains(row.message.historyId()) && !matched)
            continue;
        const auto key = row.key;
        searchPlainTextCache_.remove(key);
        measuredMessageHeights_.remove(key);
        for (auto alias = sourceAliases_.begin(); alias != sourceAliases_.end();) {
            if (alias.key() == key || alias.value() == key)
                alias = sourceAliases_.erase(alias);
            else
                ++alias;
        }
        if (unreadBoundaryKey_ == key)
            unreadBoundaryKey_.clear();
        if (unreadReadProgressKey_ == key)
            unreadReadProgressKey_.clear();
        trimmablePayloads_.remove(key);
        removeHistoryRows(at, 1);
    }
    unreadCountsDirty_ = true;
    refreshReplyPreviews(true);
    refreshUnreadEdgeBadge();
}


void MamChatWidget::setHistoryPayloadLoader(PayloadLoader loader)
{
    payloadLoader_ = std::move(loader);
    for (const auto &row : items_)
        trackResidentPayload(row);
    schedulePayloadTrim();
}

int MamChatWidget::residentMessageCount() const
{
    int count = 0;
    for (const auto &row : items_)
        if (row.message.type() == MessageView::Message && !row.payloadEvicted)
            ++count;
    return count;
}

void MamChatWidget::trackResidentPayload(const Row &row)
{
    if (!row.payloadEvicted && row.message.type() == MessageView::Message
        && ((row.committedRevisionId > 0 && row.message.canReloadHistoryPayload()) || row.message.sessionOnlyHistory()))
        trimmablePayloads_.insert(row.key);
    else
        trimmablePayloads_.remove(row.key);
}

void MamChatWidget::schedulePayloadTrim()
{
    if (!payloadLoader_ || payloadTrimPending_ || trimmablePayloads_.isEmpty())
        return;
    payloadTrimPending_ = true;
    QTimer::singleShot(0, this, [this] {
        payloadTrimPending_ = false;
        trimHistoryPayloads();
    });
}

void MamChatWidget::trimHistoryPayloads()
{
    if (!payloadLoader_)
        return;
    QSet<QString> keep = payloadPins_;
    keep.insert(searchKey_);
    keep.insert(actionKey_);
    keep.insert(pressedKey_);
    const auto visible = knownVisibleRange();
    const auto concrete = materializedRows();
    for (int at : concrete) {
        if (at < 0 || at >= items_.size())
            continue;
        const auto &row = items_.at(at);
        keep.insert(row.key);
        const int target = replyTargetIndex(row.message.reply());
        if (target >= 0)
            keep.insert(items_.at(target).key);
    }
    if (visible.isValid())
        for (int at = visible.first; at <= visible.last; ++at)
            keep.insert(items_.at(at).key);

    int recent = 0;
    int firstRecent = items_.size();
    while (firstRecent > 0 && recent < RecentPayloadLimit) {
        if (items_.at(--firstRecent).message.type() == MessageView::Message)
            ++recent;
    }
    QVector<int> discarded;
    for (auto it = trimmablePayloads_.begin(); it != trimmablePayloads_.end();) {
        const int at = indexOfKey(*it);
        if (at < 0) {
            it = trimmablePayloads_.erase(it);
            continue;
        }
        if (at >= firstRecent || keep.contains(*it)) {
            ++it;
            continue;
        }
        auto &row = items_[at];
        if (row.message.sessionOnlyHistory()) {
            // These anchors are logical metadata for persisted rows. Only a
            // session-only row needs to keep its payload to keep its anchor.
            if (historyLoading_ || archiveRangeActive_ || row.key == unreadBoundaryKey_
                || row.key == unreadReadProgressKey_ || row.key == displayedSyncKey_
                || row.key == lastDisplayedRowKey_ || row.key == lastMarkedIncomingRowKey_) {
                ++it;
                continue;
            }
            discarded.append(at);
        } else {
            row.evictedTextHash = historyTextHash(row.message);
            row.message.discardHistoryPayload();
            row.payloadEvicted = true;
            searchPlainTextCache_.remove(row.key);
            const int logical = historySource_.logicalIndex(at);
            if (logical >= 0)
                setRangeAvailable(logical, logical, false, Measurement::Preserve);
        }
        it = trimmablePayloads_.erase(it);
    }
    if (discarded.isEmpty())
        return;
    std::sort(discarded.begin(), discarded.end(), std::greater<int>());
    QSet<QString> dropped;
    QSet<QString> targets;
    for (int at : discarded) {
        const auto &row = items_.at(at);
        dropped.insert(row.key);
        row.forEachStanzaId([&](const QString &id) { targets.insert(id); });
        selectedKeys_.remove(row.key);
        targets.insert(reactionKey(row));
        targets.insert(retractionTarget(row.message));
        targets.insert(row.message.roomStanzaId());
        searchPlainTextCache_.remove(row.key);
        measuredMessageHeights_.remove(row.key);
    }
    for (auto it = sourceAliases_.begin(); it != sourceAliases_.end();) {
        if (dropped.contains(it.key()) || dropped.contains(it.value()))
            it = sourceAliases_.erase(it);
        else
            ++it;
    }
    // Remove in descending contiguous runs. Do not rebuild the model and
    // remap widgets once per message in a large session-only range.
    for (int i = 0; i < discarded.size();) {
        const int last = discarded.at(i);
        int first = last;
        while (++i < discarded.size() && discarded.at(i) == first - 1)
            --first;
        const int count = last - first + 1;
        removeHistoryRows(first, count);
    }
    targets.remove(QString());
    for (const auto &row : items_) {
        row.forEachStanzaId([&](const QString &id) { targets.remove(id); });
        targets.remove(reactionKey(row));
        targets.remove(retractionTarget(row.message));
        targets.remove(row.message.roomStanzaId());
    }
    for (const auto &target : targets) {
        reactionEvents_.remove(target);
        retractions_.remove(target);
        moderatedRetractions_.remove(target);
        receipts_.remove(target);
        security_.remove(target);
    }
    refreshSelection();
    refreshReplyPreviews(true);
    refreshUnreadEdgeBadge();
}

void MamChatWidget::requestVisibleReplyPayloads()
{
    if (!payloadLoader_ || replyPayloadPending_)
        return;
    QStringList keys;
    for (int at : materializedRows()) {
        const int target = replyTargetIndex(items_.at(at).message.reply());
        if (target >= 0 && items_.at(target).payloadEvicted) {
            const auto &key = items_.at(target).key;
            if (!failedPayloadKeys_.contains(key) && !keys.contains(key))
                keys.append(key);
        }
        if (keys.size() == 40)
            break;
    }
    if (keys.isEmpty())
        return;
    replyPayloadPending_ = true;
    restorePayloadBatch(keys, [this](bool ok) {
        replyPayloadPending_ = false;
        if (ok)
            QTimer::singleShot(0, this, &MamChatWidget::requestVisibleReplyPayloads);
    });
}

void MamChatWidget::restorePayloadBatch(const QStringList &keys, std::function<void(bool)> finished)
{
    struct Pending { QString key; quint64 revision; qint64 id; };
    QList<Pending> pending;
    QList<qint64> ids;
    for (const auto &key : keys) {
        const int at = indexOfKey(key);
        if (at < 0)
            continue;
        const auto &row = items_.at(at);
        if (!row.payloadEvicted)
            continue;
        pending.append(Pending { row.key, row.payloadRevision, row.committedRevisionId });
        if (!ids.contains(row.committedRevisionId))
            ids.append(row.committedRevisionId);
    }
    if (ids.isEmpty()) {
        finished(true);
        return;
    }
    if (!payloadLoader_) {
        finished(false);
        return;
    }
    Q_ASSERT(ids.size() <= 40);
    const auto generation = historyGeneration_;
    const auto intent = archiveIntentSerial_;
    QPointer<MamChatWidget> guard(this);
    // Copy the callable since running it can reenter the view, replacing
    // the loader or destroying the owning widget.
    const auto loader = payloadLoader_;
    loader(ids, [guard, generation, intent, pending, finished = std::move(finished)]
                   (QHash<qint64, MessageView> results, bool ok) mutable {
        if (!guard || guard->historyGeneration_ != generation)
            return;
        bool complete = ok;
        for (const auto &request : pending) {
            const int at = guard->indexOfKey(request.key);
            if (at < 0)
                continue;
            auto &row = guard->items_[at];
            if (!row.payloadEvicted || row.payloadRevision != request.revision
                || row.committedRevisionId != request.id)
                continue;
            const auto it = results.constFind(request.id);
            // A different projection under an existing ID must not replace
            // the displayed version, even if the revision token still matches.
            if (!ok || it == results.cend() || it->type() != MessageView::Message
                || it->messageId() != row.message.messageId()
                || historyTextHash(*it) != row.evictedTextHash) {
                if (intent == guard->archiveIntentSerial_)
                    guard->failedPayloadKeys_.insert(request.key);
                complete = false;
                continue;
            }
            row.message.restoreHistoryPayload(*it);
            row.message.setMessageState(row.message.messageState() | it->messageState());
            row.payloadEvicted = false;
            guard->trackResidentPayload(row);
            const int logical = guard->historySource_.logicalIndex(at);
            if (logical >= 0)
                guard->setRangeAvailable(logical, logical, true);
        }
        guard->refreshReplyPreviews(true);
        if (guard && guard->historyGeneration_ == generation)
            finished(complete);
        if (guard && guard->historyGeneration_ == generation)
            guard->schedulePayloadTrim();
    });
}

bool MamChatWidget::requestEvictedRange(int first, int last)
{
    QStringList keys;
    bool knownEvicted = false;
    for (int logical = first; logical <= last && keys.size() < MamHistorySource::MaxRequestEvents; ++logical) {
        const int at = historySource_.knownIndex(logical);
        if (at < 0 || !items_.at(at).payloadEvicted)
            continue;
        knownEvicted = true;
        const auto &key = items_.at(at).key;
        if (!failedPayloadKeys_.contains(key))
            keys.append(key);
    }
    if (keys.isEmpty()) {
        if (knownEvicted)
            finishRangeRequest(first, last);
        return knownEvicted;
    }
    if (payloadRangePending_) {
        finishRangeRequest(first, last);
        return true;
    }
    payloadRangePending_ = true;
    for (const auto &key : keys)
        payloadPins_.insert(key);
    restorePayloadBatch(keys, [this, keys, first, last](bool ok) {
        payloadRangePending_ = false;
        const auto generation = historyGeneration_;
        // Give LongListWidget a synchronization turn to materialize the
        // recovered viewport margin before releasing its temporary pins.
        QTimer::singleShot(0, this, [this, generation, keys] {
            if (generation != historyGeneration_)
                return;
            for (const auto &key : keys)
                payloadPins_.remove(key);
            schedulePayloadTrim();
        });
        finishRangeRequest(first, last);
        if (!ok)
            emit historyPayloadUnavailable();
    });
    return true;
}

void MamChatWidget::continueSelectionCopy(const std::shared_ptr<SelectionCopy> &copy)
{
    if (copy->generation != historyGeneration_)
        return;
    if (copy->selectionRevision != selectionRevision_) {
        restoringSelection_ = false;
        return;
    }
    if (copy->offset >= copy->keys.size()) {
        restoringSelection_ = false;
        finishSelectionCopy(*copy);
        return;
    }
    const auto batch = copy->keys.mid(copy->offset, MamHistorySource::MaxRequestEvents);
    restorePayloadBatch(batch, [this, copy, batch](bool ok) {
        if (!ok || copy->selectionRevision != selectionRevision_) {
            restoringSelection_ = false;
            if (!ok)
                emit historyPayloadUnavailable();
            return;
        }
        for (const auto &key : batch) {
            const int at = indexOfKey(key);
            if (at < 0 || items_.at(at).payloadEvicted) {
                restoringSelection_ = false;
                emit historyPayloadUnavailable();
                return;
            }
            copy->append(copiedMessage(items_.at(at)));
        }
        // Let restored payloads leave the model before hydrating another
        // batch. The copy owns only the clipboard text and row keys.
        schedulePayloadTrim();
        QTimer::singleShot(0, this, [this, copy] { continueSelectionCopy(copy); });
    });
}

void MamChatWidget::clearMessages()
{
    ++historyGeneration_;
    sendRetries_.clear();
    ++payloadSearchSerial_;
    payloadRevisionSerial_ = 0;
    payloadRangePending_ = false;
    payloadSearchInFlight_ = false;
    restoringSelection_ = false;
    replyPayloadPending_ = false;
    payloadPins_.clear();
    failedPayloadKeys_.clear();
    trimmablePayloads_.clear();
    messageIdRows_.clear();
    liveDrafts_.clear();
    clearTextSearch();
    searchPlainTextCache_.clear();
    hideMessageActions();
    reactionEvents_.clear();
    retractions_.clear();
    moderatedRetractions_.clear();
    receipts_.clear();
    security_.clear();
    lastDisplayedRowKey_.clear();
    unreadBoundaryKey_.clear();
    unreadBoundaryAtStart_ = false;
    unreadReadProgressKey_.clear();
    unreadIncomingPrefix_.clear();
    unreadCountsDirty_ = true;
    displayedSyncKey_.clear();
    displayedSyncTime_ = {};
    lastMarkedIncomingRowKey_.clear();
    lastMarkedIncomingTime_      = {};
    lastMarkedIncomingHistoryId_ = 0;
    unresolvedSentDisplayedIds_.clear();
    unresolvedDisplayedIds_.clear();
    cancelMessageSelection();
    historySource_.clear();
    rangeDemandAllowed_ = false;
    archiveRangeActive_ = false;
    archiveRangeWaiters_.clear();
    measuredMessageHeights_.clear();
    sourceAliases_.clear();
    // A plain click may leave an anchor without a selected range. Reset it
    // when changing conversations, including keys reused by the next model.
    selectionAnchorKey_.clear();
    finishDragSelection();
    pressedKey_.clear();
    generatedKey_         = 0;
    followingInitialTail_ = true;
    historyLoading_       = false;
    historyExhausted_     = false;
    newerHistoryExhausted_ = true;
    historyRequestPending_ = false;
    ++historyRequestSerial_; // Invalidate deferred gestures from the old conversation.
    initialFillEligible_ = false;
    initialFillFinished_ = false;
    initialFillCheckPending_ = false;
    historyFillTargetPixels_ = -1;
    historyFillPaused_       = false;
    historyFillReady_        = false;
    setItemCount(0);
    timestampTimer_->stop();
    refreshUnreadEdgeBadge();
}

void MamChatWidget::requestOlderMessages(const char *gesture)
{
    if (historyLoading_ || historyRequestPending_)
        return;
    if (historySource_.isVirtual()) {
        if (qstrcmp(gesture, "viewport-fill") == 0 || archiveRangeActive_)
            return;
        rangeDemandAllowed_ = true;
        const auto visible  = visibleRange();
        const int  margin   = qMax(1, qCeil(viewport()->height() / qMax(1.0, estimatedAverageMessageHeight())) / 2);
        const int  first    = qMax(0, visible.first - margin);
        const int  last     = qMin(itemCount() - 1, visible.last);
        for (int at = first; at <= last; ++at) {
            if (isModelItemAvailable(at))
                continue;
            int end = at;
            while (end < last && !isModelItemAvailable(end + 1))
                ++end;
            requestArchiveRange(at, end, RequestReason::Scroll, 0);
            return;
        }
        // There may still be local-only EDB rows before the server archive.
        // At the real beginning the legacy loader owns that bounded read.
        if (visible.first > 0)
            return;
    }
    if (historyExhausted_)
        return;
    if (qstrcmp(gesture, "viewport-fill") != 0) {
        historyFillPaused_       = false;
        historyFillTargetPixels_ = estimatedMessagePixels() + qMax(1, viewport()->height() / 2);
    }
    historyRequestPending_ = true;
    historyFillReady_      = false;
    ++historyRequestSerial_;
    const auto visible = visibleRange();
    qCDebug(PsiMam::historyLog).noquote()
        << "demand"
        << "gesture=" << gesture << "widget=" << this << "atEnd=" << isAtEnd() << "visible=" << visible.first
        << visible.last << "scroll=" << verticalScrollBar()->value() << "min=" << verticalScrollBar()->minimum()
        << "max=" << verticalScrollBar()->maximum() << "rows=" << messageCount() << "serial=" << historyRequestSerial_;
    emit olderMessagesRequested();
}

void MamChatWidget::requestNewerMessages()
{
    if (!historyBrowserMode_ || newerHistoryExhausted_ || historyLoading_ || historyRequestPending_)
        return;
    followingInitialTail_ = false;
    historyRequestPending_ = true;
    ++historyRequestSerial_;
    emit newerMessagesRequested();
}

qint64 MamChatWidget::estimatedMessagePixels() const
{
    qint64 pixels = 0;
    const int estimatedHeight = qMax(1, qCeil(estimatedAverageMessageHeight()));
    for (int i = 0; i < items_.size(); ++i) {
        if (items_.at(i).message.type() != MessageView::Message)
            continue;
        const QString &key = items_.at(i).key;
        if (const auto *row = rowWidget(i)) {
            const int height = qMax(1, row->height());
            measuredMessageHeights_.insert(key, new QPair<int, int>(viewport()->width(), height));
            pixels += height;
        } else {
            // Older estimates may be evicted. Use the current visible
            // sample for unmeasured rows rather than retaining all heights.
            const auto *measured = measuredMessageHeights_.object(key);
            pixels += measured && measured->first == viewport()->width() ? measured->second : estimatedHeight;
        }
    }
    return pixels;
}

qreal MamChatWidget::estimatedAverageMessageHeight() const
{
    const auto visible = knownVisibleRange();
    qint64 pixels = 0;
    int count = 0;
    if (visible.isValid()) {
        for (int i = qMax(0, visible.first); i <= qMin(items_.size() - 1, visible.last); ++i) {
            if (items_.at(i).message.type() != MessageView::Message)
                continue;
            if (const auto *row = rowWidget(i)) {
                pixels += qMax(1, row->height());
                ++count;
            }
        }
    }
    if (count)
        return qreal(pixels) / count;
    // Before a real visible sample, use the loaded materialized rows.
    for (int i = 0; i < items_.size(); ++i) {
        if (items_.at(i).message.type() == MessageView::Message) {
            if (const auto *row = rowWidget(i)) {
                pixels += qMax(1, row->height());
                ++count;
            }
        }
    }
    return count ? qreal(pixels) / count : 72.0;
}

int MamChatWidget::suggestedOlderHistoryPageSize() const
{
    const qreal avgHeight = qMax(1.0, estimatedAverageMessageHeight());
    const qint64 viewportPixels = qMax(1, viewport()->height());
    // Opening: fill the screen AND half a screen of real message bodies
    // above it. Later scrollback: request roughly half a screen each time.
    const bool opening = followingInitialTail_ && initialFillEligible_ && !initialFillFinished_;
    const qint64 target  = opening ? viewportPixels * 3 / 2 : historyFillTargetPixels_;
    const qint64 missing
        = target >= 0 ? qMax<qint64>(1, target - estimatedMessagePixels()) : qMax<qint64>(1, viewportPixels / 2);
    const int requiredMessages = qMax(1, int(qCeil(qreal(missing) / avgHeight)));
    constexpr int ProtocolEventsPerMessage = 3; // message + displayed + receipt.
    // At least five visible messages with up to two protocol events each.
    // Tiny remaining pixel targets must not degenerate into one-stanza pages.
    return qBound(MamHistorySource::MinRequestEvents, requiredMessages * ProtocolEventsPerMessage,
                  MamHistorySource::MaxRequestEvents);
}

void MamChatWidget::maybeContinueInitialHistoryFill()
{
    // A completed source page may contain only protocol events or duplicates.
    // Cursor progress is checked by the source; the view checks message pixels.
    initialFillEligible_ = true;
    historyFillPaused_   = false;
    historyFillReady_    = true;
    scheduleInitialHistoryFillCheck();
}

void MamChatWidget::stopHistoryFill()
{
    historyFillPaused_       = true;
    historyFillTargetPixels_ = -1;
    historyRequestPending_   = false;
}

void MamChatWidget::scheduleInitialHistoryFillCheck()
{
    const bool opening = initialFillEligible_ && !initialFillFinished_ && followingInitialTail_;
    if ((!opening && historyFillTargetPixels_ < 0) || initialFillCheckPending_ || !historyFillReady_
        || historyFillPaused_ || historyLoading_ || historyExhausted_)
        return;
    initialFillCheckPending_ = true;
    // Coalesce with LongListWidget's geometry transaction. Materialization,
    // show and completed source pages all revisit the same outstanding demand.
    QTimer::singleShot(0, this, [this] {
        initialFillCheckPending_ = false;
        const bool opening       = initialFillEligible_ && !initialFillFinished_ && followingInitialTail_;
        if ((!opening && historyFillTargetPixels_ < 0) || !historyFillReady_ || historyFillPaused_ || historyLoading_
            || historyExhausted_ || !isVisible() || viewport()->height() <= 0)
            return;
        const qint64 messagePixels = estimatedMessagePixels();
        const qint64 goal          = opening ? qint64(viewport()->height()) * 3 / 2 : historyFillTargetPixels_;
        qCDebug(PsiMam::historyLog).noquote()
            << "fill-check widget=" << this << "reason=" << (opening ? "initial" : "scroll")
            << "rows=" << messageCount() << "contentPixels=" << contentHeight() << "messagePixels=" << messagePixels
            << "viewport=" << viewport()->height() << "goal=" << goal
            << "averageMessageHeight=" << estimatedAverageMessageHeight() << "atEnd=" << isAtEnd();
        if (messagePixels >= goal) {
            if (opening)
                initialFillFinished_ = true;
            historyFillTargetPixels_ = -1;
            qCDebug(PsiMam::historyLog) << "fill-stop target-reached widget=" << this;
            if (historySource_.canSeek())
                syncSourceLayout(true);
            return;
        }
        // No page-count cap: hundreds of protocol-only events can legitimately
        // precede the next visible message. One asynchronous request at a time;
        // cancellation, exhaustion and repeating UID detection belong to source.
        requestOlderMessages("viewport-fill");
    });
}

void MamChatWidget::setHistoryLoading(bool loading)
{
    // Completion is not a scrollback request. In particular, a room archive
    // can contain many protocol-only records without filling the viewport.
    historyLoading_ = loading;
    if (loading) {
        historyRequestPending_ = false;
        historyFillReady_      = false;
    }
}

void MamChatWidget::setHistoryExhausted(bool exhausted)
{
    historyExhausted_ = exhausted;
    if (exhausted)
        historyRequestPending_ = false;
}

void MamChatWidget::updateAdjacentDateDivider(int index)
{
    if (index < 0 || index >= items_.size())
        return;
    QWidget *row = rowWidget(index);
    if (!row)
        return;
    const bool now = startsNewDate(index);
    if (row->property("_psiMamDateBoundary").toBool() == now)
        return;
    auto *date = row->findChild<QLabel *>(QStringLiteral("mamDateSeparator"));
    if (!date) {
        // A rare removal can expose a new boundary where no label existed.
        if (now)
            replaceRow(index);
        return;
    }

    row->setProperty("_psiMamDateBoundary", now);
    // Bubble and the default fallback give their date a dedicated wrapper.
    // Hide that too, so no empty space survives after same-day prepends.
    if (auto *bubble = row->findChild<QWidget *>(QStringLiteral("mamBubbleDateRow")))
        bubble->setVisible(now);
    else if (auto *fallback = row->findChild<QWidget *>(QStringLiteral("mamDateDivider"))) {
        fallback->setVisible(now);
        row->setProperty("_psiMamDateSeparatorFallback", now);
    } else
        date->setVisible(now); // A description-theme slot may hold just the label.
    row->updateGeometry();
    const int logical = historySource_.logicalIndex(index);
    if (logical >= 0)
        itemsChanged(logical, logical); // Remeasure without replacing the row.
}

bool MamChatWidget::startsNewDate(int index) const
{
    if (index < 0 || index >= items_.size())
        return false;
    const QDateTime when = items_.at(index).message.dateTime();
    if (!when.isValid())
        return false;
    if (index == 0)
        return true;
    const QDateTime before = items_.at(index - 1).message.dateTime();
    return !before.isValid() || when.toLocalTime().date() != before.toLocalTime().date();
}

void MamChatWidget::setLiveDrafts(const QList<LiveDraft> &drafts)
{
    QList<LiveDraft> bounded;
    QSet<QString> keys;
    for (auto draft : drafts) {
        if (draft.text.isEmpty() || keys.contains(draft.key)) continue;
        draft.text = draft.text.left(32768);
        bounded.append(draft); keys.insert(draft.key);
        if (bounded.size() == 9) break;
    }
    const int oldDraftCount = liveDrafts_.size();
    bool structureChanged = oldDraftCount != bounded.size();
    bool contentChanged = false;
    for (int i = 0; i < qMin(oldDraftCount, int(bounded.size())); ++i) {
        const auto &old = liveDrafts_.at(i);
        const auto &next = bounded.at(i);
        structureChanged |= old.key != next.key || old.local != next.local;
        contentChanged |= old.text != next.text || old.nick != next.nick
            || old.synchronized != next.synchronized;
    }
    if (!structureChanged && !contentChanged)
        return;

    const bool follow = followingInitialTail_ || isAtEnd();
    liveDrafts_ = bounded;
    const int count = historySource_.itemCount() + liveDrafts_.size();
    if (structureChanged) {
        if (count > itemCount())
            setItemCount(count);
        if (itemCount() > historySource_.itemCount())
            reconcileItemLayout(historySource_.itemCount(), itemCount() - 1);
        if (count < itemCount())
            setItemCount(count);
    }
    for (int i = 0; i < liveDrafts_.size(); ++i) {
        const auto &next = liveDrafts_.at(i);
        const int visual = draftVisualIndex(i);
        setRangeAvailable(visual, visual, true);
        if (auto *row = itemWidget(visual)) {
            if (auto *message = messageRow(row); message && message->options.header == NativeChatPartOptions::HeaderInText) {
                replaceItem(visual);
                continue;
            }
            if (auto *body = rowBody(row))
                if (body->text()->toPlainText() != next.text) body->setPlainText(next.text);
            if (auto *state = row->findChild<QLabel *>(QStringLiteral("mamRttState"))) {
                const auto status = next.synchronized ? tr("Typing") : tr("Waiting for refresh");
                state->setToolTip(status);
                state->setAccessibleName(status);
            }
            if (auto *author = row->findChild<QLabel *>(QStringLiteral("mamAuthor"))) {
                const auto *message = messageRow(row);
                author->setText(message ? message->options.authorPrefix + next.nick + message->options.authorSuffix
                                        : next.nick);
            }
            itemsChanged(visual, visual);
        }
    }
    if (follow && !bounded.isEmpty()) scrollToEnd();
}

QWidget *MamChatWidget::createItemWidget(int logicalIndex)
{
    const int draftIndex = logicalIndex - historySource_.itemCount();
    const bool draft = draftIndex >= 0 && draftIndex < liveDrafts_.size();
    const int index = historySource_.knownIndex(logicalIndex);
    if (!draft && (index < 0 || items_.at(index).payloadEvicted))
        return nullptr;
    std::optional<Row> transient;
    if (draft) {
        const auto &data = liveDrafts_.at(draftIndex);
        MessageView view(MessageView::Message);
        view.setDraft();
        view.setLocal(data.local);
        view.setNick(data.nick);
        view.setUserId(data.key);
        view.setText(data.text);
        view.setStylingDisabled(true);
        transient.emplace(Row { QStringLiteral("rtt:draft:") + data.key, std::move(view), {} });
    }
    const auto &entry = draft ? *transient : items_.at(index);
    const auto &mv = entry.message;
    auto       *row = new ChatMessageRow;
    row->setFrameShape(QFrame::NoFrame);
    row->setObjectName(QStringLiteral("mamMessageRow"));
    row->setProperty("_psiMamRowKey", entry.key);
    const bool unreadBoundary = !draft && entry.key == unreadBoundaryKey_;
    const bool dateBoundary   = !draft && startsNewDate(index);
    row->setProperty("rttDraft", draft);
    row->setProperty("_psiMamUnreadBoundary", unreadBoundary);
    row->setProperty("_psiMamDateBoundary", dateBoundary);
    row->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    row->setFont(font());
    row->setProperty("alert", mv.isAlert());
    // Only the timestamp owns the full date/time tooltip.
    row->installEventFilter(this);
    row->setStyleSheet(theme_.styleSheet);
    row->info               = messageInfo(entry);
    row->options            = renderer_->partOptions(row->info);
    row->setProperty("_psiMamInformational", mv.type() != MessageView::Message
                         || (mv.isEmote() && !row->options.emoteAsMessage));
    // Per-message format overrides theme, which overrides global preference.
    if (row->options.timeFormat.isEmpty())
        row->options.timeFormat = theme_.timestampFormat;
    row->rendererGeneration = rendererGeneration_;
    const bool message      = mv.type() == MessageView::Message;
    RowCanvas  canvas(row);

    if (!draft) {
        auto *selection = new QCheckBox(row);
        selection->setObjectName(QStringLiteral("mamMessageSelection"));
        selection->setToolTip(tr("Select message"));
        selection->setAccessibleName(tr("Select message"));
        selection->setVisible(!selectedKeys_.isEmpty());
        selection->setChecked(selectedKeys_.contains(entry.key));
        canvas.add(NativeChatMessageCanvas::Selection, selection);
        connect(selection, &QCheckBox::toggled, this, [this, row](bool checked) {
            const QString key = row->property("_psiMamRowKey").toString();
            const int at = indexOfKey(key);
            if (at >= 0) {
                if (checked)
                    selectionAnchorKey_ = key;
                setMessageSelected(at, checked);
            }
        });
    }
    if (dateBoundary) {
        auto *date = new QLabel(QLocale().toString(mv.dateTime().toLocalTime().date(), QLocale::LongFormat), row);
        date->setObjectName(QStringLiteral("mamDateSeparator"));
        date->setTextFormat(Qt::PlainText);
        date->setAlignment(Qt::AlignCenter);
        date->setForegroundRole(QPalette::Text);
        date->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Preferred);
        canvas.add(NativeChatMessageCanvas::DateSeparator, date);
    }
    if (unreadBoundary) {
        auto *separator = new QFrame(row);
        separator->setObjectName(QStringLiteral("mamUnreadSeparator"));
        separator->setFrameShape(QFrame::HLine);
        separator->setFrameShadow(QFrame::Plain);
        separator->setMinimumHeight(4);
        separator->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        separator->setForegroundRole(QPalette::Highlight);
        canvas.add(NativeChatMessageCanvas::UnreadSeparator, separator);
    }
    const bool retracted = !draft && isRetracted(entry);
    const bool    inText = row->options.header == NativeChatPartOptions::HeaderInText;
    const QString nick   = mv.nick().isEmpty() ? (mv.isLocal() ? tr("Me") : tr("Message")) : mv.nick();
    const bool    read   = !draft && message && mv.isLocal() && !groupChat_
        && (mv.messageState().testFlag(MessageState::Displayed) || displayedTargetIndex() >= index);
    bool delivered = !draft && message && mv.isLocal() && mv.messageState().testFlag(MessageState::Delivered);
    if (message && mv.isLocal() && !groupChat_) {
        // A receipt may reference any revision of a corrected message.
        // The visible row represents one logical message, not only the
        // latest revision's stanza id.
        entry.forEachStanzaId([&](const QString &id) {
            delivered |= receipts_.contains(id);
        });
    }
    // Encryption state of the message, possibly learnt after it was
    // sent (the encryption job finishes asynchronously).
    bool    securityKnown = mv.isSecurityKnown();
    bool    encrypted     = mv.isEncrypted();
    QString protocol      = mv.encryptionProtocol();
    if (!securityKnown) {
        entry.forEachStanzaId([&](const QString &id) {
            const auto it = security_.constFind(id);
            if (!securityKnown && it != security_.cend()) {
                securityKnown = true;
                encrypted     = it->first;
                protocol      = it->second;
            }
        });
    }

    if (encrypted && !protocol.isEmpty())
        protocol = encryptionNameResolver_ ? encryptionNameResolver_(protocol) : encryptionLabel(protocol);

    if (row->options.noticeHoverTime
        && (mv.type() == MessageView::MUCJoin || mv.type() == MessageView::MUCPart
            || (mv.isEmote() && !row->options.emoteAsMessage))) {
        // Wall-clock time, independent of the ordinary relative time mode.
        auto *noticeTime = new QLabel(mv.dateTime().isValid()
                                         ? mv.dateTime().toLocalTime().toString(QStringLiteral("HH:mm"))
                                         : QString(), row);
        noticeTime->setObjectName(QStringLiteral("mamNoticeHoverTimestamp"));
        noticeTime->setTextFormat(Qt::PlainText);
        noticeTime->setToolTip(fullTimestamp(mv.dateTime()));
        noticeTime->setAttribute(Qt::WA_TransparentForMouseEvents);
        auto *opacity = new QGraphicsOpacityEffect(noticeTime);
        opacity->setOpacity(0.0);
        noticeTime->setGraphicsEffect(opacity);
        auto *fade = new QPropertyAnimation(opacity, "opacity", noticeTime);
        fade->setObjectName(QStringLiteral("mamNoticeTimestampFade"));
        fade->setDuration(160);
        fade->setEasingCurve(QEasingCurve::OutCubic);
        canvas.add(NativeChatMessageCanvas::NoticeTimestamp, noticeTime);
    }
    if (message && (!mv.isEmote() || row->options.emoteAsMessage) && !inText) {
        if (!mv.isEmote()) {
            auto *author = new ChatSelectionCopy::Label(row->options.authorPrefix + nick + row->options.authorSuffix, row);
            author->setObjectName(QStringLiteral("mamAuthor"));
            author->setTextFormat(Qt::PlainText);
            author->setTextInteractionFlags(Qt::TextSelectableByMouse);
            author->setForegroundRole(QPalette::Text);
            canvas.add(NativeChatMessageCanvas::Author, author);
            author->installEventFilter(this);
        }
        auto *time = new QLabel(draft ? QString() : timestampText(mv.dateTime(), row->options, QDateTime::currentDateTime(), timestampMode_), row);
        time->setObjectName(QStringLiteral("mamTimestamp"));
        time->setTextFormat(Qt::PlainText);
        time->setToolTip(fullTimestamp(mv.dateTime()));
        time->setForegroundRole(QPalette::Text);
        time->installEventFilter(this);
        if (draft || mv.isEdited() || retracted || read || delivered || securityKnown) {
            // One semantic timestamp slot: time, delivery/read state, edit mark.
            // Do not append glyphs to the time QLabel itself: its text is
            // refreshed for relative-time display and themes can reposition it.
            auto *timeGroup = new QWidget(row);
            timeGroup->setObjectName(QStringLiteral("mamTimestampGroup"));
            auto *timeLayout = new QHBoxLayout(timeGroup);
            timeLayout->setContentsMargins(0, 0, 0, 0);
            timeLayout->setSpacing(5);
            timeLayout->addWidget(time);
            if (read || delivered) {
                auto *checkmarks = new DeliveryIndicator(read, time, timeGroup);
                const QString status = read ? tr("Read") : tr("Delivered");
                checkmarks->setToolTip(status);
                checkmarks->setAccessibleName(status);
                timeLayout->addWidget(checkmarks, 0, Qt::AlignVCenter);
            }
            if (securityKnown) {
                auto *lock = new IconMark(encrypted ? QStringLiteral("psi/cryptoYes") : QStringLiteral("psi/cryptoNo"),
                                          time, timeGroup);
                lock->setObjectName(QStringLiteral("mamEncryptionIndicator"));
                lock->setProperty("encrypted", encrypted);
                const QString status = !encrypted   ? tr("Not encrypted")
                    : protocol.isEmpty()            ? tr("Encrypted")
                                                    : tr("Encrypted with %1").arg(protocol);
                lock->setToolTip(status);
                lock->setAccessibleName(status);
                timeLayout->addWidget(lock, 0, Qt::AlignVCenter);
            }
            if (draft || mv.isEdited()) {
                auto *pencil = new IconMark(draft ? QStringLiteral("psi/typing")
                                                  : QStringLiteral("psi/action_templates_edit"), time, timeGroup);
                pencil->setObjectName(draft ? QStringLiteral("mamRttState") : QStringLiteral("mamEditedIndicator"));
                const auto status = draft
                    ? (liveDrafts_.at(draftIndex).synchronized ? tr("Typing") : tr("Waiting for refresh"))
                    : tr("The message was corrected");
                pencil->setToolTip(status);
                pencil->setAccessibleName(status);
                timeLayout->addWidget(pencil, 0, Qt::AlignVCenter);
            }
            if (retracted) {
                auto *mark = new IconMark(QStringLiteral("psi/remove"), time, timeGroup);
                mark->setObjectName(QStringLiteral("mamRetractedIndicator"));
                mark->setToolTip(tr("Message retracted"));
                mark->setAccessibleName(mark->toolTip());
                timeLayout->addWidget(mark, 0, Qt::AlignVCenter);
            }
            canvas.add(NativeChatMessageCanvas::Timestamp, timeGroup);
        } else {
            canvas.add(NativeChatMessageCanvas::Timestamp, time);
        }
    }
    if (message && (!mv.isEmote() || row->options.emoteAsMessage)) {
        if (row->options.avatarSize > 0) {
            const int size   = qBound(8, row->options.avatarSize, 256);
            auto     *avatar = new QLabel(row);
            avatar->setObjectName(QStringLiteral("mamAvatar"));
            avatar->setCursor(Qt::PointingHandCursor);
            avatar->setFixedSize(size, size);
            updateAvatar(avatar, mv);
            canvas.add(NativeChatMessageCanvas::Avatar, avatar);
            avatar->installEventFilter(this);
        }
    }

    auto *bodyPart = new MessageBodyPart(row);
    canvas.add(NativeChatMessageCanvas::Body, bodyPart);
    row->body = new ChatMessageBody(bodyPart);
    // Apply the theme's base weight before rich-text parsing. All prose
    // sections inherit it, including text surrounding fenced code blocks.
    QFont proseFont = font();
    if (row->options.boldBody)
        proseFont.setBold(true);
    row->body->synchronizeTextFont(proseFont);
    row->body->layout()->setSpacing(bodyPart->column()->spacing());
    auto *body = row->body->text();
    body->setObjectName(draft ? QStringLiteral("mamRttBody") : QStringLiteral("mamBody"));
    body->setMediaOpener(mediaOpener_);
    if (mediaOpenHandler_) {
        const QPointer<MamChatWidget> guard(this);
        body->setVideoOpenHandler([guard](const QUrl &source, qint64 position, bool fullscreen) {
            if (!guard || !guard->mediaOpenHandler_ || source.scheme() != QLatin1String("share"))
                return false;
            guard->mediaOpenHandler_({}, {}, source.path(), position, fullscreen);
            return true;
        });
    }
    if (mediaPlayerTransferHandler_) {
        const QPointer<MamChatWidget> guard(this);
        body->setVideoTransferHandler(
            [guard](const QUrl &source, QWidget *player, std::function<bool()> restore, bool fullscreen) {
                return guard && guard->mediaPlayerTransferHandler_ && source.scheme() == QLatin1String("share")
                    && guard->mediaPlayerTransferHandler_(source, player, std::move(restore), fullscreen);
            });
    }
    QString richText = draft ? mv.text().toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>"))
                             : richMessage(entry);
    // The legacy text log: icon, time and nickname at the start of the text,
    // so that wrapped lines start at the left edge.
    ChatMessageBody::RichTextOptions bodyOptions;
    QHash<QString, QString> inlineIcons; // Resource URL -> iconset name.
    if (inText) {
        const int  iconSize = qMax(10, QFontInfo(font()).pixelSize());
        const auto icon     = [&](const QString &name, const QString &toolTip) {
            const QString url = QStringLiteral("psi-icon:") + name;
            inlineIcons.insert(url, name);
            return QStringLiteral("<img src=\"%1\" width=\"%2\" height=\"%2\" align=\"middle\" title=\"%3\"/>")
                .arg(url)
                .arg(iconSize)
                .arg(toolTip.toHtmlEscaped());
        };
        QString header, trailer;
        if (!message) {
            if (messageIcons_)
                header = icon(QStringLiteral("psi/notification_chat_info"), {}) + QLatin1Char(' ');
        } else {
            if (messageIcons_ && !draft) {
                // As in Psi's classic chat view: the direction, and whether a
                // sent message was delivered, in the colours of encryption.
                const QString suffix = securityKnown && encrypted ? QStringLiteral("_encrypted") : QString();
                QString       name, toolTip;
                if (mv.isSpooled()) {
                    name = QStringLiteral("psi/history");
                } else if (!mv.isLocal()) {
                    name    = QStringLiteral("psi/notification_chat_receive") + suffix;
                    toolTip = tr("Received");
                } else if (groupChat_ || delivered || read) {
                    name    = QStringLiteral("psi/notification_chat_delivery_ok") + suffix;
                    toolTip = read ? tr("Read") : tr("Delivered");
                } else {
                    name    = QStringLiteral("psi/notification_chat_send") + suffix;
                    toolTip = tr("Sent");
                }
                if (securityKnown)
                    toolTip += (toolTip.isEmpty() ? QString() : QStringLiteral(", "))
                        + (!encrypted         ? tr("Not encrypted")
                               : protocol.isEmpty() ? tr("Encrypted")
                                                    : tr("Encrypted with %1").arg(protocol));
                header += icon(name, toolTip) + QLatin1Char(' ');
            }
            const auto [nickColor, timeColor] = inTextHeaderColors(mv, row->options);
            if (!draft)
                header += QStringLiteral("<a name=\"psi-time\" style=\"color:%1\">%2</a> ")
                          .arg(timeColor.name(QColor::HexArgb),
                               (QStringLiteral("[") + timestampText(mv.dateTime(), row->options, QDateTime::currentDateTime(), timestampMode_)
                                 + QStringLiteral("]")).toHtmlEscaped());
            // The /me body already starts with "*nick": only the ordinary
            // timestamp and optional message icon belong in this header.
            if (!mv.isEmote() || retracted) {
                const QColor color = nickColor;
                QString      label = (row->options.authorPrefix + nick + row->options.authorSuffix).toHtmlEscaped();
                if (row->options.boldAuthor)
                    label = QStringLiteral("<b>") + label + QStringLiteral("</b>");
                header += QStringLiteral("<a href=\"addnick://psi/%1\" style=\"color:%2; text-decoration:none\">%3</a> ")
                              .arg(QString::fromLatin1(QUrl::toPercentEncoding(nick)), color.name(), label);
            }
            if (draft || mv.isEdited())
                trailer = QLatin1Char(' ') + (draft
                    ? icon(QStringLiteral("psi/typing"), liveDrafts_.at(draftIndex).synchronized
                               ? tr("Typing") : tr("Waiting for refresh"))
                    : icon(QStringLiteral("psi/action_templates_edit"), tr("The message was corrected")));
            if (retracted)
                trailer += QLatin1Char(' ') + icon(QStringLiteral("psi/remove"), tr("Message retracted"));
        }
        // A message that starts with a quote starts it on a line of its own,
        // where it is shown as a quote.
        const QString trimmedBody = richText.trimmed();
        // A Classic in-text header must not share the first line of a fenced
        // block. Otherwise the opening fence is no longer at column zero and
        // the native code renderer cannot recognize it.
        const bool fencedAtStart = trimmedBody.startsWith(QString(3, QChar(0x60)))
            || (trimmedBody.startsWith(QLatin1String("<span style=\"font-family:monospace"))
                && trimmedBody.contains(QString(3, QChar(0x60))));
        if (message && (trimmedBody.startsWith(QLatin1String("&gt;")) || fencedAtStart))
            header += QStringLiteral("<br>");
        // Classify just the message, before Classic adds the timestamp and author.
        if (message && trimmedBody.startsWith(QLatin1Char('<')) && trimmedBody.contains(QLatin1String("type=\"smiley\""))
            && !trimmedBody.contains(QLatin1String("<img")) && !trimmedBody.contains(QLatin1String("<share"))) {
            QTextDocument content;
            PsiRichText::setText(&content, richText);
            bodyOptions.emojiScale = PsiRichText::messageEmojiScale(&content);
        }
        richText = header + richText + trailer;
    }
    // The rich-text document can paint inline media, but not arbitrary QWidget
    // attachments. Extract non-media shares, and images that are not going to
    // be downloaded by themselves, into native cards. Keep unknown shares in
    // the text so an unavailable account/item does not silently erase the
    // sender's fallback text.
    struct BinaryAttachment {
        QPointer<FileSharingItem> item;
        QUrl url;
        QString account;
        quint64 autoLimit; // see FileSharingManager::autoDownloadLimit()
    };
    QList<BinaryAttachment> files;
    // Builds this row again where a share's state decides between a card and
    // the text. Connect it queued to item signals, which can come while the
    // row is being built.
    const auto rowRebuilt = [self = QPointer<MamChatWidget>(this), key = entry.key] {
        if (!self)
            return;
        const int at = self->indexOfKey(key);
        if (at >= 0)
            self->replaceRow(at);
    };
    if (!draft && !retracted && mediaOpener_) {
        static const QRegularExpression tagRx(QStringLiteral(R"(<share\s+([^<>]*?)/>)"));
        static const QRegularExpression attrRx(QStringLiteral(R"attr((id|account|auto|preview)\s*=\s*"([^"]*)")attr"));
        auto matches = tagRx.globalMatch(richText);
        QString stripped;
        int consumed = 0;
        while (matches.hasNext()) {
            const auto match = matches.next();
            QString id, account;
            quint64 autoLimit = 0;
            bool previews = true;
            auto attributes = attrRx.globalMatch(match.captured(1));
            while (attributes.hasNext()) {
                const auto attr = attributes.next();
                if (attr.captured(1) == QLatin1String("id"))
                    id = attr.captured(2);
                else if (attr.captured(1) == QLatin1String("account"))
                    account = attr.captured(2);
                else if (attr.captured(1) == QLatin1String("auto"))
                    autoLimit = attr.captured(2).toULongLong();
                else if (attr.captured(1) == QLatin1String("preview"))
                    previews = attr.captured(2) != QLatin1String("false");
            }
            if (!previews)
                autoLimit = 0;
            FileSharingDeviceOpener *opener = id.isEmpty() ? nullptr : mediaOpener_->forAccount(account);
            FileSharingItem *item = opener ? opener->sharedItem(id) : nullptr;
            if (!item)
                continue;
            // Audio and video have their players in the text. An image is drawn
            // there once cached, or while it downloads by itself.
            const QString mime = item->mimeType();
            const bool image = mime.startsWith(QLatin1String("image/"));
            if (previews && (mime.startsWith(QLatin1String("audio/")) || mime.startsWith(QLatin1String("video/"))
                             || (image && (item->isCached() || item->downloadsItself(autoLimit))))) {
                if (image && !item->isCached()) {
                    // The text draws the image once downloaded. A file that
                    // turns out too large, or fails, becomes a card instead.
                    const auto toCard = [guard = QPointer<FileSharingItem>(item), autoLimit, rowRebuilt] {
                        if (guard && !guard->isCached() && !guard->downloadsItself(autoLimit))
                            rowRebuilt();
                    };
                    connect(item, &FileSharingItem::remoteChecked, body, toCard, Qt::QueuedConnection);
                    connect(item, &FileSharingItem::downloadFinished, body, toCard, Qt::QueuedConnection);
                }
                continue;
            }
            stripped += richText.mid(consumed, match.capturedStart() - consumed);
            consumed = match.capturedEnd();
            QUrl source(QStringLiteral("share:") + id);
            if (!account.isEmpty()) {
                QUrlQuery query;
                query.addQueryItem(QStringLiteral("account"), account);
                source.setQuery(query);
            }
            files.append({ item, source, account, autoLimit });
        }
        if (!files.isEmpty()) {
            stripped += richText.mid(consumed);
            richText = stripped;
        }
    }

    // Quotes within the message, after the one shown as its reply preview.
    if (message)
        row->body->setQuoteColor(quoteColor_);
    // The sender may explicitly forbid XEP-0393 styling, including quotes.
    bodyOptions.quoteStyling = !plainQuotes_ && !mv.stylingDisabled();
    bodyOptions.splitCode = message && !mv.stylingDisabled();
    // Encrypted does not necessarily mean verified OMEMO.
    bodyOptions.messageEncrypted = mv.isEncrypted();
    for (auto it = inlineIcons.cbegin(); it != inlineIcons.cend(); ++it) {
        const int   iconSize = qMax(10, QFontInfo(font()).pixelSize());
        const qreal ratio    = devicePixelRatioF();
        QPixmap     pixmap   = IconsetFactory::iconPixmap(
            it.value(), QSize(qRound(iconSize * ratio), qRound(iconSize * ratio)));
        pixmap.setDevicePixelRatio(ratio);
        bodyOptions.inlineImages.insert(it.key(), pixmap);
    }
    if (draft && !inText)
        row->body->setPlainText(mv.text());
    else
        row->body->setRichText(richText, bodyOptions);
    if (inText && message)
        body->setLinkHandler([this](const QString &link) {
            if (!link.startsWith(QLatin1String("addnick://psi/")))
                return false;
            emit nicknameClicked(QUrl::fromPercentEncoding(link.mid(14).toUtf8()));
            return true;
        });
    bodyPart->column()->addWidget(row->body);
    if (!retracted && sendRetries_.contains(entry.payloadRevision)) {
        auto *retry = new QPushButton(tr("Not sent — Retry"), bodyPart);
        retry->setObjectName(QStringLiteral("mamRetrySend"));
        retry->setToolTip(tr("Review device trust and retry this encrypted message."));
        retry->setAutoDefault(false);
        bodyPart->column()->addWidget(retry, 0, Qt::AlignLeft);
        // Replacing the row can destroy the button. Resolve this exact
        // revision again after the click, and consume its action only once.
        connect(retry, &QPushButton::clicked, this,
                [this, generation = historyGeneration_, key = entry.key, revision = entry.payloadRevision] {
                    const int at = deliveryIndex(generation, key, revision);
                    if (at < 0 || isRetracted(items_.at(at)))
                        return;
                    if (auto action = sendRetries_.take(revision)) {
                        const QPointer<MamChatWidget> guard(this);
                        replaceRow(at);
                        if (!action() && guard)
                            offerSendRetry(generation, key, revision, std::move(action));
                    }
                }, Qt::QueuedConnection);
    }
    if (!files.isEmpty()) {
        if (richText.trimmed().isEmpty())
            row->body->hide();

        for (const auto &file : files) {
            if (!file.item)
                continue;
            auto *preview = new MessagePreview(palette().color(QPalette::Link), {}, bodyPart);
            preview->setObjectName(QStringLiteral("mamFilePreview"));
            preview->setLinkColor(palette().color(QPalette::Link));
            const QString name = file.item->displayName();
            const QString mime = file.item->mimeType();
            const QString size = file.item->fileSize()
                ? QLocale().formattedDataSize(qint64(*file.item->fileSize()))
                : tr("Unknown size");
            preview->setContent(name, tr("Type: %1\nSize: %2").arg(mime, size));
            auto *footer = new QWidget(preview);
            auto *actions = new QVBoxLayout(footer);
            actions->setContentsMargins(0, 4, 0, 0);
            actions->setSpacing(3);
            auto *controls = new QHBoxLayout;
            controls->setContentsMargins(0, 0, 0, 0);
            controls->setSpacing(5);
            const QUrl source = file.url;
            QIcon icon = QIcon::fromTheme(QMimeDatabase().mimeTypeForFile(name, QMimeDatabase::MatchExtension).iconName());
            if (icon.isNull())
                icon = QFileIconProvider().icon(QFileIconProvider::File);
            // A remotely shared image may deliberately forbid automatic download
            // (XEP-0447 disposition=attachment). Let the user request a preview
            // explicitly, including in rooms with no MAM/SQL media index.
            if (mime.startsWith(QLatin1String("image/")) && mediaOpenHandler_
                && source.scheme() == QLatin1String("share")) {
                auto *previewButton = new QToolButton(footer);
                previewButton->setObjectName(QStringLiteral("mamFileImagePreview"));
                previewButton->setIcon(icon);
                previewButton->setIconSize(QSize(28, 28));
                previewButton->setFixedSize(32, 32);
                previewButton->setAutoRaise(true);
                previewButton->setToolTip(tr("Preview image"));
                controls->addWidget(previewButton);
                connect(previewButton, &QToolButton::clicked, this,
                        [self = QPointer<MamChatWidget>(this), item = file.item, source] {
                    if (self && item)
                        self->openMediaViewer({}, item->displayName(), source.path());
                });
            } else {
                auto *fileIcon = new QLabel(footer);
                fileIcon->setPixmap(icon.pixmap(QSize(32, 32)));
                controls->addWidget(fileIcon);
            }
            auto button = [this, footer, controls](QStyle::StandardPixmap iconType, const QString &tooltip) {
                auto *b = new QToolButton(footer);
                b->setIcon(style()->standardIcon(iconType));
                b->setToolTip(tooltip);
                b->setFixedSize(30, 30);
                controls->addWidget(b);
                return b;
            };
            auto *download = button(QStyle::SP_DialogSaveButton, tr("Download file"));
            auto *open = button(QStyle::SP_DialogOpenButton, tr("Open file"));
            auto *reveal = button(QStyle::SP_DirOpenIcon, tr("Show in file manager"));
            // Keep file-specific copy commands in the card's context menu,
            // alongside the usual message actions. A share: URL is only an
            // internal lookup key, not something another client can open.
            const QPointer<FileSharingItem> item = file.item;
            const QUrl web = file.item->simpleSource();
            if (web.isValid() && !web.isEmpty()) {
                auto *copyLink = new QAction(tr("Copy file link"), preview);
                copyLink->setObjectName(QStringLiteral("mamCopyFileLink"));
                preview->addAction(copyLink);
                connect(copyLink, &QAction::triggered, preview, [item] {
                    if (!item)
                        return;
                    const QUrl link = item->simpleSource();
                    if (link.isValid() && !link.isEmpty())
                        QApplication::clipboard()->setText(link.toString(QUrl::FullyEncoded));
                });
            }
            auto *copyPath = new QAction(tr("Copy file path"), preview);
            copyPath->setObjectName(QStringLiteral("mamCopyFilePath"));
            preview->addAction(copyPath);
            connect(copyPath, &QAction::triggered, preview, [item] {
                if (!item)
                    return;
                const QString path = item->property("_psiSavedFilePath").toString();
                if (QFileInfo(path).isFile())
                    QApplication::clipboard()->setText(path);
            });
            // An HTTP(S) source opens in the browser without downloading here.
            if (web.scheme() == QLatin1String("http") || web.scheme() == QLatin1String("https")) {
                auto *browser = button(QStyle::SP_DirLinkIcon, tr("Open in browser"));
                browser->setIcon(QIcon::fromTheme(QStringLiteral("internet-web-browser"), browser->icon()));
                connect(browser, &QToolButton::clicked, this, [web] { QDesktopServices::openUrl(web); });
            }
            auto *cancel = button(QStyle::SP_DialogCancelButton, tr("Cancel download"));
            cancel->hide();
            const QPointer<FileTransferIndicator> indicator = new FileTransferIndicator(footer);
            controls->addWidget(indicator);
            controls->addStretch();
            actions->addLayout(controls);
            auto *status = new ChatSelectionCopy::Label(footer);
            status->setObjectName(QStringLiteral("mamFileStatus"));
            status->setTextFormat(Qt::PlainText);
            status->setTextInteractionFlags(Qt::TextSelectableByMouse);
            status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
            status->setWordWrap(true);
            actions->addWidget(status);
            preview->setFooter(footer);
            // Where the message lets files download by themselves, ask the
            // server what this one is; the card shows the answer.
            if (file.item->isUrlOnly() && file.autoLimit && !file.item->isRemoteChecked()) {
                connect(file.item.data(), &FileSharingItem::remoteChecked, preview, rowRebuilt, Qt::QueuedConnection);
                file.item->checkRemote();
            }

            // A virtualized card can disappear and be recreated during a save.
            // Keep the user-requested transfer separate from playback buffering.
            const auto stateName = QStringLiteral("mamFileSave");
            QPointer<ITEMediaState> transfer = item->findChild<ITEMediaState *>(stateName, Qt::FindDirectChildrenOnly);
            if (!transfer) {
                transfer = new ITEMediaState(item);
                transfer->setObjectName(stateName);
            }
            const QString accountId = file.account;
            const QString rowKey = entry.key;
            const auto refresh = [item, transfer, status, download, open, cancel, reveal, copyPath, indicator] {
                if (!item || !transfer)
                    return;
                const bool active = transfer->downloading();
                const qreal fraction = transfer->downloadProgress();
                const auto path = item->property("_psiSavedFilePath").toString();
                const bool saved = !active && !path.isEmpty() && QFileInfo(path).isFile();
                QString text = transfer->errorString();
                if (active) {
                    indicator->setProgress(fraction);
                    text = fraction >= 1 ? QObject::tr("Saving…")
                        : fraction >= 0 ? QObject::tr("Downloading: %1%").arg(int(fraction * 100))
                        : QObject::tr("Downloading…");
                } else if (text.isEmpty() && (saved || (path.isEmpty() && fraction == 1))) {
                    indicator->setProgress(1, true);
                    if (saved)
                        text = QObject::tr("Saved to %1").arg(path);
                } else {
                    indicator->hide();
                }
                status->setText(text);
                status->setVisible(!text.isEmpty());
                download->setEnabled(!active);
                open->setEnabled(!active);
                cancel->setVisible(active);
                reveal->setEnabled(saved);
                copyPath->setEnabled(saved);
            };
            refresh();
            connect(transfer, &ITEMediaState::changed, preview, [this, refresh, rowKey, status] {
                const auto previous = status->text();
                refresh();
                if (previous == status->text())
                    return;
                const int at = indexOfKey(rowKey);
                if (at >= 0) {
                    const int logical = historySource_.logicalIndex(at);
                    itemsChanged(logical, logical);
                }
            });
            const auto finished = [item, transfer](const QString &path, const QString &error, bool permanent) {
                if (!item || !transfer)
                    return;
                const bool success = error.isEmpty() && QFileInfo(path).isFile();
                if (permanent && success)
                    item->setProperty("_psiSavedFilePath", path);
                transfer->setDownload(false, success ? 1 : -1, error);
            };
            const auto progress = [transfer](qreal fraction) {
                if (transfer)
                    transfer->setDownload(true, fraction);
            };
            const auto started = [progress] { progress(-1); };
            const auto saveAs = [this, accountId, source, finished, progress, started](bool openAfter) {
                auto *opener = mediaOpener_ ? mediaOpener_->forAccount(accountId) : nullptr;
                const auto saved = [finished, openAfter](const QString &path, const QString &error) {
                    finished(path, error, true);
                    if (openAfter && error.isEmpty() && QFileInfo(path).isFile())
                        QDesktopServices::openUrl(QUrl::fromLocalFile(path));
                };
                if (opener && opener->saveAs(source, this, saved, progress))
                    started();
            };
            connect(download, &QToolButton::clicked, this, [saveAs] { saveAs(false); });
            connect(open, &QToolButton::clicked, this,
                    [this, item, accountId, source, finished, progress, started, saveAs] {
                if (!item)
                    return;
                QString existing = item->property("_psiSavedFilePath").toString();
                if (!QFileInfo(existing).isFile() && item->isCached())
                    existing = item->fileName();
                if (QFileInfo(existing).isFile()) {
                    QDesktopServices::openUrl(QUrl::fromLocalFile(existing));
                    return;
                }
                auto *opener = mediaOpener_ ? mediaOpener_->forAccount(accountId) : nullptr;
                if (!opener)
                    return;
                if (MediaDownloadPolicy::needsDestination(item->fileSize().value_or(0))) {
                    saveAs(true);
                    return;
                }
                // A chunked response may only reveal its size during the transfer.
                const auto retry = [chat = QPointer<MamChatWidget>(this), item, saveAs] {
                    if (chat && item)
                        QTimer::singleShot(0, chat, [item, saveAs] {
                            if (item)
                                saveAs(true);
                        });
                };
                auto directory = std::make_shared<QTemporaryDir>(
                    QDir(ApplicationInfo::fileSharingTempDir()).filePath(QStringLiteral("open-XXXXXX")));
                if (!directory->isValid()) {
                    finished({}, tr("Could not create a temporary directory"), false);
                    return;
                }
                const QString fileName = QFileInfo(item->displayName()).fileName();
                const QString path = directory->filePath(fileName.isEmpty() ? QStringLiteral("attachment") : fileName);
                if (opener->saveTo(source, path,
                    [finished, directory](const QString &saved, const QString &error) {
                        finished(saved, error, false);
                        if (error.isEmpty() && QFileInfo(saved).isFile())
                            QDesktopServices::openUrl(QUrl::fromLocalFile(saved));
                    }, progress, retry)) {
                    openedTemporaryFiles_.append(directory);
                    started();
                }
            });
            connect(cancel, &QToolButton::clicked, this, [this, source, accountId] {
                if (auto *opener = mediaOpener_ ? mediaOpener_->forAccount(accountId) : nullptr)
                    opener->cancelSave(source);
            });
            connect(reveal, &QToolButton::clicked, this, [item] {
                if (!item)
                    return;
                const QString path = item->property("_psiSavedFilePath").toString();
                if (QFileInfo(path).isFile())
                    FileUtil::openFolder(path);
            });
            bodyPart->column()->addWidget(preview);
            preview->installEventFilter(this);
            preview->setChildEventFilter(this);
        }
    }
    row->body->setPartEventFilter(this);

    // As in Bubble, each actor sends its entire current set, not an add/remove
    // delta. Chips aggregate actors and toggling a chip updates our own set.
    const QString target = draft ? QString() : reactionKey(entry);
    QMap<QString, QStringList> counts;
    if (reactionsEnabled_ && !draft) {
        for (const auto &event : reactionEvents_.value(target))
            for (const auto &emoji : event.emojis)
                counts[emoji].append(event.local ? tr("Me") : event.nick.isEmpty() ? tr("Contact") : event.nick);
    }
    if (!retracted && !counts.isEmpty()) {
        auto *chips = new QWidget(bodyPart);
        chips->setObjectName(QStringLiteral("mamReactions"));
        auto *strip = new QHBoxLayout(chips);
        strip->setContentsMargins(0, 0, 0, 0);
        strip->setSpacing(4);
        for (auto it = counts.cbegin(); it != counts.cend(); ++it) {
            const auto count = it.value().size();
            auto *chip = new QPushButton(count > 1 ? it.key() + QString::number(count) : it.key(), chips);
            chip->setObjectName(QStringLiteral("mamReactionChip"));
#if QT_VERSION < QT_VERSION_CHECK(6, 9, 0)
            QFont chipFont = chip->font();
            EmojiSupport::applyLegacyFamily(chipFont);
            chip->setFont(chipFont);
#endif
            // MatterLeast's ReactionChipStyle: neutral translucent background,
            // compact font-relative height, small radius and whole-chip target.
            chip->setFixedHeight(qMax(22, fontMetrics().height() + 6));
            chip->setCursor(Qt::PointingHandCursor);
            // Our own reaction uses a light translucent green, as in Telegram,
            // which stays readable on both light and dark themes.
            chip->setStyleSheet(QStringLiteral("QPushButton#mamReactionChip { border: 1px solid rgba(128,128,128,130);"
                                               " border-radius:4px; background:rgba(128,128,128,26); padding:0px 4px; }"
                                               "QPushButton#mamReactionChip:hover { background:rgba(128,128,128,36); }"
                                               "QPushButton#mamReactionChip:checked { border-color:rgba(76,175,80,170);"
                                               " background:rgba(76,175,80,70); }"
                                               "QPushButton#mamReactionChip:checked:hover {"
                                               " background:rgba(76,175,80,95); }"));
            chip->setToolTip(it.value().join(QLatin1Char('\n')));
            chip->setCheckable(true);
            chip->setChecked(
                reactionEvents_.value(target).value(QStringLiteral("self")).emojis.contains(it.key()));
            connect(chip, &QPushButton::clicked, this,
                    [this, target, emoji = it.key()] { toggleReaction(target, emoji); });
            strip->addWidget(chip);
        }
        strip->addStretch();
        bodyPart->column()->addWidget(chips);
    }

    for (const bool forwarded : { true, false }) {
        const auto &quote = forwarded ? mv.forwardedQuote() : mv.reply();
        if (retracted || !quote.isValid())
            continue;
        auto *preview = new MessagePreview(quoteColor_, quoteColor_, bodyPart);
        preview->setLinkColor(palette().color(QPalette::Link));
        preview->setFont(font());
        if (forwarded) {
            // A claimed original sender or ID must never activate an unrelated local message.
            preview->setObjectName(QStringLiteral("mamForwardedQuote"));
            preview->setForwardedContent(quote, plainQuotes_);
            const auto full = ChatTimestamp::full(quote.timestamp);
            preview->setProperty("_psiQuotedAt", quote.timestamp);
            preview->setProperty("_psiQuotedFullTime", full);
            preview->setTimestamp(ChatTimestamp::formatPattern(quote.timestamp, theme_.timestampFormat, timestampMode_),
                                  full);
        } else {
            preview->setObjectName(QStringLiteral("mamReplyPreview"));
            preview->setMediaOpener(mediaOpener_);
            showReply(preview, quote);
            // Navigation can evict the clicked widget. Queue it until the mouse
            // release has completed, and resolve the stable ID again then.
            connect(preview, &MessagePreview::activated, this,
                    [this, quote] { navigateToReply(quote); }, Qt::QueuedConnection);
        }
        connect(preview, &MessagePreview::heightChanged, this, [this, key = entry.key] {
            const int at = indexOfKey(key);
            if (at >= 0) {
                const int logical = historySource_.logicalIndex(at);
                itemsChanged(logical, logical);
            }
        });
        bodyPart->column()->insertWidget(0, preview);
        preview->installEventFilter(this);
        preview->setChildEventFilter(this);
    }

    // In Classic the first strong character often belongs to the author.
    // Determine direction from the rendered body, without inserting control
    // characters that would also end up in copied text.
    if (inText && message && !mv.isEmote()) {
        const auto first = body->document()->begin();
        for (auto it = first.begin(); !it.atEnd(); ++it) {
            const auto fragment = it.fragment();
            if (!fragment.charFormat().anchorHref().startsWith(QLatin1String("addnick://psi/")))
                continue;
            const auto text = first.text().mid(fragment.position() + fragment.length() - first.position());
            QTextBlockFormat format;
            format.setLayoutDirection(text.isRightToLeft() ? Qt::RightToLeft : Qt::LeftToRight);
            QTextCursor(first).mergeBlockFormat(format);
            break;
        }
    }
    if (!message || mv.isEmote()) {
        QTextCursor cursor(body->document());
        cursor.select(QTextCursor::Document);
        QTextBlockFormat format;
        if (mv.type() == MessageView::Status || mv.type() == MessageView::MUCJoin || mv.type() == MessageView::MUCPart)
            format.setLayoutDirection(layoutDirection());
        // The legacy text log keeps notices in the flow, after their icon.
        format.setAlignment(mv.type() == MessageView::Subject || inText
                                || (mv.isEmote() && row->options.emoteAsMessage)
                                ? Qt::AlignLeft : Qt::AlignHCenter);
        cursor.mergeBlockFormat(format);
    }
    // Psi styles its parts first, so that a renderer may refine them.
    applyPartStyle(row, mv);
    renderer_->arrange(canvas, row->info);
    const bool unreadFallback = unreadBoundary && !canvas.wasTaken(NativeChatMessageCanvas::UnreadSeparator);
    const bool dateFallback = dateBoundary && !canvas.wasTaken(NativeChatMessageCanvas::DateSeparator);
    if (unreadFallback || dateFallback) {
        // Keep the renderer's complete layout intact. Unhandled semantic
        // dividers surround it rather than becoming virtual timeline rows.
        QLayout *contentLayout = row->layout();
        QWidget *content = nullptr;
        if (contentLayout) {
            content = new QWidget(row);
            auto policy = QSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
            policy.setHeightForWidth(true);
            content->setSizePolicy(policy);
            content->setLayout(contentLayout);
        }
        auto *column = new QVBoxLayout(row);
        column->setContentsMargins(0, 0, 0, 0);
        column->setSpacing(0);
        if (dateFallback) {
            auto *divider = new QWidget(row);
            divider->setObjectName(QStringLiteral("mamDateDivider"));
            auto *line = new QHBoxLayout(divider);
            line->setContentsMargins(12, 5, 12, 5);
            line->setSpacing(12);
            auto makeRule = [divider]() {
                auto *rule = new QFrame(divider);
                rule->setObjectName(QStringLiteral("mamDateDividerRule"));
                rule->setFrameShape(QFrame::HLine);
                rule->setFrameShadow(QFrame::Plain);
                rule->setForegroundRole(QPalette::Mid);
                return rule;
            };
            line->addWidget(makeRule(), 1);
            line->addWidget(canvas.take(NativeChatMessageCanvas::DateSeparator));
            line->addWidget(makeRule(), 1);
            column->addWidget(divider);
        }
        if (content)
            column->addWidget(content);
        if (unreadFallback)
            column->addWidget(canvas.take(NativeChatMessageCanvas::UnreadSeparator));
    }
    row->setProperty("_psiMamUnreadBoundaryFallback", unreadFallback);
    row->setProperty("_psiMamDateSeparatorFallback", dateFallback);
    canvas.hideUntaken();
    if (!draft) {
        updateRowSelection(row, selectedKeys_.contains(entry.key));
        updateTextSearchHighlight(index, row);
    }
    return row;
}

NativeChatMessageInfo MamChatWidget::messageInfo(const Row &entry) const
{
    const auto &mv = entry.message;
    NativeChatMessageInfo info;
    info.kind = mv.type() == MessageView::Message && !mv.isEmote() ? NativeChatMessageInfo::Message
        : mv.type() == MessageView::Subject       ? NativeChatMessageInfo::Subject
                                                  : NativeChatMessageInfo::Notice;
    info.local     = mv.isLocal();
    info.groupChat = groupChat_;
    info.emote     = mv.isEmote();
    info.alert     = mv.isAlert();
    info.retracted = !mv.isDraft() && isRetracted(entry);
    info.nick      = mv.nick();
    info.time      = mv.dateTime();
    return info;
}

QString MamChatWidget::timestampText(const QDateTime &when, const NativeChatPartOptions &options,
                                     const QDateTime &now, ChatTimestamp::Mode fallback)
{
    return ChatTimestamp::formatPattern(when, options.timeFormat, fallback, now);
}

QString MamChatWidget::displayTime(const QDateTime &when, const QDateTime &now)
{
    return ChatTimestamp::relative(when, now);
}

QString MamChatWidget::fullTimestamp(const QDateTime &when)
{
    return ChatTimestamp::full(when);
}

void MamChatWidget::applyPartStyle(QWidget *rowWidget, const MessageView &message)
{
    auto *row = messageRow(rowWidget);
    if (!row)
        return;
    const NativeChatPartOptions &options = row->options;
    // Keep body weight in sync with font changes without editing rich-text
    // fragments, their links, inline monospace or embedded media objects.
    if (row->body) {
        QFont proseFont = font();
        if (options.boldBody)
            proseFont.setBold(true);
        row->body->synchronizeTextFont(proseFont);
    }
    // Reaction chips have their own stylesheet, so their ButtonText palette
    // can remain resolved against the previous application palette. Refresh
    // it in place, including after the enclosing window is repolished.
    const QPalette chatPalette = palette();
    for (auto *chip : row->findChildren<QPushButton *>(QStringLiteral("mamReactionChip"))) {
        changePartPalette(chip, [&chatPalette](QPalette &colors) {
            for (auto group : { QPalette::Active, QPalette::Inactive, QPalette::Disabled })
                colors.setColor(group, QPalette::ButtonText, chatPalette.color(group, QPalette::Text));
        });
    }
    // Even an uncoloured nickname needs an explicit refresh: a style sheet on
    // the chat window can leave nested labels with their old resolved palette.
    const QColor nickColor = nicknameColorResolver_ ? nicknameColorResolver_(message) : QColor();
    if (options.header == NativeChatPartOptions::HeaderInText) {
        // The time and the nickname are in the message text: recolour them.
        if (!row->body)
            return;
        auto *body = row->body->text();
        const auto [authorColor, timeColor] = inTextHeaderColors(message, options);
        QTextCursor  cursor(body->document());
        for (auto it = body->document()->begin().begin(); !it.atEnd(); ++it) {
            const QTextFragment   fragment = it.fragment();
            const QTextCharFormat current  = fragment.charFormat();
            QColor                color;
            if (current.anchorHref().startsWith(QLatin1String("addnick://psi/")))
                color = authorColor;
            else if (current.anchorNames().contains(QStringLiteral("psi-time")))
                color = timeColor;
            if (!color.isValid() || current.foreground().color() == color)
                continue;
            cursor.setPosition(fragment.position());
            cursor.setPosition(fragment.position() + fragment.length(), QTextCursor::KeepAnchor);
            QTextCharFormat format;
            format.setForeground(color);
            cursor.mergeCharFormat(format);
        }
        return;
    }
    if (auto *author = row->findChild<QLabel *>(QStringLiteral("mamAuthor"))) {
        QFont authorFont = font();
        authorFont.setBold(options.boldAuthor);
        author->setFont(authorFont);
        const QColor direction = message.isLocal() ? sentColor_ : receivedColor_;
        if (!groupChat_ && options.directionColors && direction.isValid())
            setPartTextColor(author, direction);
        else
            setPartTextColor(author, nickColor.isValid() ? nickColor : palette().color(QPalette::Text));
    }
    auto *label = row->findChild<QLabel *>(QStringLiteral("mamTimestamp"));
    auto *noticeClock = row->findChild<QLabel *>(QStringLiteral("mamNoticeHoverTimestamp"));
    if (!label && !noticeClock)
        return;
    // Both clocks use the same theme-specific font and colour options.
    QFont timeFont = font();
    if (!qFuzzyIsNull(options.timePointDelta)) {
        if (timeFont.pointSizeF() > 0)
            timeFont.setPointSizeF(qMax(7.0, timeFont.pointSizeF() + options.timePointDelta));
        else if (timeFont.pixelSize() > 0)
            timeFont.setPixelSize(qMax(9, timeFont.pixelSize() + qRound(options.timePointDelta)));
    }
    QColor color = options.timeInNickColor && nickColor.isValid() ? nickColor : palette().color(QPalette::Text);
    color.setAlpha(qBound(0, options.timeAlpha, 255));
    if (label) {
        label->setFont(timeFont);
        setPartTextColor(label, color);
    }
    if (noticeClock) {
        noticeClock->setFont(timeFont);
        setPartTextColor(noticeClock, color);
    }
    if (!label)
        return;
    // Timestamp marks have no Q_OBJECT, so Qt6's findChild<T>() rejects
    // them; find the sibling QLabels and cast with RTTI instead.
    for (auto *sibling : label->parentWidget()->findChildren<QLabel *>(QString(), Qt::FindDirectChildrenOnly)) {
        if (auto *mark = dynamic_cast<TimestampMark *>(sibling)) {
            setPartTextColor(mark, color);
            mark->setTimestampFont(timeFont);
        }
    }
}

void MamChatWidget::restyleRows()
{
    for (int index : materializedRows()) {
        auto *row = messageRow(rowWidget(index));
        if (!row)
            continue;
        applyPartStyle(row, items_.at(index).message);
        if (row->rendererGeneration == rendererGeneration_)
            renderer_->restyle(row, row->info);
    }
    for (int i = 0; i < liveDrafts_.size(); ++i) replaceItem(draftVisualIndex(i));
}

void MamChatWidget::updateTimestamps(bool forcePreferenceChange)
{
    timestampTimer_->stop();
    // One coalesced timer for the visible timeline, including quoted times.
    // Clock mode also runs once on a settings change, but never schedules a
    // clock tick. Both modes update the existing row rather than replacing it.
    if (!isVisible() || window()->isMinimized())
        return;

    const auto range = knownVisibleRange();
    if (!range.isValid())
        return;
    const auto now = QDateTime::currentDateTime();
    qint64 nextRefresh = std::numeric_limits<int>::max();
    const auto refresh = [this, &now, &nextRefresh, forcePreferenceChange](const QDateTime &when,
                                                        const QString &pattern, const auto &setText) {
        if (!when.isValid())
            return;
        const bool relative = ChatTimestamp::usesRelative(pattern, timestampMode_);
        // Fixed theme clocks are already correct when the row is built.
        // Only relative labels and preference-dependent clocks need updates.
        if (relative || (forcePreferenceChange && pattern.isEmpty()))
            setText(ChatTimestamp::formatPattern(when, pattern, timestampMode_, now));
        if (relative) {
            const auto delay = ChatTimestamp::nextChangeMs(when, now);
            if (delay > 0)
                nextRefresh = qMin(nextRefresh, delay);
        }
    };

    for (int i = range.first; i <= range.last; ++i) {
        auto *row = rowWidget(i);
        if (!row || !row->isVisibleTo(viewport())
            || !QRect(row->mapTo(viewport(), QPoint()), row->size()).intersects(viewport()->rect()))
            continue;
        auto *message = messageRow(row);
        const auto when = items_.at(i).message.dateTime();
        if (message && message->rendererGeneration != rendererGeneration_) {
            // Replacing a row can be deferred until its rich-text layout
            // settles. The old row still owns its previous timestamp format;
            // do not let it restart the relative timer after switching to a
            // fixed-clock theme. Still schedule the next wake-up according to
            // the *new* renderer, including custom per-row formats.
            const auto requested = renderer_->partOptions(messageInfo(items_.at(i)));
            const QString pattern = requested.timeFormat.isEmpty() ? theme_.timestampFormat : requested.timeFormat;
            if (ChatTimestamp::usesRelative(pattern, timestampMode_)) {
                const qint64 delay = ChatTimestamp::nextChangeMs(when, now);
                if (delay > 0)
                    nextRefresh = qMin(nextRefresh, delay);
            }
            // While a replacement is staged the old row remains visible.
            // Refresh its quoted timestamp using the NEW theme's policy.
            for (auto *preview : row->findChildren<MessagePreview *>()) {
                const auto quotedAt = preview->property("_psiQuotedAt").toDateTime();
                if (quotedAt.isValid()) {
                    preview->setTimestamp(ChatTimestamp::formatPattern(quotedAt, theme_.timestampFormat,
                                                                      timestampMode_, now),
                                          preview->property("_psiQuotedFullTime").toString());
                    if (ChatTimestamp::usesRelative(theme_.timestampFormat, timestampMode_)) {
                        const qint64 delay = ChatTimestamp::nextChangeMs(quotedAt, now);
                        if (delay > 0)
                            nextRefresh = qMin(nextRefresh, delay);
                    }
                }
            }
            continue;
        }
        if (message && message->options.header == NativeChatPartOptions::HeaderInText) {
            if (auto *body = row->findChild<ChatMessageText *>(QStringLiteral("mamBody"))) {
                refresh(when, message->options.timeFormat, [body](const QString &value) {
                    QTextDocument *document = body->document();
                    for (auto block = document->begin(); block.isValid(); block = block.next()) {
                        for (auto it = block.begin(); !it.atEnd(); ++it) {
                            const QTextFragment fragment = it.fragment();
                            if (!fragment.charFormat().anchorNames().contains(QStringLiteral("psi-time")))
                                continue;
                            const QString desired = QStringLiteral("[") + value + QStringLiteral("]");
                            // QTextDocument can attach the named psi-time anchor to
                            // only '[' rather than the complete bracketed timestamp.
                            // Replacing that fragment alone duplicates the digits.
                            const QString blockText = block.text();
                            const int offset = fragment.position() - block.position();
                            const int opening = blockText.lastIndexOf(QLatin1Char('['), offset);
                            if (opening < 0 || offset - opening > 3)
                                return;
                            const int closing = blockText.indexOf(QLatin1Char(']'), opening + 1);
                            if (closing < 0 || closing - opening > 96)
                                return;
                            if (blockText.mid(opening, closing - opening + 1) != desired) {
                                QTextCursor cursor(document);
                                cursor.setPosition(block.position() + opening);
                                cursor.setPosition(block.position() + closing + 1, QTextCursor::KeepAnchor);
                                cursor.insertText(desired, fragment.charFormat());
                            }
                            return;
                        }
                    }
                });
            }
        } else if (auto *label = row->findChild<QLabel *>(QStringLiteral("mamTimestamp"))) {
            refresh(when, message ? message->options.timeFormat : QString(), [label](const QString &value) {
                if (label->text() != value)
                    label->setText(value);
            });
        }
        for (auto *preview : row->findChildren<MessagePreview *>()) {
            const auto quoteTime = preview->property("_psiQuotedAt").toDateTime();
            if (!quoteTime.isValid())
                continue;
            refresh(quoteTime, theme_.timestampFormat, [preview](const QString &value) {
                preview->setTimestamp(value, preview->property("_psiQuotedFullTime").toString());
            });
        }
    }
    if (nextRefresh < std::numeric_limits<int>::max())
        timestampTimer_->start(int(nextRefresh));
}

void MamChatWidget::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::ActivationChange && !isActiveWindow())
        setHoveredRow(nullptr);
    if (event->type() == QEvent::StyleChange && !refreshingStyleBackground_)
        styleBackgroundRefreshPending_ = true;
    if (event->type() == QEvent::PaletteChange || event->type() == QEvent::ApplicationPaletteChange
        || event->type() == QEvent::StyleChange)
        schedulePaletteRefresh();
    Mattermost::LongListWidget::changeEvent(event);
    if (event->type() == QEvent::FontChange) {
        measuredMessageHeights_.clear();
        for (int index : materializedRows()) {
            auto *row = rowWidget(index);
            if (!row)
                continue;
            row->setFont(font());
        }
        restyleRows();
        // Invalidate the currently visible painted text as well as geometry.
        // Font changes are not necessarily accompanied by a scrollbar move.
        viewport()->update();
        if (!items_.isEmpty())
            for (int at : materializedRows()) {
                const int logical = historySource_.logicalIndex(at);
                itemsChanged(logical, logical);
            }
    } else if (event->type() == QEvent::PaletteChange) {
        refreshPalette();
        emit paletteChanged();
    }
}

void MamChatWidget::schedulePaletteRefresh()
{
    if (paletteRefreshPending_)
        return;
    paletteRefreshPending_ = true;
    QTimer::singleShot(0, this, [this] {
        paletteRefreshPending_ = false;
        if (styleBackgroundRefreshPending_) {
            styleBackgroundRefreshPending_ = false;
            // Qt does not restore qproperty values when their rules disappear.
            // Clear the background overrides, then let the current QSS set them again.
            const QScopedValueRollback<bool> guard(refreshingStyleBackground_, true);
            styleBackgroundColor_ = QColor();
            styleBackgroundImage_.clear();
            styleBackgroundImageMode_.clear();
            style()->polish(this);
            setHoverHighlightEnabled(styleHoverHighlight_.value_or(theme_.hoverHighlight));
        }
        // TabDlg reapplies its stylesheet on application palette changes.
        // Qt's stylesheet repolish restores cached palettes on existing rows
        // after our synchronous PaletteChange handler has already updated them.
        refreshPalette();
    });
}

void MamChatWidget::refreshPalette()
{
    // With a stylesheet, the viewport need not inherit the configured chat
    // colors. Resolve rows from the chat palette, including custom link colors.
    viewport()->setPalette(logPalette());
    refreshBackgroundImage();
    refreshSelection();
    restyleRows();
    refreshAvatars();
    for (int index : materializedRows())
        if (auto *row = rowWidget(index)) {
            if (auto *preview = row->findChild<MessagePreview *>(QStringLiteral("mamReplyPreview")))
                preview->setLinkColor(palette().color(QPalette::Link));
            if (auto *preview = row->findChild<MessagePreview *>(QStringLiteral("mamForwardedQuote")))
                preview->setLinkColor(palette().color(QPalette::Link));
            for (auto *fileCard : row->findChildren<MessagePreview *>(QStringLiteral("mamFilePreview"))) {
                fileCard->setColors(palette().color(QPalette::Link));
                fileCard->setLinkColor(palette().color(QPalette::Link));
            }
        }
}

void MamChatWidget::setTimestampMode(ChatTimestamp::Mode mode)
{
    if (timestampMode_ == mode)
        return;
    timestampMode_ = mode;
    // Keep per-theme overrides; only the inherited preference needs
    // a one-off absolute/relative switch.
    updateTimestamps(true);
}

void MamChatWidget::setReactionsEnabled(bool enabled)
{
    if (reactionsEnabled_ == enabled)
        return;
    reactionsEnabled_ = enabled;
    hideMessageActions();
    measuredMessageHeights_.clear();
    for (int index : materializedRows())
        replaceRow(index);
}

void MamChatWidget::setTheme(const NativeChatTheme &theme, bool plainQuotes, bool classicSelection)
{
    if (!textEdges_.isEmpty())
        cancelMessageSelection();
    classicSelection_ = classicSelection;
    if (plainQuotes_ != plainQuotes) {
        plainQuotes_ = plainQuotes;
        emit plainQuotesChanged(plainQuotes);
    }
    measuredMessageHeights_.clear();
    theme_ = theme;
    // Each theme owns its renderer. Description-only themes create the
    // standard JSON renderer here, without special cases in the widget.
    ownedRenderer_ = theme_.renderer();
    renderer_ = ownedRenderer_.get();
    ++rendererGeneration_;
    applyLogLook();
    for (int index : materializedRows())
        replaceRow(index);
    for (int i = 0; i < liveDrafts_.size(); ++i) replaceItem(draftVisualIndex(i));
    updateTimestamps();
}

std::pair<QColor, QColor> MamChatWidget::inTextHeaderColors(const MessageView &message,
                                                            const NativeChatPartOptions &options) const
{
    // As in the legacy text log: in a group chat the nickname colour, in a
    // conversation the colour of sent or received messages for the time and
    // the nickname together.
    if (!groupChat_ && options.directionColors) {
        const QColor direction = message.isLocal() ? sentColor_ : receivedColor_;
        if (direction.isValid())
            return { direction, direction };
    }
    const QColor nickColor = nicknameColorResolver_ ? nicknameColorResolver_(message) : QColor();
    QColor       timeColor
        = options.timeInNickColor && nickColor.isValid() ? nickColor : palette().color(QPalette::Text);
    timeColor.setAlpha(qBound(0, options.timeAlpha, 255));
    return { nickColor.isValid() ? nickColor : palette().color(QPalette::Text), timeColor };
}

void MamChatWidget::setDirectionColors(const QColor &sent, const QColor &received)
{
    if (sentColor_ == sent && receivedColor_ == received)
        return;
    sentColor_     = sent;
    receivedColor_ = received;
    restyleRows();
}

void MamChatWidget::setMessageIconsEnabled(bool enabled)
{
    if (messageIcons_ == enabled)
        return;
    messageIcons_ = enabled;
    for (int index : materializedRows())
        replaceRow(index);
}

QColor MamChatWidget::backgroundColor() const
{
    return styleBackgroundColor_.isValid() ? styleBackgroundColor_ : theme_.background;
}

QString MamChatWidget::backgroundImageMode() const
{
    return backgroundImageMode_ == NativeChatTheme::Scale ? QStringLiteral("scale") : QStringLiteral("tile");
}

void MamChatWidget::setStyleHoverHighlight(bool enabled)
{
    styleHoverHighlight_ = enabled;
    if (!refreshingStyleBackground_)
        setHoverHighlightEnabled(enabled);
}

void MamChatWidget::setStyleBackgroundColor(const QColor &color)
{
    styleBackgroundColor_ = color;
    if (!refreshingStyleBackground_)
        applyLogLook();
}

void MamChatWidget::setStyleBackgroundImage(const QString &path)
{
    styleBackgroundImage_ = path.trimmed();
    if (!refreshingStyleBackground_)
        applyLogLook();
}

void MamChatWidget::setStyleBackgroundImageMode(const QString &mode)
{
    styleBackgroundImageMode_ = mode.trimmed().toLower();
    if (!refreshingStyleBackground_)
        applyLogLook();
}

void MamChatWidget::applyLogLook()
{
    setHoverHighlightEnabled(styleHoverHighlight_.value_or(theme_.hoverHighlight));
    refreshPalette();
    viewport()->update();
}

void MamChatWidget::refreshBackgroundImage()
{
    const bool paletteTile = theme_.backgroundImageMode == NativeChatTheme::PaletteTile;
    const bool useDefault = styleBackgroundImage_.isEmpty();
    const bool tintImage = paletteTile && useDefault && !styleBackgroundColor_.isValid();
    QString path = useDefault ? (paletteTile && !tintImage ? QString() : theme_.backgroundImage)
                              : styleBackgroundImage_;
    // Style sheets may pass url(...) or a quoted string through unparsed.
    if (path.startsWith(QLatin1String("url("), Qt::CaseInsensitive) && path.endsWith(QLatin1Char(')')))
        path = path.mid(4, path.size() - 5).trimmed();
    if (path.size() >= 2 && (path.startsWith(QLatin1Char('"')) || path.startsWith(QLatin1Char('\''))))
        path = path.mid(1, path.size() - 2);
    if (path.compare(QLatin1String("none"), Qt::CaseInsensitive) == 0)
        path.clear();
    QColor tint;
    if (tintImage) {
        tint = viewport()->palette().color(QPalette::Text);
        tint.setAlphaF(0.16);
    }
    const qreal ratio = tint.isValid() ? viewport()->devicePixelRatioF() : 1.0;
    if (path != backgroundImagePath_ || tint != backgroundImageTint_
        || (tint.isValid() && !backgroundImage_.isNull() && backgroundImage_.devicePixelRatio() != ratio)) {
        backgroundImagePath_ = path;
        backgroundImageTint_ = tint;
        backgroundImage_ = QPixmap();
        scaledBackground_ = QPixmap();
        if (!path.isEmpty() && tint.isValid()) {
            // Share the rasterized tile across chats; regenerate only for a new
            // palette or screen scale. The original SVG supplies the alpha mask.
            const QString key = QStringLiteral("psi-chat-tile:%1:%2:%3")
                                    .arg(path, QString::number(tint.rgba()), QString::number(ratio));
            if (!QPixmapCache::find(key, &backgroundImage_)) {
                QSvgRenderer svg(path);
                if (svg.isValid()) {
                    backgroundImage_ = QPixmap(svg.defaultSize() * ratio);
                    backgroundImage_.fill(Qt::transparent);
                    {
                        QPainter painter(&backgroundImage_);
                        svg.render(&painter);
                        painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
                        painter.fillRect(backgroundImage_.rect(), tint);
                    }
                    backgroundImage_.setDevicePixelRatio(ratio);
                    QPixmapCache::insert(key, backgroundImage_);
                }
            }
        } else if (!path.isEmpty()) {
            backgroundImage_ = QPixmap(path);
        }
    }
    backgroundImageMode_ = styleBackgroundImageMode_ == QLatin1String("scale")
            || (styleBackgroundImageMode_ != QLatin1String("tile") && theme_.backgroundImageMode == NativeChatTheme::Scale)
        ? NativeChatTheme::Scale : NativeChatTheme::Tile;
    viewport()->update();
}

QColor MamChatWidget::hoverHighlightOverlayColor() const
{
    // The text colour, nearly transparent: a light shade on any background,
    // also over a background image.
    QColor color = viewport()->palette().color(QPalette::Text);
    color.setAlphaF(0.12);
    return color;
}

QPalette MamChatWidget::logPalette() const
{
    QPalette colors = palette();
    const QColor background = backgroundColor();
    if (background.isValid()) {
        colors.setColor(QPalette::Base, background);
        colors.setColor(QPalette::Window, background);
    }
    return colors;
}

void MamChatWidget::paintEvent(QPaintEvent *event)
{
    if (backgroundImageTint_.isValid() && !backgroundImage_.isNull()
        && backgroundImage_.devicePixelRatio() != viewport()->devicePixelRatioF())
        refreshBackgroundImage();
    if (!backgroundImage_.isNull()) {
        // Fixed behind the scrolling messages.
        QPainter painter(viewport());
        // A soft sage wash for the default light wallpaper only. Keep the
        // message palette and explicitly configured chat backgrounds intact.
        const QColor base = viewport()->palette().color(QPalette::Base);
        if (backgroundImageTint_.isValid() && base.lightness() >= 128
            && base == QApplication::palette().color(QPalette::Base))
            painter.fillRect(viewport()->rect(), QColor(217, 232, 201, 180));
        if (backgroundImageMode_ == NativeChatTheme::Scale) {
            const qreal ratio  = viewport()->devicePixelRatioF();
            const QSize target = viewport()->size() * ratio;
            if (scaledBackground_.size() != target && !target.isEmpty()) {
                // Cover the log, keeping the aspect ratio, and centre the crop.
                const QPixmap scaled
                    = backgroundImage_.scaled(target, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
                scaledBackground_ = scaled.copy((scaled.width() - target.width()) / 2,
                                                (scaled.height() - target.height()) / 2, target.width(),
                                                target.height());
                scaledBackground_.setDevicePixelRatio(ratio);
            }
            painter.drawPixmap(0, 0, scaledBackground_);
        } else {
            painter.drawTiledPixmap(viewport()->rect(), backgroundImage_);
        }
    }
    Mattermost::LongListWidget::paintEvent(event);
}

void MamChatWidget::setNicknameColorResolver(std::function<QColor(const MessageView &)> resolver)
{
    nicknameColorResolver_ = std::move(resolver);
    refreshNicknameColors();
}

void MamChatWidget::refreshNicknameColors() { restyleRows(); }

void MamChatWidget::setAvatarResolver(std::function<QPixmap(const MessageView &)> resolver,
                                      std::function<QString()> localName)
{
    avatarResolver_  = std::move(resolver);
    localAvatarName_ = std::move(localName);
    refreshAvatars();
}

void MamChatWidget::updateAvatar(QLabel *label, const MessageView &message)
{
    const auto source = avatarResolver_ ? avatarResolver_(message) : QPixmap();
    const int  size   = label->width();
    const auto ratio  = devicePixelRatioF();
    QPixmap    picture(qRound(size * ratio), qRound(size * ratio));
    picture.setDevicePixelRatio(ratio);
    picture.fill(Qt::transparent);
    QPainter painter(&picture);
    painter.setRenderHint(QPainter::Antialiasing);
    QPainterPath clip;
    clip.addRoundedRect(QRectF(0, 0, size, size), 6, 6);
    painter.setClipPath(clip);
    if (source.isNull()) {
        // Rows can be materialized while the window is inactive or disabled.
        painter.fillRect(QRect(0, 0, size, size), palette().brush(QPalette::Active, QPalette::Highlight));
        painter.setPen(palette().color(QPalette::Active, QPalette::HighlightedText));
        QFont initial = font();
        initial.setPixelSize(qMax(12, size / 2));
        painter.setFont(initial);
        QString nick = message.nick().trimmed();
        // Keep room identities separate from the account's personal nickname.
        if (message.isLocal() && localAvatarName_ && (!groupChat_ || nick.isEmpty())) {
            const auto local = localAvatarName_().trimmed();
            if (!local.isEmpty())
                nick = local;
        }
        if (nick.isEmpty())
            nick = message.isLocal() ? tr("Me") : tr("Message");
        QTextBoundaryFinder boundaries(QTextBoundaryFinder::Grapheme, nick);
        painter.drawText(QRect(0, 0, size, size), Qt::AlignCenter, nick.left(boundaries.toNextBoundary()).toUpper());
    } else {
        const auto  scaled = source.scaled(picture.size(), Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        const QRect crop((scaled.width() - picture.width()) / 2, (scaled.height() - picture.height()) / 2,
                         picture.width(), picture.height());
        painter.drawPixmap(QRect(0, 0, size, size), scaled, crop);
    }
    painter.end();
    label->setPixmap(picture);
}

QSet<QString> MamChatWidget::visibleAvatarNicks() const
{
    QSet<QString> nicks;
    if (!isVisible() || window()->isMinimized())
        return nicks;
    const auto range = knownVisibleRange();
    if (!range.isValid())
        return nicks;
    for (int i = range.first; i <= range.last; ++i) {
        const auto *row = rowWidget(i);
        const auto *avatar = row ? row->findChild<QLabel *>(QStringLiteral("mamAvatar")) : nullptr;
        if (avatar && avatar->isVisibleTo(viewport())
            && QRect(avatar->mapTo(viewport(), QPoint()), avatar->size()).intersects(viewport()->rect()))
            nicks.insert(items_.at(i).message.nick());
    }
    return nicks;
}

void MamChatWidget::refreshAvatars()
{
    for (int i : materializedRows()) {
        if (auto *row = rowWidget(i))
            if (auto *avatar = row->findChild<QLabel *>(QStringLiteral("mamAvatar")))
                updateAvatar(avatar, items_.at(i).message);
    }
}

bool MamChatWidget::hasHistoryKey(const QString &key) const
{
    return sourceAliases_.contains(key) || historySource_.indexOfKey(key) >= 0;
}

int MamChatWidget::indexOfKey(const QString &key) const
{
    if (key.isEmpty())
        return -1;
    return historySource_.knownIndex(historySource_.indexOfKey(sourceAliases_.value(key, key)));
}

QFrame *MamChatWidget::eventRow(QObject *target) const
{
    QWidget *child = qobject_cast<QWidget *>(target);
    while (child && child != viewport()) {
        if (auto *frame = qobject_cast<QFrame *>(child)) {
            if (frame->objectName() == QLatin1String("mamMessageRow"))
                return frame;
        }
        child = child->parentWidget();
    }
    return nullptr;
}

void MamChatWidget::selectMessageRange(int first, int last)
{
    selectRange(first, last, {});
}

void MamChatWidget::selectRange(int first, int last, QHash<QString, TextEdge> edges)
{
    if (first < 0 || last < 0 || first >= items_.size() || last >= items_.size())
        return;
    if (first > last)
        qSwap(first, last);
    textEdges_ = std::move(edges);
    selectedKeys_.clear();
    for (int i = first; i <= last; ++i)
        selectedKeys_.insert(items_.at(i).key);
    refreshSelection();
}

void MamChatWidget::setMessageSelected(int index, bool selected)
{
    if (index < 0 || index >= items_.size())
        return;
    textEdges_.clear();
    const QString &key = items_.at(index).key;
    if (selected)
        selectedKeys_.insert(key);
    else
        selectedKeys_.remove(key);
    refreshSelection();
}

void MamChatWidget::cancelMessageSelection()
{
    if (selectedKeys_.isEmpty() && !selectionToolbar_->isVisible())
        return;
    textEdges_.clear();
    selectedKeys_.clear();
    selectionAnchorKey_.clear();
    finishDragSelection();
    refreshSelection();
}

void MamChatWidget::setFindBarOpen(bool open)
{
    findBarOpen_ = open;
    updateEscapeFilter();
}

void MamChatWidget::updateEscapeFilter()
{
    const bool active = isVisible() && (!selectedKeys_.isEmpty() || findBarOpen_);
    if (active && !escapeFilter_)
        escapeFilter_ = std::make_unique<EscapeFilter>(*this);
    if (escapeFilter_)
        escapeFilter_->setActive(active);
}

void MamChatWidget::refreshVisibleUnreadState()
{
    refreshUnreadEdgeBadge();
}

void MamChatWidget::refreshUnreadEdgeBadge(bool synchronized)
{
    // This is a presentation count based on Psi's existing unread boundary,
    // not a new network read marker. A window that is not active must not
    // silently consume unread messages merely because geometry changes.
    const int boundary = indexOfKey(unreadBoundaryKey_);
    const bool hasBoundary = unreadBoundaryAtStart_ || boundary >= 0;
    if (hasBoundary && isVisible() && window()->isActiveWindow()) {
        const auto visible = knownVisibleRange();
        const int seen = indexOfKey(unreadReadProgressKey_);
        if (visible.isValid() && visible.last > qMax(boundary, seen))
            unreadReadProgressKey_ = items_.at(visible.last).key;
    }

    int count = 0;
    if (hasBoundary) {
        if (unreadCountsDirty_) {
            unreadIncomingPrefix_.clear();
            unreadCountsDirty_ = false;
        }
        if (unreadIncomingPrefix_.isEmpty())
            unreadIncomingPrefix_.append(0);
        for (int at = unreadIncomingPrefix_.size() - 1; at < items_.size(); ++at) {
            const auto &message = items_.at(at).message;
            unreadIncomingPrefix_.append(unreadIncomingPrefix_.constLast()
                + (message.type() == MessageView::Message && !message.isLocal() ? 1 : 0));
        }
        const int seen = indexOfKey(unreadReadProgressKey_);
        const int from = qBound(0, qMax(boundary, seen) + 1, items_.size());
        count = unreadIncomingPrefix_.constLast() - unreadIncomingPrefix_.at(from);
    }
    if (unreadIncomingCount_ != count) {
        unreadIncomingCount_ = count;
        emit unreadIncomingCountChanged(count);
    }
    // A partially visible final message is not equivalent to having read
    // the room to the end. Preserve the tray dot until the actual bottom.
    const bool atActiveEnd = isVisible() && window()->isActiveWindow() && isAtEnd();
    const bool pendingTail = !items_.isEmpty() && !atActiveEnd && (count > 0 || (!synchronized && unreadTailPending_));
    if (pendingTail != unreadTailPending_) {
        unreadTailPending_ = pendingTail;
        emit unreadTailChanged(pendingTail);
    }
    const QString label = count > 0 ? QString::number(count) : QString();
    if (property("mattermostOverlayBottomBadgeText").toString() != label)
        setProperty("mattermostOverlayBottomBadgeText", label);
}

void MamChatWidget::markUnreadBoundary()
{
    if (historyBrowserMode_)
        return;
    const bool atStart = items_.isEmpty();
    const QString next = atStart ? QString() : items_.last().key;
    if (next == unreadBoundaryKey_ && unreadBoundaryAtStart_ == atStart)
        return;
    const int previousIndex = indexOfKey(unreadBoundaryKey_);
    unreadBoundaryAtStart_ = atStart;
    unreadBoundaryKey_ = next;
    unreadReadProgressKey_ = next;
    // A renderer may put the separator into its layout, not just paint it.
    // Rebuild affected materialized rows so the part appears or disappears.
    if (previousIndex >= 0 && rowWidget(previousIndex))
        replaceRow(previousIndex);
    const int nextIndex = indexOfKey(unreadBoundaryKey_);
    if (nextIndex >= 0 && rowWidget(nextIndex))
        replaceRow(nextIndex);
    refreshUnreadEdgeBadge();
}

bool MamChatWidget::copyCurrentTextSelection()
{
    if (!selectedKeys_.isEmpty()) {
        copySelectedMessages();
        return true;
    }
    // Only resident widgets have text selections; the model itself handles
    // whole-message selection even after a row has been evicted.
    for (int i : materializedRows()) {
        QWidget *row = rowWidget(i);
        if (!row)
            continue;
        for (auto *text : row->findChildren<QTextEdit *>()) {
            if (text->textCursor().hasSelection()) {
                text->copy();
                return true;
            }
        }
        for (auto *code : row->findChildren<QPlainTextEdit *>()) {
            if (code->textCursor().hasSelection()) {
                code->copy();
                return true;
            }
        }
        for (auto *label : row->findChildren<QLabel *>()) {
            if (label->hasSelectedText()) {
                QApplication::clipboard()->setText(label->selectedText());
                return true;
            }
        }
    }
    return false;
}

void MamChatWidget::copySelectedMessages()
{
    if (selectedKeys_.isEmpty() || restoringSelection_)
        return;
    auto copy = std::make_shared<SelectionCopy>();
    copy->generation = historyGeneration_;
    copy->selectionRevision = selectionRevision_;
    bool needsRead = false;
    for (const auto &row : items_) {
        if (!selectedKeys_.contains(row.key))
            continue;
        copy->keys.append(row.key);
        needsRead |= row.payloadEvicted;
    }
    if (needsRead) {
        restoringSelection_ = true;
        continueSelectionCopy(copy);
        return;
    }
    for (const auto &key : copy->keys)
        copy->append(copiedMessage(items_.at(indexOfKey(key))));
    finishSelectionCopy(*copy);
}

void MamChatWidget::finishSelectionCopy(const SelectionCopy &copy)
{
    if (copy.text.isEmpty())
        return;
    QApplication::clipboard()->setText(copy.text);
    if (copy.selectionRevision == selectionRevision_)
        cancelMessageSelection();
}

bool MamChatWidget::canRetractMessage(const Row &row) const
{
    if (historyBrowserMode_ || row.message.type() != MessageView::Message || isRetracted(row))
        return false;
    if (row.message.isLocal())
        return !retractionTarget(row.message).isEmpty();
    return groupChat_ && moderationAllowed_ && moderationAllowed_() && !row.message.roomStanzaId().isEmpty();
}

bool MamChatWidget::canRetractSelectedMessages() const
{
    if (!textEdges_.isEmpty())
        return false;
    for (const auto &row : items_)
        if (selectedKeys_.contains(row.key) && canRetractMessage(row))
            return true;
    return false;
}

void MamChatWidget::retractMessage(const QString &key)
{
    const int at = indexOfKey(key);
    if (at < 0 || !canRetractMessage(items_.at(at)))
        return;
    const auto message = items_.at(at).message;
    if (!message.isLocal()) {
        emit moderatedRetractionRequested(message.roomStanzaId());
        return; // Wait for an authenticated moderation event from the room.
    }
    const QString id = retractionTarget(message);
    emit outgoingMessageRetraction(id);
    MessageView event(MessageView::MessageRetraction);
    event.setLocal(true);
    event.setNick(message.nick());
    event.setMucAuthor(message.mucAuthor());
    event.setRetractionId(id);
    appendMessage(event);
    hideMessageActions();
}

void MamChatWidget::refreshRetractionActions()
{
    hideMessageActions();
    if (auto *retract = selectionToolbar_->findChild<QPushButton *>(QStringLiteral("mamRetractSelected")))
        retract->setEnabled(canRetractSelectedMessages());
}

void MamChatWidget::retractSelectedMessages()
{
    if (!textEdges_.isEmpty())
        return;
    QStringList keys;
    for (const auto &row : items_)
        if (selectedKeys_.contains(row.key) && canRetractMessage(row))
            keys.append(row.key);
    for (const auto &key : std::as_const(keys))
        retractMessage(key);
    if (!keys.isEmpty())
        cancelMessageSelection();
}

void MamChatWidget::applyModeratedRetraction(const QString &roomStanzaId)
{
    if (!groupChat_ || roomStanzaId.isEmpty() || moderatedRetractions_.contains(roomStanzaId))
        return;
    moderatedRetractions_.insert(roomStanzaId);
    for (int i = 0; i < items_.size(); ++i) {
        if (items_.at(i).message.roomStanzaId() != roomStanzaId)
            continue;
        searchPlainTextCache_.remove(items_.at(i).key);
        replaceRow(i);
    }
    refreshReplyPreviews(true);
    refreshSelection();
}

bool MamChatWidget::canDeleteMessageLocally(const Row &row) const
{
    return localDeletionEnabled_ && !groupChat_ && row.message.type() == MessageView::Message
        && (row.message.historyId() > 0 || (!historyBrowserMode_ && !row.message.messageId().isEmpty()));
}

bool MamChatWidget::canDeleteSelectedMessagesLocally() const
{
    if (!textEdges_.isEmpty())
        return false;
    bool found = false;
    for (const auto &row : items_) {
        if (!selectedKeys_.contains(row.key) || row.message.type() != MessageView::Message)
            continue;
        if (!canDeleteMessageLocally(row))
            return false;
        found = true;
    }
    return found;
}

void MamChatWidget::deleteSelectedMessagesLocally()
{
    if (!canDeleteSelectedMessagesLocally())
        return;
    // A deletion notification can change the model and clear the selection.
    // Collect all targets before dispatching any requests.
    QList<MessageView> messages;
    for (const auto &row : items_)
        if (selectedKeys_.contains(row.key) && canDeleteMessageLocally(row))
            messages.append(row.message);
    if (historyBrowserMode_) {
        QList<qint64> ids;
        for (const auto &message : std::as_const(messages))
            ids.append(message.historyId());
        emit deleteHistoryMessagesRequested(ids);
        return; // Preserve selection if the user cancels or the transaction fails.
    }
    for (const auto &message : std::as_const(messages))
        emit deleteMessageLocallyRequested(message.historyId(), message.messageId(), message.isLocal());
    cancelMessageSelection();
}

QString MamChatWidget::richMessage(const Row &row) const
{
    const auto &message = row.message;
    if (isRetracted(row))
        return tr("Message retracted");
    // Without its own quote: that is shown as the row's reply preview.
    QString rich = message.hasReplyFallback() ? message.replyFormattedText() : message.formattedText();
    // XEP-0245 is a presentation rule, not a wire transformation. MessageView
    // has already stripped "/me " but retains isEmote(); restore the sender
    // prefix for the native widget log, just as the legacy ChatView did.
    if (message.isEmote()) {
        const QString actor = message.nick().isEmpty() ? (message.isLocal() ? tr("Me") : tr("Contact")) : message.nick();
        rich                = QStringLiteral("*") + actor.toHtmlEscaped() + QStringLiteral(" ") + rich;
    }
    if (!message.formattedUserText().isEmpty())
        rich += (rich.isEmpty() ? QString() : QStringLiteral(" — ")) + message.formattedUserText();
    return rich;
}

QString MamChatWidget::plainMessage(const Row &row, bool forwarding) const
{
    QTextDocument document;
    // Preserve /me and the source text without inserting a private roster alias or display styling.
    const auto &message = row.message;
    if (forwarding && !message.forwardSource().isNull())
        return message.forwardSource();
    const auto rich = forwarding ? (message.hasReplyFallback() ? message.replyFormattedText() : message.text())
                                 : richMessage(row);
    PsiRichText::setText(&document, rich);
    auto text = PsiRichText::convertToPlainText(&document).trimmed();
    const auto &forwarded = row.message.forwardedQuote();
    if (forwarded.isValid() && !isRetracted(row)) {
        QString quoted = forwarded.text;
        quoted.replace(QLatin1Char('\n'), QStringLiteral("\n> "));
        text = forwarded.author + QStringLiteral("\n> ") + quoted
            + (text.isEmpty() ? QString() : QLatin1Char('\n') + text);
    }
    return text;
}

QString MamChatWidget::copiedMessage(const Row &row) const
{
    const auto   &message = row.message;
    const QString nick    = message.nick().isEmpty() ? (message.isLocal() ? tr("Me") : tr("Message")) : message.nick();
    const auto edge = textEdges_.constFind(row.key);
    if (edge != textEdges_.cend())
        return edge->revision == row.payloadRevision && !isRetracted(row) ? edge->text : QString();
    QString line;
    if (message.dateTime().isValid())
        line = message.dateTime().toLocalTime().toString(QStringLiteral("[yyyy-MM-dd HH:mm] "));
    if (message.type() == MessageView::Message && (!message.isEmote() || isRetracted(row)))
        line += QStringLiteral("<") + nick + QStringLiteral("> ");
    return line + plainMessage(row);
}

void MamChatWidget::showReply(MessagePreview *preview, const ChatReply &reply) const
{
    // An XEP-0461 fallback has no authoritative time. Resolve the actual
    // source message whenever possible; otherwise use local composer context.
    QString   author = reply.author;
    QString   html;
    QDateTime when = reply.timestamp;
    const bool resolved = resolveReply(reply, author, html, when);
    if (!resolved)
        html = reply.text.isEmpty() ? tr("Referenced message is not available locally").toHtmlEscaped()
                                    : TextUtil::linkify(TextUtil::plain2rich(reply.text));
    preview->setProperty("replyResolved", resolved);
    preview->setActivatable(resolved || replyTargetIndex(reply) >= 0);
    if (plainQuotes_) {
        QString text = reply.text;
        if (resolved) {
            QTextDocument document;
            PsiRichText::setText(&document, html);
            text = PsiRichText::convertToPlainText(&document).trimmed();
        }
        preview->setContent(author, text.isEmpty() ? tr("Referenced message is not available locally") : text, true);
    } else {
        preview->setRichContent(author, html, true);
    }
    const QString full = ChatTimestamp::full(when);
    preview->setProperty("_psiQuotedAt", when);
    preview->setProperty("_psiQuotedFullTime", full);
    preview->setTimestamp(ChatTimestamp::formatPattern(when, theme_.timestampFormat, timestampMode_), full);
}

int MamChatWidget::replyTargetIndex(const ChatReply &reply) const
{
    if (!reply.hasReference())
        return -1;
    const auto matches = messageIdRows_.equal_range(reply.id);
    int match = -1;
    for (auto it = matches.first; it != matches.second; ++it) {
        const auto &row = items_.at(*it);
        if (!PsiMam::isReplyTarget(reply.id, reply.to, groupChat_,
                                   { row.message.userId(), reactionTarget(row.message),
                                     row.hasStanzaId(reply.id) ? QSet<QString> { reply.id } : QSet<QString>() }))
            continue;
        if (match >= 0)
            return -1;
        match = *it;
    }
    return match;
}

bool MamChatWidget::replyReferencesLocalMessage(const ChatReply &reply) const
{
    if (!reply.hasReference())
        return false;
    const int at = replyTargetIndex(reply);
    return at >= 0 && items_.at(at).message.isLocal();
}

bool MamChatWidget::resolveReply(const ChatReply &reply, QString &author, QString &html, QDateTime &when) const
{
    const int at = replyTargetIndex(reply);
    if (at < 0 || items_.at(at).payloadEvicted)
        return false;
    author = items_.at(at).message.nick();
    html   = richMessage(items_.at(at));
    when   = items_.at(at).message.dateTime();
    return true;
}

void MamChatWidget::navigateToReply(const ChatReply &reply)
{
    const int at = replyTargetIndex(reply);
    if (at < 0)
        return; // Not loaded (or ambiguous): never jump to an unrelated row.
    const int logical = historySource_.logicalIndex(at);
    if (logical < 0)
        return;
    scrollToIndex(logical, Alignment::Center);
    lockViewportToItem(logical, Alignment::Center, 1500);
}

void MamChatWidget::refreshReplyPreviews(bool force)
{
    for (const int index : materializedRows()) {
        auto *row = rowWidget(index);
        auto *preview = row ? row->findChild<MessagePreview *>(QStringLiteral("mamReplyPreview")) : nullptr;
        if (!preview || (!force && preview->property("replyResolved").toBool()))
            continue;
        if (replyTargetIndex(items_.at(index).message.reply()) >= 0)
            showReply(preview, items_.at(index).message.reply());
    }
}

// Image objects from SIMS have share: IDs instead of a public URL. Resolve
// their owning account using the original markup; no cross-account ID lookup.
static FileSharingItem *sharedImageItem(const QTextImageFormat &format,
                                        const QString &messageHtml,
                                        FileSharingDeviceOpener *mediaOpener)
{
    const QUrl source(format.name());
    if (source.scheme() != QLatin1String("share") || !mediaOpener)
        return nullptr;

    const QString id = source.path();
    static const QRegularExpression tagRx(QStringLiteral(R"(<share\s+([^<>]*?)/>)"));
    static const QRegularExpression attrRx(QStringLiteral(R"attr((id|account)\s*=\s*"([^"]*)")attr"));
    auto tags = tagRx.globalMatch(messageHtml);
    while (tags.hasNext()) {
        const auto tag = tags.next();
        QString tagId, account;
        auto attrs = attrRx.globalMatch(tag.captured(1));
        while (attrs.hasNext()) {
            const auto attr = attrs.next();
            if (attr.captured(1) == QLatin1String("id"))
                tagId = attr.captured(2);
            else if (attr.captured(1) == QLatin1String("account"))
                account = attr.captured(2);
        }
        if (tagId == id) {
            auto *opener = mediaOpener->forAccount(account);
            auto *item = opener ? opener->sharedItem(id) : nullptr;
            if (item && item->mimeType().startsWith(QLatin1String("image/")))
                return item;
        }
    }
    return nullptr;
}

static QString httpImageLink(const QTextImageFormat &format, const QString &messageHtml,
                             FileSharingDeviceOpener *mediaOpener)
{
    QUrl url(format.name());
    if (url.scheme() == QLatin1String("share")) {
        auto *item = sharedImageItem(format, messageHtml, mediaOpener);
        url = item ? item->simpleSource() : QUrl();
    }
    if (!url.isValid() || url.host().isEmpty()
        || (url.scheme() != QLatin1String("http") && url.scheme() != QLatin1String("https")))
        return {};
    return url.toString(QUrl::FullyEncoded);
}

struct FullImage {
    QImage           image;
    QString          fileName;
};

static FullImage fullImage(const QTextImageFormat &format, const QString &messageHtml,
                           ChatMessageText *body, FileSharingDeviceOpener *mediaOpener)
{
    FullImage result;
    if (auto *item = sharedImageItem(format, messageHtml, mediaOpener)) {
        // Use the cached original when available. The chat's inline resource
        // is commonly just a downscaled 640x480 preview.
        const QString path = item->fileName();
        if (!path.isEmpty() && QFileInfo(path).isFile()) {
            result.fileName = path;
            QImageReader reader(path);
            reader.setAutoTransform(true);
            QImage original = reader.read();
            if (!original.isNull()) {
                result.image = original;
                return result;
            }
        }
        if (result.fileName.isEmpty())
            result.fileName = item->displayName();
    }
    const QVariant value = body->document()->resource(QTextDocument::ImageResource, QUrl(format.name()));
    result.image = value.value<QImage>();
    if (result.image.isNull())
        result.image = value.value<QPixmap>().toImage();
    if (result.fileName.isEmpty()) {
        const QUrl url(format.name());
        if (url.isLocalFile())
            result.fileName = url.toLocalFile();
    }
    return result;
}

void MamChatWidget::openMediaViewer(const QImage &image, const QString &name, const QString &sourceId)
{
    if (mediaOpenHandler_)
        mediaOpenHandler_(image, name, sourceId, 0, false);
    else
        MediaViewer::showImage(image, name);
}

namespace {
// The character cell under the pointer. cursorForPosition() alone is not
// enough: a click next to a selection maps to the nearest boundary position,
// and a click below the last line must not quote the selection.
template <typename TextEdit>
bool pointInCharacterCell(const TextEdit *edit, const QPoint &point, int position)
{
    QTextDocument *document = edit->document();
    if (position < 0 || position >= document->characterCount() - 1)
        return false;
    const QChar ch = document->characterAt(position);
    if (ch == QChar::ParagraphSeparator || ch == QChar::LineSeparator)
        return false;

    QTextCursor cursor(document);
    cursor.setPosition(position);
    const QRect first = edit->cursorRect(cursor);
    cursor.setPosition(position + 1);
    const QRect second = edit->cursorRect(cursor);
    const int   left   = qMin(first.left(), second.left());
    const int   right  = qMax(first.left(), second.left());
    const int   top    = qMin(first.top(), second.top());
    const int   bottom = qMax(first.bottom(), second.bottom());
    return point.x() >= left && point.x() < right && point.y() >= top && point.y() <= bottom;
}

// True when the context menu was opened over selected text. Qt keeps the
// selection when a context menu is opened, so a right click on the padding of
// the same text widget must not be mistaken for a click on the selection.
template <typename TextEdit> bool contextMenuInsideSelection(const TextEdit *edit, const QPoint &globalPosition)
{
    const QTextCursor selection = edit->textCursor();
    if (!selection.hasSelection())
        return false;

    const QPoint point = edit->viewport()->mapFromGlobal(globalPosition);
    const int    at    = edit->cursorForPosition(point).position();
    const int    start = selection.selectionStart();
    const int    end   = selection.selectionEnd();
    if (at < start || at > end)
        return false;

    // cursorForPosition() returns an insertion point, which may be on either
    // side of the character under the pointer. Check both adjacent characters.
    return (at > start && pointInCharacterCell(edit, point, at - 1))
        || (at < end && pointInCharacterCell(edit, point, at));
}

// QTextCursor::selectedText() uses paragraph separators for line breaks.
QString selectedPlainText(const QTextCursor &cursor)
{
    QString text = cursor.selectedText();
    text.replace(QChar::ParagraphSeparator, QLatin1Char('\n'));
    text.replace(QChar::LineSeparator, QLatin1Char('\n'));
    return text;
}
}

QMenu *MamChatWidget::createSelectionContextMenu()
{
    auto *menu = new QMenu(this);
    menu->setObjectName(QStringLiteral("mamMessageContextMenu"));
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->setToolTipsVisible(true);
    auto *copy = menu->addAction(tr("Copy selected messages"));
    copy->setObjectName(QStringLiteral("mamCopySelectedMessages"));
    connect(copy, &QAction::triggered, this, &MamChatWidget::copySelectedMessages);
    if (localDeletionEnabled_ && !groupChat_) {
        auto *remove = menu->addAction(tr("Delete locally"));
        remove->setObjectName(QStringLiteral("mamDeleteSelectedMessagesLocally"));
        remove->setToolTip(tr("Remove selected messages from this device. Cached files are kept."));
        remove->setEnabled(canDeleteSelectedMessagesLocally());
        connect(remove, &QAction::triggered, this, &MamChatWidget::deleteSelectedMessagesLocally);
    }
    if (!historyBrowserMode_) {
        auto *retract = menu->addAction(tr("Retract messages"));
        retract->setObjectName(QStringLiteral("mamRetractSelectedMessages"));
        retract->setToolTip(tr("Only eligible messages will be retracted. Other selected messages are left unchanged."));
        retract->setEnabled(canRetractSelectedMessages());
        connect(retract, &QAction::triggered, this, &MamChatWidget::retractSelectedMessages);
    }
    menu->addSeparator();
    auto *cancel = menu->addAction(tr("Clear selection"));
    cancel->setObjectName(QStringLiteral("mamClearMessageSelection"));
    connect(cancel, &QAction::triggered, this, &MamChatWidget::cancelMessageSelection);
    return menu;
}

QMenu *MamChatWidget::createMessageContextMenu(const QString &key, QWidget *target, const QPoint &globalPosition)
{
    const int at = indexOfKey(key);
    if (at < 0 || items_.at(at).message.type() != MessageView::Message)
        return nullptr;
    auto *menu = new QMenu(this);
    menu->setObjectName(QStringLiteral("mamMessageContextMenu"));
    menu->setToolTipsVisible(true);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    auto *row = rowWidget(at);
    auto *messageBody = rowBody(row);
    QPointer<ChatMessageText> body = messageBody ? messageBody->text() : nullptr;
    QPointer<QTextEdit> selectedTextView = body.data();
    QPointer<QPlainTextEdit> selectedCodeView;
    QPointer<QLabel> selectedLabel = qobject_cast<QLabel *>(target);
    for (auto *child = target; child && child != row; child = child->parentWidget()) {
        if (auto *code = qobject_cast<QPlainTextEdit *>(child)) {
            selectedCodeView = code;
            break;
        }
        if (auto *text = qobject_cast<QTextEdit *>(child)) {
            selectedTextView = text;
            break;
        }
    }
    const auto textWidgetClicked
        = [target](const auto *widget) { return widget && (target == widget || target == widget->viewport()); };
    // A context menu opened over a text selection quotes only that fragment.
    QString selectedQuoteText;
    if (messageBody) {
        if (selectedCodeView && messageBody->isAncestorOf(selectedCodeView.data())
            && textWidgetClicked(selectedCodeView.data())
            && contextMenuInsideSelection(selectedCodeView.data(), globalPosition)) {
            selectedQuoteText = selectedPlainText(selectedCodeView->textCursor());
        } else if (selectedTextView && messageBody->isAncestorOf(selectedTextView.data())
                   && textWidgetClicked(selectedTextView.data())
                   && contextMenuInsideSelection(selectedTextView.data(), globalPosition)) {
            if (auto *psiText = qobject_cast<PsiTextView *>(selectedTextView.data()))
                selectedQuoteText = psiText->getPlainText();
            else
                selectedQuoteText = selectedPlainText(selectedTextView->textCursor());
        }
    }
    const bool quoteSelection = !selectedQuoteText.trimmed().isEmpty();
    auto      *copy           = menu->addAction(tr("Copy"));
    copy->setObjectName(QStringLiteral("mamCopyMessage"));
    connect(copy, &QAction::triggered, this, [this, key, selectedTextView, selectedCodeView, selectedLabel] {
        if (selectedLabel && selectedLabel->hasSelectedText())
            QApplication::clipboard()->setText(selectedLabel->selectedText());
        else if (selectedCodeView && selectedCodeView->textCursor().hasSelection())
            selectedCodeView->copy();
        else if (selectedTextView && selectedTextView->textCursor().hasSelection())
            selectedTextView->copy();
        else {
            const int at = indexOfKey(key);
            if (at >= 0)
                QApplication::clipboard()->setText(copiedMessage(items_.at(at)));
        }
    });
    if (!historyBrowserMode_) {
        auto *quote = menu->addAction(tr("Quote"));
        quote->setObjectName(QStringLiteral("mamQuoteMessage"));
        // A private MUC message may have only an archive ID. Without a reply
        // target, applyMessageReply() sends the quote as ordinary body text.
        const auto &entry = items_.at(at);
        quote->setEnabled(!isRetracted(entry) && (quoteSelection || !reactionTarget(entry.message).isEmpty()
                                                  || !plainMessage(entry).isEmpty()));
        connect(quote, &QAction::triggered, this, [this, key, quoteSelection, selectedQuoteText] {
            const int at = indexOfKey(key);
            if (at < 0 || isRetracted(items_.at(at)))
                return;
            if (quoteSelection) {
                // XEP-0461 can only reference a whole message, so a fragment is
                // sent as plain XEP-0393 text without a reply reference.
                emit quoteTextRequested(selectedQuoteText);
                return;
            }
            const auto &message = items_.at(at).message;
            emit replyRequested({reactionTarget(message), message.userId(), message.nick(), plainMessage(items_.at(at)),
                                 message.dateTime(), message.thread()});
        });
        if (items_.at(at).message.isLocal() && !items_.at(at).message.messageId().isEmpty()
            && !isRetracted(items_.at(at))) {
            auto *edit = menu->addAction(tr("Edit message"));
            edit->setObjectName(QStringLiteral("mamEditMessage"));
            connect(edit, &QAction::triggered, this, [this, key] {
                const int index = indexOfKey(key);
                if (index < 0 || isRetracted(items_.at(index)))
                    return;
                const auto &message = items_.at(index).message;
                if (message.isLocal() && !message.messageId().isEmpty())
                    emit editMessageRequested(message.messageId(), plainMessage(items_.at(index)));
            });
        }
        if (canRetractMessage(items_.at(at))) {
            auto *retract = menu->addAction(tr("Retract message"));
            retract->setObjectName(QStringLiteral("mamRetractContextMessage"));
            connect(retract, &QAction::triggered, this, [this, key] { retractMessage(key); });
        }
    }
    if (canDeleteMessageLocally(items_.at(at))) {
        auto *remove = menu->addAction(tr("Delete locally"));
        remove->setObjectName(QStringLiteral("mamDeleteLocally"));
        remove->setToolTip(tr("Remove this message from this device. Cached files are kept."));
        connect(remove, &QAction::triggered, this, [this, key] {
            const int at = indexOfKey(key);
            if (at < 0 || !canDeleteMessageLocally(items_.at(at)))
                return;
            const auto message = items_.at(at).message;
            if (historyBrowserMode_)
                emit deleteHistoryMessagesRequested({ message.historyId() });
            else
                emit deleteMessageLocallyRequested(message.historyId(), message.messageId(), message.isLocal());
        });
    }
    auto *select = menu->addAction(tr("Select message"));
    select->setObjectName(QStringLiteral("mamSelectMessage"));
    select->setCheckable(true);
    select->setChecked(selectedKeys_.contains(key));
    connect(select, &QAction::triggered, this, [this, key](bool selected) {
        const int at = indexOfKey(key);
        if (at >= 0)
            setMessageSelected(at, selected);
    });
    if (historyBrowserMode_ && historyContextEnabled_ && !items_.at(at).message.archiveId().isEmpty()) {
        auto *context = menu->addAction(tr("Show surrounding messages"));
        connect(context, &QAction::triggered, this, [this, key] {
            const int at = indexOfKey(key);
            if (at >= 0)
                emit historyContextRequested(items_.at(at).message);
        });
    }
    if (!historyBrowserMode_) {
        auto *forward = menu->addAction(tr("Forward"));
        forward->setObjectName(QStringLiteral("mamForwardMessage"));
        const auto &source = items_.at(at);
        const auto current = [guard = QPointer<MamChatWidget>(this), generation = historyGeneration_,
                              key, revision = source.payloadRevision, author = source.message.userId(),
                              fingerprint = source.payloadEvicted ? source.evictedTextHash : historyTextHash(source.message)] {
            const int index = guard ? guard->deliveryIndex(generation, key, revision) : -1;
            if (index < 0)
                return false;
            const auto &row = guard->items_.at(index);
            return !guard->isRetracted(row) && row.message.userId() == author
                && (!row.message.forwardFiles() || (row.message.isSecurityKnown() && !row.message.isEncrypted()))
                && (row.payloadEvicted ? row.evictedTextHash : historyTextHash(row.message)) == fingerprint;
        };
        const bool available = source.payloadEvicted || !plainMessage(source, true).trimmed().isEmpty()
            || (source.message.forwardFiles() && source.message.isSecurityKnown() && !source.message.isEncrypted());
        forward->setEnabled(current() && available);
        if (!available)
            forward->setToolTip(tr("Forwarding is unavailable for this message or attachment."));
        connect(forward, &QAction::triggered, this, [this, key, current] {
            restorePayloadBatch({ key }, [this, key, current](bool ok) {
                const int index = indexOfKey(key);
                if (!ok || index < 0 || !current() || items_.at(index).payloadEvicted) {
                    QToolTip::showText(QCursor::pos(), tr("Message changed or unavailable. Select it again."), this);
                    return;
                }
                const auto &row = items_.at(index);
                const auto &message = row.message;
                const auto file = message.forwardFiles();
                if (file && (!message.isSecurityKnown() || message.isEncrypted()))
                    return;
                const auto text = file ? (file->caption.isEmpty() ? file->items.first().name : file->caption) : plainMessage(row, true);
                if (text.trimmed().isEmpty()) {
                    QToolTip::showText(QCursor::pos(), tr("This message cannot be forwarded safely as text."), this);
                    return;
                }
                emit forwardMessageRequested({ message.messageId(), message.userId(), text, message.dateTime(),
                                               message.isLocal(), current, message.stylingDisabled(),
                                               message.forwardStyles(), file });
            });
        });
    }
    // A file card may contain labels, a status line, or control buttons. Walk
    // up from the clicked child so right-clicking any part gets the same pair
    // of file actions, without changing the message's ordinary context menu.
    for (auto *child = target; child && child != row; child = child->parentWidget()) {
        if (child->objectName() != QLatin1String("mamFilePreview"))
            continue;
        QList<QAction *> fileActions;
        for (auto *action : child->actions())
            if (action->isEnabled() && action->isVisible())
                fileActions.append(action);
        if (!fileActions.isEmpty()) {
            menu->addSeparator();
            menu->addActions(fileActions);
        }
        break;
    }
    // A code fence can split the message into several independent text views.
    if (auto *prose = qobject_cast<ChatMessageText *>(selectedTextView.data());
        prose && textWidgetClicked(prose)) {
        const QPoint point = prose->viewport()->mapFromGlobal(globalPosition);
        const auto object = prose->objectAt(point);
        const bool audio = object && object->hasProperty(PsiTextView::AudioLink);
        const auto property = audio ? PsiTextView::AudioLink : PsiTextView::VideoLink;
        const auto mediaLink = object ? object->stringProperty(property) : QString();
        // Save through the account that owns the attachment, even for a
        // public URL. This preserves original bytes (including animated GIFs).
        const auto source = object ? object->property(PsiTextView::MediaSource).toUrl() : QUrl();
        const bool shared = source.scheme() == QLatin1String("share") && mediaOpener_;
        if (shared) {
            menu->addSeparator();
            auto *save = menu->addAction(tr("Save as..."));
            save->setObjectName(QStringLiteral("mamSaveMedia"));
            connect(save, &QAction::triggered, this, [this, source] {
                const auto account = QUrlQuery(source).queryItemValue(QStringLiteral("account"));
                auto *opener = mediaOpener_ ? mediaOpener_->forAccount(account) : nullptr;
                if (!opener)
                    return;
                opener->saveAs(source, this, [guard = QPointer<MamChatWidget>(this)](const QString &, const QString &error) {
                    if (guard && !error.isEmpty())
                        QMessageBox::warning(guard, tr("Save as..."), error.toHtmlEscaped());
                });
            });
        }
        if (!mediaLink.isEmpty()) {
            if (!shared)
                menu->addSeparator();
            auto *copy = menu->addAction(tr("Copy link address"));
            copy->setObjectName(audio ? QStringLiteral("mamCopyAudioLink") : QStringLiteral("mamCopyVideoLink"));
            connect(copy, &QAction::triggered, this, [mediaLink] { QApplication::clipboard()->setText(mediaLink); });
        } else if (object && object->isImageFormat()) {
            const auto image = object->toImageFormat();
            const auto &message = items_.at(at).message;
            const QString html = message.hasReplyFallback() ? message.replyFormattedText() : message.formattedText();
            const FullImage full = fullImage(image, html, prose, mediaOpener_);
            const QString link = httpImageLink(image, html, mediaOpener_);
            if (!full.image.isNull() || !link.isEmpty()) {
                if (!shared)
                    menu->addSeparator();
                if (!shared && !full.image.isNull()) {
                    auto *save = menu->addAction(tr("Save image as..."));
                    save->setObjectName(QStringLiteral("mamSaveImage"));
                    connect(save, &QAction::triggered, this,
                            [this, full] { MediaViewer::saveImage(this, full.image, full.fileName); });
                }
                if (!full.image.isNull()) {
                    auto *copyImage = menu->addAction(tr("Copy image"));
                    copyImage->setObjectName(QStringLiteral("mamCopyImage"));
                    connect(copyImage, &QAction::triggered, this,
                            [image = full.image] { QApplication::clipboard()->setImage(image); });
                    auto *viewImage = menu->addAction(tr("View image"));
                    viewImage->setObjectName(QStringLiteral("mamViewImage"));
                    connect(viewImage, &QAction::triggered, this, [this, full, name = image.name()] {
                        const QUrl source(name);
                        openMediaViewer(full.image, full.fileName,
                                        source.scheme() == QLatin1String("share") ? source.path() : QString());
                    });
                }
                if (!link.isEmpty()) {
                    auto *openLink = menu->addAction(tr("Open in browser"));
                    openLink->setObjectName(QStringLiteral("mamOpenImageLink"));
                    connect(openLink, &QAction::triggered, this, [link] { QDesktopServices::openUrl(QUrl(link)); });
                    auto *copyImageLink = menu->addAction(tr("Copy image link"));
                    copyImageLink->setObjectName(QStringLiteral("mamCopyImageLink"));
                    connect(copyImageLink, &QAction::triggered, this,
                            [link] { QApplication::clipboard()->setText(link); });
                }
            }
        } else {
            const QString link = prose->anchorAt(point);
            if (!link.isEmpty()) {
                menu->addSeparator();
                connect(menu->addAction(tr("Open link")), &QAction::triggered, this,
                        [link] { URLObject::getInstance()->popupAction(link); });
                const QString address = URLObject::targetAddress(link);
                if (!address.isEmpty()) {
                    const auto scheme = QUrl(link).scheme();
                    const bool email = scheme == QLatin1String("mailto") || scheme == QLatin1String("x-psi-atstyle");
                    auto *copyAddress = menu->addAction(email ? tr("Copy email address") : tr("Copy JID"));
                    copyAddress->setObjectName(QStringLiteral("mamCopyAddress"));
                    connect(copyAddress, &QAction::triggered, this,
                            [address] { QApplication::clipboard()->setText(address); });
                }
                auto *copyLink = menu->addAction(tr("Copy link address"));
                copyLink->setObjectName(QStringLiteral("mamCopyLink"));
                connect(copyLink, &QAction::triggered, this, [link] { QApplication::clipboard()->setText(link); });
            }
        }
    }
    return menu;
}

void MamChatWidget::setInformationalColor(const QColor &color)
{
    informationalColor_ = color;
    refreshSelection();
}

void MamChatWidget::setBubbleColors(const QColor &incoming, const QColor &outgoing)
{
    if (incomingFill_ == incoming && outgoingFill_ == outgoing)
        return;
    incomingFill_ = incoming;
    outgoingFill_ = outgoing;
    refreshSelection();
    viewport()->update();
}

void MamChatWidget::setQuoteColor(const QColor &color)
{
    quoteColor_ = color;
    for (int index : materializedRows())
        if (auto *row = rowWidget(index)) {
            if (auto *preview = row->findChild<MessagePreview *>(QStringLiteral("mamReplyPreview")))
                preview->setColors(color, color);
            if (auto *preview = row->findChild<MessagePreview *>(QStringLiteral("mamForwardedQuote")))
                preview->setColors(color, color);
            if (auto *body = rowBody(row))
                body->setQuoteColor(color);
        }
}

void MamChatWidget::updateRowSelection(QFrame *row, bool selected)
{
    const bool selecting = !selectedKeys_.isEmpty();
    if (auto *check = row->findChild<QCheckBox *>(QStringLiteral("mamMessageSelection"))) {
        const QSignalBlocker blocker(check);
        check->setChecked(selected);
        check->setVisible(selecting && !check->property("_psiMamUnplaced").toBool());
    }
    updateRowPalette(row, selected);
    if (auto *author = row->findChild<QLabel *>(QStringLiteral("mamAuthor"))) {
        author->setTextInteractionFlags(selecting ? Qt::NoTextInteraction : Qt::TextSelectableByMouse);
        if (selecting)
            author->setSelection(0, 0);
    }
    if (auto *body = rowBody(row))
        for (auto *prose : body->prose()) {
            prose->setWholeMessageSelectionMode(selecting);
            // Keep the timeline's filter ahead of the scroll area's viewport filter.
            prose->viewport()->installEventFilter(this);
        }
}

void MamChatWidget::setHoveredNoticeTimestamp(QFrame *row)
{
    if (hoveredNoticeTimestampRow_ == row)
        return;
    const auto animate = [](QFrame *target, qreal end) {
        if (!target)
            return;
        auto *label = target->findChild<QLabel *>(QStringLiteral("mamNoticeHoverTimestamp"));
        if (!label)
            return;
        auto *effect = qobject_cast<QGraphicsOpacityEffect *>(label->graphicsEffect());
        auto *fade = label->findChild<QPropertyAnimation *>(QStringLiteral("mamNoticeTimestampFade"));
        if (!effect || !fade)
            return;
        fade->stop();
        fade->setStartValue(effect->opacity());
        fade->setEndValue(end);
        fade->start();
    };
    animate(hoveredNoticeTimestampRow_, 0.0);
    hoveredNoticeTimestampRow_ = row;
    animate(row, 1.0);
}

void MamChatWidget::setHoveredRow(QFrame *row)
{
    auto *previous = qobject_cast<QFrame *>(hoverHighlightOverrideWidget());
    if (previous == row)
        return;
    setHoverHighlightOverride(row);
    for (auto *changed : { previous, row })
        if (changed)
            updateRowPalette(changed, selectedKeys_.contains(changed->property("_psiMamRowKey").toString()));
}

void MamChatWidget::updateRowPalette(QFrame *row, bool selected)
{
    selected = selected && !textEdges_.contains(row->property("_psiMamRowKey").toString());
    const QColor base    = viewport()->palette().color(QPalette::Base);
    const QColor accent  = viewport()->palette().color(QPalette::Highlight);
    const QColor surface = selected
        ? QColor((base.red() * 3 + accent.red()) / 4, (base.green() * 3 + accent.green()) / 4,
                 (base.blue() * 3 + accent.blue()) / 4)
        : (hoverHighlightOverrideWidget() == row ? hoverHighlightSurfaceColor() : base);
    QPalette     palette = viewport()->palette();
    palette.setColor(QPalette::Window, surface);
    palette.setColor(QPalette::Base, surface); // QTextDocument's surface, too.
    row->setProperty("psiIncomingFill", selected || !incomingFill_.isValid() ? QVariant() : QVariant(incomingFill_));
    row->setProperty("psiOutgoingFill", selected || !outgoingFill_.isValid() ? QVariant() : QVariant(outgoingFill_));
    row->setPalette(palette);
    // Rows are transparent: the hover tint is painted under them, over the
    // log's background or image. Only a selected row paints its surface.
    row->setAutoFillBackground(selected);
    if (auto *date = row->findChild<QLabel *>(QStringLiteral("mamDateSeparator"))) {
        // Standard dividers use the informational color; a renderer may choose
        // another foreground role (e.g. highlighted text for Bubble's date badge).
        changePartPalette(date, [&](QPalette &datePalette) {
            datePalette = palette;
            datePalette.setColor(QPalette::Text,
                                 informationalColor_.isValid() ? informationalColor_ : palette.color(QPalette::Text));
        });
    }
    if (auto *content = rowBody(row)) {
        auto    *body        = content->text();
        QPalette textPalette = palette;
        auto    *message     = messageRow(row);
        if (message && message->bodyTextColor.isValid())
            textPalette.setColor(QPalette::Text, message->bodyTextColor);
        else if (row->property("_psiMamInformational").toBool())
            textPalette.setColor(QPalette::Text,
                                 informationalColor_.isValid() ? informationalColor_ : palette.color(QPalette::Link));
        // Hover and selection change only the surface: keep that cheap, and
        // keep any style sheet colours of the body. Other changes are new
        // defaults under the style sheet.
        QPalette defaults = textPalette;
        defaults.setColor(QPalette::Window, base);
        defaults.setColor(QPalette::Base, base);
        if (message && message->bodyDefaults && *message->bodyDefaults == defaults) {
            QPalette current = body->palette();
            current.setColor(QPalette::Window, surface);
            current.setColor(QPalette::Base, surface);
            body->setPalette(current);
        } else {
            if (message)
                message->bodyDefaults = defaults;
            changePartPalette(body, [&textPalette](QPalette &colors) { colors = textPalette; });
        }
        // Split fenced code leaves ordinary prose in independent text views.
        // Give every segment the same palette and selection affordances.
        for (auto *segment : content->prose())
            if (segment != body)
                changePartPalette(segment, [&textPalette](QPalette &colors) { colors = textPalette; });
    }
    row->update();
}

void MamChatWidget::refreshSelection()
{
    ++selectionRevision_;
    updateEscapeFilter();
    // Only paint materialized rows. Selection itself is stored independently
    // and automatically applied by createItemWidget after virtualization.
    const auto range = materializedRange();
    if (range.isValid()) {
        for (int i = range.first; i <= range.last; ++i) {
            auto *row = qobject_cast<QFrame *>(rowWidget(i));
            if (!row || row->objectName() != QLatin1String("mamMessageRow"))
                continue;
            updateRowSelection(row, selectedKeys_.contains(items_.at(i).key));
            if (classicSelection_ || !textEdges_.isEmpty())
                updateTextSearchHighlight(i, row);
        }
    }
    if (auto *shortcut = findChild<QShortcut *>(QStringLiteral("mamCopyShortcut")))
        shortcut->setEnabled(!selectedKeys_.isEmpty());
    if (selectedKeys_.isEmpty()) {
        selectionToolbar_->hide();
        return;
    }
    if (auto *remove = selectionToolbar_->findChild<QPushButton *>(QStringLiteral("mamDeleteSelectedLocally"))) {
        remove->setVisible(localDeletionEnabled_ && !groupChat_);
        remove->setEnabled(canDeleteSelectedMessagesLocally());
    }
    if (auto *retract = selectionToolbar_->findChild<QPushButton *>(QStringLiteral("mamRetractSelected"))) {
        retract->setVisible(!historyBrowserMode_);
        retract->setEnabled(canRetractSelectedMessages());
    }
    selectionCountLabel_->setText(tr("%1 selected").arg(selectedKeys_.size()));
    positionSelectionToolbar();
    selectionToolbar_->show();
    selectionToolbar_->raise();
}

void MamChatWidget::positionSelectionToolbar()
{
    if (!selectionToolbar_)
        return;
    selectionToolbar_->adjustSize();
    selectionToolbar_->move(qMax(8, (viewport()->width() - selectionToolbar_->width()) / 2), 8);
}

void MamChatWidget::resizeEvent(QResizeEvent *event)
{
    rangeDemandAllowed_ = false;
    Mattermost::LongListWidget::resizeEvent(event);
    // The first layout pass may run while the room is still hidden; restoring
    // its old geometric anchor must never cancel the initial at-end intent.
    if (followingInitialTail_ && !items_.isEmpty())
        scrollToEnd();
    positionSelectionToolbar();
    scheduleInitialHistoryFillCheck();
}

void MamChatWidget::showEvent(QShowEvent *event)
{
    Mattermost::LongListWidget::showEvent(event);
    updateEscapeFilter();
    if (archiveRangeActive_ && archiveRangePaused_) {
        archiveRangePaused_ = false;
        emit archiveRangeRequested(activeArchiveRange_);
    }
    // Revisit after Qt has measured the splitter/viewport on first display.
    // Any intervening user scroll has already released the initial tail.
    QTimer::singleShot(0, this, [this] {
        if (followingInitialTail_ && !items_.isEmpty())
            scrollToEnd();
        scheduleInitialHistoryFillCheck();
        updateTimestamps();
        refreshUnreadEdgeBadge();
    });
}

void MamChatWidget::hideEvent(QHideEvent *event)
{
    if (escapeFilter_)
        escapeFilter_->setActive(false);
    setHoveredRow(nullptr);
    setHoveredNoticeTimestamp(nullptr);
    timestampTimer_->stop();
    rangeDemandAllowed_ = false;
    Mattermost::LongListWidget::hideEvent(event);
}

bool MamChatWidget::event(QEvent *event)
{
    if (event->type() == QEvent::WindowDeactivate) {
        // Windows can still report an active window during this transition.
        setHoveredRow(nullptr);
        clearItemHover();
    }
    return Mattermost::LongListWidget::event(event);
}

bool MamChatWidget::eventFilter(QObject *target, QEvent *event)
{
    if (event->type() == QEvent::Enter
        && Mattermost::OverlayScrollBarManager::isEdgeNavigationExclusion(target)) {
        // A navigation control owns this whole invisible halo. Drop the
        // floating toolbar immediately, before it can capture an arrow click.
        hideMessageActions();
        setHoveredRow(nullptr);
        return false;
    }
    if (target == viewport() && selectingByDrag_ && QWidget::mouseGrabber() == viewport()) {
        // Whole-message drag selection owns the pointer (see updateDragSelection).
        auto *mouse = static_cast<QMouseEvent *>(event);
        if (event->type() == QEvent::MouseMove) {
            if (event->spontaneous() && !mouse->buttons().testFlag(Qt::LeftButton)
                && !QGuiApplication::mouseButtons().testFlag(Qt::LeftButton))
                finishDragSelection(); // The release was lost; do not keep selecting.
            else
                updateDragSelection(mouse->pos());
            return true;
        }
        if (event->type() == QEvent::MouseButtonRelease && mouse->button() == Qt::LeftButton) {
            finishDragSelection();
            return true;
        }
        if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonDblClick)
            return true;
    }
    if (event->type() == QEvent::ContextMenu) {
        if (!selectedKeys_.isEmpty() && (target == viewport() || eventRow(target))) {
            auto *context = static_cast<QContextMenuEvent *>(event);
            hideMessageActions();
            createSelectionContextMenu()->popup(context->globalPos());
            context->accept();
            return true;
        }
        if (auto *row = eventRow(target)) {
            auto *context = static_cast<QContextMenuEvent *>(event);
            for (auto *child = qobject_cast<QWidget *>(target); groupChat_ && child && child != row;
                 child = child->parentWidget()) {
                if (child->objectName() == QLatin1String("mamAuthor") || child->objectName() == QLatin1String("mamAvatar")) {
                    const int at = indexOfKey(row->property("_psiMamRowKey").toString());
                    if (at >= 0)
                        emit contactMenuRequested(items_.at(at).message.nick(), context->globalPos());
                    context->accept();
                    return true;
                }
            }
            if (auto *menu = createMessageContextMenu(row->property("_psiMamRowKey").toString(),
                                                     qobject_cast<QWidget *>(target), context->globalPos())) {
                hideMessageActions();
                menu->popup(context->globalPos());
                context->accept();
                return true;
            }
        }
    }
    if (event->type() == QEvent::MouseButtonPress) {
        pressedImageBody_.clear();
        auto *widget = qobject_cast<QWidget *>(target);
        auto *body = widget ? qobject_cast<ChatMessageText *>(widget->parentWidget()) : nullptr;
        if (body && widget == body->viewport() && selectedKeys_.isEmpty()) {
            auto *mouse = static_cast<QMouseEvent *>(event);
            if (mouse->button() == Qt::LeftButton && mouse->modifiers() == Qt::NoModifier
                && body->imageAt(mouse->pos())) {
                pressedImageBody_ = body;
                pressedImagePoint_ = mouse->pos();
            }
        }
    }
    // A Leave from a row can be just a handoff to the floating actions. The
    // viewport encloses the complete hover session, including that overlay.
    if (target == viewport() && (event->type() == QEvent::Enter || event->type() == QEvent::Leave)) {
        setHoveredRow(nullptr);
        setHoveredNoticeTimestamp(nullptr);
    }
    // LongListWidget asks the signal-blocked bar to resolve viewport wheel
    // deltas. Those gestures already reach userScrollStep, including at an edge.
    // Only direct scrollbar input needs this fallback.
    if (target == verticalScrollBar() && !target->signalsBlocked()) {
        // A scrollbar at zero cannot emit valueChanged; Qt may even omit
        // actionTriggered for an outward user action that clamps to zero.
        // Observe actual input, do not intercept it or react to geometry.
        bool upward = false, downward = false;
        if (event->type() == QEvent::Wheel) {
            auto *wheel = static_cast<QWheelEvent *>(event);
            const int delta = wheel->pixelDelta().y() != 0 ? wheel->pixelDelta().y() : wheel->angleDelta().y();
            upward = delta > 0;
            downward = delta < 0;
        } else if (event->type() == QEvent::KeyPress) {
            const int key = static_cast<QKeyEvent *>(event)->key();
            upward = key == Qt::Key_Up || key == Qt::Key_PageUp || key == Qt::Key_Home;
            downward = key == Qt::Key_Down || key == Qt::Key_PageDown || key == Qt::Key_End;
        }
        if (upward || (downward && historyBrowserMode_)) {
            const quint64 serial = historyRequestSerial_;
            const auto visible = visibleRange();
            const bool atEdge = upward
                ? verticalScrollBar()->value() == verticalScrollBar()->minimum() || (visible.isValid() && visible.first <= 1)
                : verticalScrollBar()->value() == verticalScrollBar()->maximum() || (visible.isValid() && visible.last >= itemCount() - 2);
            QTimer::singleShot(0, this, [this, serial, atEdge, upward] {
                if (historyRequestSerial_ != serial || !atEdge)
                    return;
                if (upward)
                    requestOlderMessages("scrollbar-input");
                else
                    requestNewerMessages();
            });
        }
    }
    auto      *widget  = qobject_cast<QWidget *>(target);
    const bool hover   = event->type() == QEvent::Enter || event->type() == QEvent::Leave;
    const bool inQuick = hover && widget && (widget == quickReactions_ || quickReactions_->isAncestorOf(widget));
    const bool inActions = hover && widget && (widget == messageActions_ || messageActions_->isAncestorOf(widget));
    if (event->type() == QEvent::Enter) {
        // The toolbar and all of its children share the row's hover session,
        // including the react button and the expanding quick-reaction slot.
        if (inActions) {
            actionHideTimer_->stop();
            if (actionsFade_->state() == QAbstractAnimation::Running && actionsFade_->endValue().toReal() <= 0.0) {
                actionsFade_->stop();
                actionsFade_->setStartValue(actionsOpacity_->opacity());
                actionsFade_->setEndValue(1.0);
                actionsFade_->start();
            }
        }
        if (target == chooseReaction_)
            setQuickReactionsExpanded(true);
        else if (inQuick)
            quickHideTimer_->stop();
        else if (!inActions) {
            if (auto *row = eventRow(target)) {
                setHoveredNoticeTimestamp(row);
                if (isHoverHighlightEnabled())
                    setHoveredRow(row);
                showMessageActions(row);
            }
        }
    } else if (event->type() == QEvent::Leave) {
        if (target == chooseReaction_ || inQuick)
            quickHideTimer_->start();
        // Leaving a text viewport/label for row padding is still inside the
        // message. Only the enclosing row or toolbar can start dismissal.
        if (target == messageActions_ || target == eventRow(target)) {
            if (target == eventRow(target))
                setHoveredNoticeTimestamp(nullptr);
            actionHideTimer_->start();
        }
    } else if (event->type() == QEvent::MouseButtonRelease && target == chooseReaction_) {
        // Do not change the toolbar geometry between the press and release
        // of the react button, or QAbstractButton may not emit clicked().
        QTimer::singleShot(0, this, [this] { setQuickReactionsExpanded(false); });
    }

    bool inPreview = false;
    if (event
        && (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseMove
            || event->type() == QEvent::MouseButtonRelease)) {
        if (QFrame *row = eventRow(target)) {
            // Excerpts have independent text selection. Do not turn dragging
            // inside a quote into whole-message selection in the outer list.
            for (auto *child = qobject_cast<QWidget *>(target); child && child != row; child = child->parentWidget())
                inPreview = inPreview || qobject_cast<MessagePreview *>(child);
            auto         *mouse = static_cast<QMouseEvent *>(event);
            const QString key   = row->property("_psiMamRowKey").toString();
            const int     index = indexOfKey(key);
            if (index >= 0 && !inPreview) {
                if (event->type() == QEvent::MouseButtonPress && mouse->button() == Qt::LeftButton) {
                    hideMessageActions();
                    const bool extended = mouse->modifiers().testFlag(Qt::ShiftModifier);
                    const bool toggle   = mouse->modifiers().testFlag(Qt::ControlModifier);
                    if (!textEdges_.isEmpty() && !extended && !toggle)
                        cancelMessageSelection();
                    if (extended || toggle || !selectedKeys_.isEmpty()) {
                        const int anchor = indexOfKey(selectionAnchorKey_);
                        if (extended && anchor >= 0)
                            selectMessageRange(anchor, index);
                        else
                            setMessageSelected(index, !selectedKeys_.contains(key));
                        if (!extended || selectionAnchorKey_.isEmpty())
                            selectionAnchorKey_ = key;
                        swallowMouseRelease_ = true;
                        mousePressed_        = false;
                        return true;
                    }
                    // Do not steal drag-selection of text *within* a message.
                    pressedTextPosition_ = -1;
                    if (classicSelection_) {
                        auto *body = rowBody(row);
                        if (body && body->codeBlocks().isEmpty() && target == body->text()->viewport())
                            pressedTextPosition_ = body->text()->cursorForPosition(mouse->pos()).position();
                    }
                    pressedKey_         = key;
                    selectionAnchorKey_ = key;
                    mousePressed_       = true;
                } else if (event->type() == QEvent::MouseMove && mousePressed_) {
                    // The press/release lifecycle belongs to this view. Qt5's
                    // synthetic mouse-move delivery can omit buttons() even
                    // while the row holds a live left-button press.

                    // A real (spontaneous) move with no button held means the
                    // release went elsewhere; end the gesture instead of
                    // selecting on hover.
                    if (event->spontaneous() && !mouse->buttons().testFlag(Qt::LeftButton)
                        && !QGuiApplication::mouseButtons().testFlag(Qt::LeftButton)) {
                        const bool wasSelecting = selectingByDrag_;
                        finishDragSelection();
                        if (wasSelecting)
                            return true;
                        return Mattermost::LongListWidget::eventFilter(target, event);
                    }
                    auto        *source = qobject_cast<QWidget *>(target);
                    const QPoint where  = source->mapTo(viewport(), mouse->pos());
                    if (updateDragSelection(where))
                        return true;
                } else if (event->type() == QEvent::MouseButtonRelease && mouse->button() == Qt::LeftButton) {
                    const bool consumed = selectingByDrag_ || swallowMouseRelease_;
                    finishDragSelection();
                    if (consumed)
                        return true;
                    if (selectedKeys_.isEmpty() && target->objectName() == QLatin1String("mamAvatar")) {
                        auto *avatar = qobject_cast<QLabel *>(target);
                        if (avatar && avatar->rect().contains(mouse->pos())) {
                            const auto &sender = items_.at(index).message;
                            emit        avatarClicked(sender.nick(), sender.isLocal());
                            return true;
                        }
                    }
                    if (groupChat_ && selectedKeys_.isEmpty() && target->objectName() == QLatin1String("mamAuthor")) {
                        auto *author = qobject_cast<QLabel *>(target);
                        if (author && !author->hasSelectedText() && author->rect().contains(mouse->pos())) {
                            emit nicknameClicked(items_.at(index).message.nick());
                        }
                    }
                }
            }
        }
    }
    // Open images on a genuine click, not when the user drags to select text.
    // Keep this after whole-message selection handling so its press/release
    // state has already been cleared.
    if (event->type() == QEvent::MouseButtonRelease && pressedImageBody_) {
        auto *mouse = static_cast<QMouseEvent *>(event);
        QPointer<ChatMessageText> body = pressedImageBody_;
        pressedImageBody_.clear();
        if (body && target == body->viewport() && mouse->button() == Qt::LeftButton
            && mouse->modifiers() == Qt::NoModifier && selectedKeys_.isEmpty()
            && (pressedImagePoint_ - mouse->pos()).manhattanLength() <= QApplication::startDragDistance()) {
            if (const auto format = body->imageAt(mouse->pos())) {
                if (auto *row = eventRow(target)) {
                    const int at = indexOfKey(row->property("_psiMamRowKey").toString());
                    if (at >= 0) {
                        // A reply preview shows the image of the message it quotes.
                        const int quoted = inPreview ? replyTargetIndex(items_.at(at).message.reply()) : -1;
                        const auto &message = items_.at(quoted >= 0 ? quoted : at).message;
                        const QString html = message.hasReplyFallback() ? message.replyFormattedText()
                                                                         : message.formattedText();
                        const FullImage full = fullImage(*format, html, body, mediaOpener_);
                        if (!full.image.isNull()) {
                            const QUrl source(format->name());
                            openMediaViewer(full.image, full.fileName,
                                            source.scheme() == QLatin1String("share") ? source.path() : QString());
                            mouse->accept();
                            return true;
                        }
                    }
                }
            }
        }
    }
    return Mattermost::LongListWidget::eventFilter(target, event);
}
