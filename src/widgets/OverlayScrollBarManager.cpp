/*
 * Copyright 2026 Sergei Ilinykh
 *
 * This file is part of Mattermost-QT.
 *
 * Mattermost-QT is free software: you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * Mattermost-QT is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU Lesser General Public License for more details.
 */

#include "OverlayScrollBarManager.h"


#include <algorithm>
#include <cmath>

#include <QAbstractScrollArea>
#include <QAbstractSlider>
#include <QApplication>
#include <QColor>
#include <QCursor>
#include <QEasingCurve>
#include <QEvent>
#include <QFontMetrics>
#include <QGraphicsOpacityEffect>
#include <QPalette>
#include <QPainter>
#include <QPointer>
#include <QPropertyAnimation>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QTimer>
#include <QToolButton>
#include <QVariant>
#include <QWheelEvent>
#include <QWidget>

namespace Mattermost {
namespace {

// Keep the painted thumb narrow, but make its actual mouse target considerably
// more forgiving. The outside pixel remains visually empty while still
// belonging to the scrollbar, so the pointer cannot slip through at the window
// edge. The inner hit padding is roughly half of the visible thumb thickness.
constexpr int VisibleThumbThickness = 5;
constexpr int OuterHitPadding = 1;
constexpr int InnerHitPadding = (VisibleThumbThickness + 1) / 2;
constexpr int ScrollBarHitThickness = InnerHitPadding + VisibleThumbThickness + OuterHitPadding;
constexpr int ScrollBarEndInset = 1;
constexpr int FadeDelayMs = 900;
constexpr int FadeDurationMs = 240;
constexpr int RevealDurationMs = 90;
constexpr int EdgeButtonGap = 2;
constexpr qreal EdgeGlyphScale = 1.5;
constexpr qreal EdgeButtonIdleOpacity = 0.58;
constexpr qreal EdgeButtonHoverOpacity = 1.0;
constexpr char ScrollToStartEnabledProperty[] = "mattermostOverlayScrollToStartEnabled";
constexpr char EdgeButtonsEnabledProperty[] = "mattermostOverlayEdgeButtonsEnabled";
constexpr char VerticalEnabledProperty[] = "mattermostOverlayVerticalScrollBarEnabled";
constexpr char HorizontalEnabledProperty[] = "mattermostOverlayHorizontalScrollBarEnabled";
constexpr char VerticalObjectName[] = "mattermostOverlayVerticalScrollBar";
constexpr char HorizontalObjectName[] = "mattermostOverlayHorizontalScrollBar";
constexpr char ScrollToStartObjectName[] = "mattermostOverlayScrollToStartButton";
constexpr char ScrollToEndObjectName[] = "mattermostOverlayScrollToEndButton";
constexpr char ScrollToStartGuardName[] = "mattermostOverlayScrollToStartGuard";
constexpr char ScrollToEndGuardName[] = "mattermostOverlayScrollToEndGuard";
constexpr char EdgeButtonExclusionProperty[] = "mattermostOverlayEdgeButtonExclusion";
constexpr char BottomBadgeProperty[] = "mattermostOverlayBottomBadgeText";
constexpr char BottomBadgeObjectName[] = "mattermostOverlayBottomBadge";

// Generic badge chrome: callers supply a label, never an unread data model.
class OverlayEdgeBadge final : public QWidget
{
public:
    explicit OverlayEdgeBadge(QWidget* parent) : QWidget(parent)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        hide();
    }

    void setLabel(const QString& label)
    {
        if (label_ == label)
            return;
        label_ = label;
        update();
    }

    QSize sizeHint() const override
    {
        return QSize(std::max(20, fontMetrics().horizontalAdvance(label_) + 12),
                     std::max(17, fontMetrics().height() + 2));
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        if (label_.isEmpty())
            return;
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(palette().color(QPalette::Highlight));
        painter.drawRoundedRect(rect().adjusted(0, 0, -1, -1),
                                height() / 2.0, height() / 2.0);
        QFont font = this->font();
        font.setBold(true);
        painter.setFont(font);
        painter.setPen(palette().color(QPalette::HighlightedText));
        painter.drawText(rect(), Qt::AlignCenter, label_);
    }
private:
    QString label_;
};

QString cssRgba(const QColor& color)
{
    return QStringLiteral("rgba(%1, %2, %3, %4)")
        .arg(color.red())
        .arg(color.green())
        .arg(color.blue())
        .arg(color.alpha());
}

QString overlayStyleSheet(const QColor& handle)
{
    return QStringLiteral(
        "QScrollBar:vertical {"
        " background: transparent; border: 0; width: %2px; margin: 0;"
        "}"
        "QScrollBar::handle:vertical {"
        " background: %1; border: 0; border-radius: 2px;"
        " min-height: 28px; margin: 1px %3px 1px %4px;"
        "}"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {"
        " height: 0; border: 0; background: transparent;"
        "}"
        "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical {"
        " background: transparent;"
        "}"
        "QScrollBar:horizontal {"
        " background: transparent; border: 0; height: %2px; margin: 0;"
        "}"
        "QScrollBar::handle:horizontal {"
        " background: %1; border: 0; border-radius: 2px;"
        " min-width: 28px; margin: %4px 1px %3px 1px;"
        "}"
        "QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal {"
        " width: 0; border: 0; background: transparent;"
        "}"
        "QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal {"
        " background: transparent;"
        "}")
        .arg(cssRgba(handle))
        .arg(ScrollBarHitThickness)
        .arg(OuterHitPadding)
        .arg(InnerHitPadding);
}

QScrollBar* createOverlay(QAbstractScrollArea& area,
                          Qt::Orientation orientation,
                          const char* objectName)
{
    auto* bar = new QScrollBar(orientation, &area);
    bar->setObjectName(QString::fromLatin1(objectName));
    bar->setFocusPolicy(Qt::NoFocus);
    bar->setMouseTracking(true);
    bar->hide();
    return bar;
}

bool scrollable(const QScrollBar* bar)
{
    return bar && bar->maximum() > bar->minimum();
}

const char* scrollBarEnabledProperty(Qt::Orientation orientation)
{
    return orientation == Qt::Vertical ? VerticalEnabledProperty : HorizontalEnabledProperty;
}

bool scrollBarEnabled(const QAbstractScrollArea& area, Qt::Orientation orientation)
{
    const QVariant value = area.property(scrollBarEnabledProperty(orientation));
    return !value.isValid() || value.toBool();
}

bool scrollToStartButtonEnabled(const QAbstractScrollArea& area)
{
    const QVariant value = area.property(ScrollToStartEnabledProperty);
    return !value.isValid() || value.toBool();
}

bool edgeButtonsEnabled(const QAbstractScrollArea& area)
{
    const QVariant value = area.property(EdgeButtonsEnabledProperty);
    return !value.isValid() || value.toBool();
}

QFont edgeButtonFont(const QAbstractScrollArea& area)
{
    QFont font = area.font();
    if (font.pointSizeF() > 0.0) {
        font.setPointSizeF(font.pointSizeF() * EdgeGlyphScale);
    } else if (font.pixelSize() > 0) {
        font.setPixelSize(std::max(1,
            static_cast<int>(std::lround(font.pixelSize() * EdgeGlyphScale))));
    }
    return font;
}

QWidget* createEdgeButtonGuard(QAbstractScrollArea& area, const char* objectName)
{
    auto* guard = new QWidget(&area);
    guard->setObjectName(QString::fromLatin1(objectName));
    guard->setProperty(EdgeButtonExclusionProperty, true);
    guard->setAttribute(Qt::WA_NoSystemBackground);
    guard->setMouseTracking(true);
    // Give the scroll-area consumer a chance to dismiss floating post actions
    // immediately, instead of waiting for a delayed mouse-leave timeout.
    guard->installEventFilter(&area);
    guard->hide();
    return guard;
}

QToolButton* createEdgeButton(QAbstractScrollArea& area,
                              const QString& text,
                              const char* objectName,
                              const QString& label)
{
    auto* button = new QToolButton(&area);
    button->setProperty(EdgeButtonExclusionProperty, true);
    button->installEventFilter(&area);
    button->setObjectName(QString::fromLatin1(objectName));
    button->setText(text);
    button->setFont(edgeButtonFont(area));
    button->setAutoRaise(true);
    button->setFocusPolicy(Qt::NoFocus);
    button->setCursor(Qt::PointingHandCursor);
    button->setToolTip(label);
    button->setAccessibleName(label);
    // Do not let the platform QToolButton style draw a rectangular hover frame.
    // The affordance is intentionally only the glyph; hover feedback is opacity.
    button->setStyleSheet(QStringLiteral(
        "QToolButton { border: 0; background: transparent; padding: 0; }"
        "QToolButton:hover, QToolButton:pressed {"
        " border: 0; background: transparent;"
        "}"));
    auto* opacity = new QGraphicsOpacityEffect(button);
    opacity->setOpacity(EdgeButtonIdleOpacity);
    button->setGraphicsEffect(opacity);
    button->hide();
    return button;
}

int edgeButtonExtent(const QToolButton* button)
{
    return button ? std::max(18, QFontMetrics(button->font()).height() + 4) : 0;
}

void syncBar(QScrollBar* source, QScrollBar* overlay)
{
    if (!source || !overlay) {
        return;
    }

    const QSignalBlocker blocker(overlay);
    overlay->setRange(source->minimum(), source->maximum());
    overlay->setPageStep(source->pageStep());
    overlay->setSingleStep(source->singleStep());
    overlay->setTracking(source->hasTracking());
    overlay->setInvertedAppearance(source->invertedAppearance());
    overlay->setInvertedControls(source->invertedControls());
    overlay->setValue(source->value());
}

void animateOpacity(QGraphicsOpacityEffect* effect,
                    QPropertyAnimation* animation,
                    qreal target,
                    int duration)
{
    if (!effect || !animation) {
        return;
    }
    if (animation->state() == QAbstractAnimation::Running && animation->endValue().toReal() == target)
        return;
    // Cancel the opposite in-flight animation even when its first frame still
    // equals the new target (e.g. leaving immediately after a reveal starts).
    animation->stop();
    if (std::abs(effect->opacity() - target) < 0.01) {
        effect->setOpacity(target);
        return;
    }
    animation->setDuration(duration);
    animation->setStartValue(effect->opacity());
    animation->setEndValue(target);
    animation->start();
}

} // namespace

struct OverlayScrollBarManager::State {
    QAbstractScrollArea* area = nullptr;
    QScrollBar* sourceVertical = nullptr;
    QScrollBar* sourceHorizontal = nullptr;
    QScrollBar* overlayVertical = nullptr;
    QScrollBar* overlayHorizontal = nullptr;
    QWidget* scrollToStartGuard = nullptr;
    QWidget* scrollToEndGuard = nullptr;
    QToolButton* scrollToStartButton = nullptr;
    QToolButton* scrollToEndButton = nullptr;
    OverlayEdgeBadge* scrollToEndBadge = nullptr;
    QGraphicsOpacityEffect* verticalOpacity = nullptr;
    QGraphicsOpacityEffect* horizontalOpacity = nullptr;
    QPropertyAnimation* verticalAnimation = nullptr;
    QPropertyAnimation* horizontalAnimation = nullptr;
    QTimer* fadeTimer = nullptr;
    bool cursorInside = false;
    bool paletteRefreshPending = false;

    bool isScrollable(Qt::Orientation orientation) const
    {
        const bool vertical = orientation == Qt::Vertical;
        return (vertical ? overlayVertical : overlayHorizontal)
            && scrollBarEnabled(*area, orientation)
            && scrollable(vertical ? sourceVertical : sourceHorizontal);
    }

    // The bar stays mapped at zero opacity for edge hover. Invisible arrows
    // and their larger hit areas must release the underlying content.
    void syncEdgeButtons()
    {
        if (!verticalOpacity)
            return;
        const bool enabled = isScrollable(Qt::Vertical) && edgeButtonsEnabled(*area);
        const QString label = area->property(BottomBadgeProperty).toString();
        const auto update = [](QToolButton* button, QWidget* guard, bool available, qreal opacity) {
            const bool visible = available && opacity > 0;
            if (visible) {
                const qreal alpha = button->underMouse() ? EdgeButtonHoverOpacity : EdgeButtonIdleOpacity;
                static_cast<QGraphicsOpacityEffect*>(button->graphicsEffect())->setOpacity(alpha * opacity);
            }
            guard->setVisible(visible);
            button->setVisible(visible);
        };
        const qreal opacity = verticalOpacity->opacity();
        update(scrollToStartButton, scrollToStartGuard,
               enabled && scrollToStartButtonEnabled(*area) && sourceVertical->value() > sourceVertical->minimum(),
               opacity);
        const bool awayFromEnd = enabled && sourceVertical->value() < sourceVertical->maximum();
        scrollToEndBadge->setLabel(label);
        scrollToEndBadge->setVisible(awayFromEnd && !label.isEmpty());
        update(scrollToEndButton, scrollToEndGuard, awayFromEnd, label.isEmpty() ? opacity : 1.0);
    }
};

void OverlayScrollBarManager::attach(QAbstractScrollArea& area)
{
    // Register only explicitly requested areas. Keep the application filter
    // for viewport/child hover events, but never discover scroll areas from
    // unrelated Polish/Show events.
    static QPointer<OverlayScrollBarManager> manager;
    if (!manager) {
        Q_ASSERT(qApp);
        manager = new OverlayScrollBarManager(*qApp);
    }
    manager->attachArea(area);
}

void OverlayScrollBarManager::setScrollBarEnabled(QAbstractScrollArea& area,
                                                  Qt::Orientation orientation,
                                                  bool enabled)
{
    area.setProperty(scrollBarEnabledProperty(orientation), enabled);
}

void OverlayScrollBarManager::setScrollToStartButtonEnabled(QAbstractScrollArea& area,
                                                             bool enabled)
{
    area.setProperty(ScrollToStartEnabledProperty, enabled);
}

void OverlayScrollBarManager::setEdgeNavigationButtonsEnabled(
    QAbstractScrollArea& area,
    bool enabled)
{
    area.setProperty(EdgeButtonsEnabledProperty, enabled);
}

bool OverlayScrollBarManager::isEdgeNavigationExclusion(const QObject* object)
{
    return object && object->property(EdgeButtonExclusionProperty).toBool();
}

OverlayScrollBarManager::OverlayScrollBarManager(QApplication& application)
    : QObject(&application)
{
    application.installEventFilter(this);
}

void OverlayScrollBarManager::attachArea(QAbstractScrollArea& target)
{
    QAbstractScrollArea* area = &target;
    if (states.contains(area))
        return;

    auto* state = new State;
    state->area = area;
    state->sourceVertical = area->verticalScrollBar();
    state->sourceHorizontal = area->horizontalScrollBar();
    const bool verticalEnabled = area->verticalScrollBarPolicy() != Qt::ScrollBarAlwaysOff;
    const bool horizontalEnabled = area->horizontalScrollBarPolicy() != Qt::ScrollBarAlwaysOff;

    states.insert(area, state);

    const auto setupOverlay = [](QScrollBar* bar,
                                 QGraphicsOpacityEffect*& effect,
                                 QPropertyAnimation*& animation) {
        if (!bar) {
            return;
        }
        effect = new QGraphicsOpacityEffect(bar);
        effect->setOpacity(0.0);
        bar->setGraphicsEffect(effect);

        animation = new QPropertyAnimation(effect, QByteArrayLiteral("opacity"), bar);
        animation->setEasingCurve(QEasingCurve::OutCubic);
    };

    if (verticalEnabled) {
        state->overlayVertical = createOverlay(*area, Qt::Vertical, VerticalObjectName);
        setupOverlay(state->overlayVertical, state->verticalOpacity, state->verticalAnimation);
        state->scrollToStartGuard = createEdgeButtonGuard(*area, ScrollToStartGuardName);
        state->scrollToEndGuard = createEdgeButtonGuard(*area, ScrollToEndGuardName);
        state->scrollToStartButton = createEdgeButton(
            *area,
            QString::fromUtf8("\xE2\xAC\x86\xEF\xB8\x8F"),
            ScrollToStartObjectName,
            tr("Scroll to top"));
        state->scrollToEndButton = createEdgeButton(
            *area,
            QString::fromUtf8("\xE2\xAC\x87\xEF\xB8\x8F"),
            ScrollToEndObjectName,
            tr("Scroll to bottom"));
        connect(state->scrollToStartButton, &QToolButton::clicked, area,
                [source = state->sourceVertical] {
            if (source) {
                source->triggerAction(QAbstractSlider::SliderToMinimum);
            }
        });
        connect(state->scrollToEndButton, &QToolButton::clicked, area,
                [source = state->sourceVertical] {
            if (source) {
                source->triggerAction(QAbstractSlider::SliderToMaximum);
            }
        });
        state->scrollToEndBadge = new OverlayEdgeBadge(state->scrollToEndGuard);
        state->scrollToEndBadge->setObjectName(QString::fromLatin1(BottomBadgeObjectName));
        connect(state->verticalOpacity, &QGraphicsOpacityEffect::opacityChanged, area,
                [state] { state->syncEdgeButtons(); });
        area->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    }
    if (horizontalEnabled) {
        state->overlayHorizontal = createOverlay(*area, Qt::Horizontal, HorizontalObjectName);
        setupOverlay(state->overlayHorizontal, state->horizontalOpacity, state->horizontalAnimation);
        area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    }

    state->fadeTimer = new QTimer(area);
    state->fadeTimer->setSingleShot(true);
    state->fadeTimer->setInterval(FadeDelayMs);

    const auto connectSource = [this, state](QScrollBar* source, QScrollBar* overlay) {
        if (!source || !overlay) {
            return;
        }
        connect(source, &QScrollBar::rangeChanged, this, [this, state](int, int) {
            sync(*state);
            layout(*state);
            if (cursorOverOverlay(*state)) {
                scheduleFade(*state);
                reveal(*state);
            }
        });
        connect(source, &QScrollBar::valueChanged, this, [this, state](int) {
            reveal(*state);
            scheduleFade(*state);
        });

        // Mirror the overlay's user interaction onto the hidden source scrollbar
        // instead of copying only its value. LongListWidget intentionally uses
        // sliderMoved/sliderReleased to distinguish a thumb seek from ordinary
        // scrolling and to debounce materialization while the thumb is dragged.
        // Keeping source.sliderDown in sync also preserves QAbstractSlider's
        // tracking semantics on both Qt 5 and Qt 6.
        connect(overlay, &QScrollBar::sliderPressed, this, [this, state, source] {
            source->setSliderDown(true);
            if (state->fadeTimer) {
                state->fadeTimer->stop();
            }
            reveal(*state);
        });
        connect(overlay, &QScrollBar::sliderMoved, this, [source](int position) {
            source->setSliderPosition(position);
        });
        connect(overlay, &QScrollBar::sliderReleased, this, [this, state, source] {
            source->setSliderDown(false);
            if (cursorOverOverlay(*state))
                reveal(*state);
            scheduleFade(*state);
        });

        // Page-step, wheel and keyboard actions over the overlay do not put the
        // thumb down, but they still need to reach the authoritative scrollbar
        // as real slider actions so its observers receive actionTriggered and
        // valueChanged in the usual order.
        connect(overlay, &QScrollBar::actionTriggered, this,
                [source, overlay](int) {
            if (overlay->isSliderDown()) {
                return;
            }
            source->setSliderPosition(overlay->sliderPosition());
            if (!source->hasTracking()) {
                source->triggerAction(QAbstractSlider::SliderMove);
            }
        });
    };

    connectSource(state->sourceVertical, state->overlayVertical);
    connectSource(state->sourceHorizontal, state->overlayHorizontal);

    connect(state->fadeTimer, &QTimer::timeout, area, [this, state] {
        const bool dragging = (state->overlayVertical && state->overlayVertical->isSliderDown())
            || (state->overlayHorizontal && state->overlayHorizontal->isSliderDown());
        if (dragging || cursorOverOverlay(*state)) {
            reveal(*state);
            scheduleFade(*state); // Recheck even if Qt loses the eventual Leave event.
            return;
        }
        fade(*state);
    });

    connect(area, &QObject::destroyed, this, [this, area] {
        delete states.take(area);
    });

    sync(*state);
    updatePalette(*state);
    layout(*state);
    state->cursorInside = containsCursor(*state);
    if (state->cursorInside) {
        reveal(*state);
        scheduleFade(*state);
    }
}

OverlayScrollBarManager::State* OverlayScrollBarManager::stateForWidget(QWidget* widget) const
{
    for (QWidget* current = widget; current; current = current->parentWidget()) {
        if (auto* area = qobject_cast<QAbstractScrollArea*>(current)) {
            const auto it = states.constFind(area);
            if (it != states.cend()) {
                return it.value();
            }
        }
    }
    return nullptr;
}

void OverlayScrollBarManager::sync(State& state)
{
    syncBar(state.sourceVertical, state.overlayVertical);
    syncBar(state.sourceHorizontal, state.overlayHorizontal);

    if (state.overlayVertical) {
        if (state.isScrollable(Qt::Vertical)) {
            state.overlayVertical->show();
        } else {
            state.overlayVertical->hide();
        }
    }
    if (state.overlayHorizontal) {
        if (state.isScrollable(Qt::Horizontal)) {
            state.overlayHorizontal->show();
        } else {
            state.overlayHorizontal->hide();
        }
    }

    state.syncEdgeButtons();
}

void OverlayScrollBarManager::layout(State& state)
{
    if (!state.area || !state.area->viewport()) {
        return;
    }

    const QRect viewportRect = state.area->viewport()->geometry();
    const bool verticalScrollable = state.isScrollable(Qt::Vertical);
    const bool horizontalScrollable = state.isScrollable(Qt::Horizontal);

    if (state.overlayVertical) {
        const int bottomCut = horizontalScrollable ? ScrollBarHitThickness : 0;
        const int height = std::max(0, viewportRect.height() - 2 * ScrollBarEndInset - bottomCut);
        const int x = viewportRect.right() - ScrollBarHitThickness + 1;
        state.overlayVertical->setGeometry(x,
                                           viewportRect.top() + ScrollBarEndInset,
                                           ScrollBarHitThickness,
                                           height);
        state.overlayVertical->raise();
        if (!verticalScrollable) {
            state.overlayVertical->hide();
        }
    }

    if (state.overlayHorizontal) {
        const int rightCut = verticalScrollable ? ScrollBarHitThickness : 0;
        const int width = std::max(0, viewportRect.width() - 2 * ScrollBarEndInset - rightCut);
        const int y = viewportRect.bottom() - ScrollBarHitThickness + 1;
        state.overlayHorizontal->setGeometry(viewportRect.left() + ScrollBarEndInset,
                                             y,
                                             width,
                                             ScrollBarHitThickness);
        state.overlayHorizontal->raise();
        if (!horizontalScrollable) {
            state.overlayHorizontal->hide();
        }
    }

    if (verticalScrollable) {
        const int bottomCut = horizontalScrollable ? ScrollBarHitThickness : 0;
        const int extent = std::max(edgeButtonExtent(state.scrollToStartButton),
                                    edgeButtonExtent(state.scrollToEndButton));
        // Use the same outer inset horizontally and vertically. The edge
        // buttons may overlap the scrollbar's otherwise generous hit padding:
        // the corresponding button is hidden when the thumb is at that edge,
        // so this keeps the chrome visually balanced without covering an
        // active end-position thumb.
        const int outerInset = ScrollBarEndInset + EdgeButtonGap;
        const int x = viewportRect.right() - outerInset - extent + 1;
        // A transparent 3x3 hit halo sits above the viewport, but below the
        // scrollbar thumb and the real navigation button.
        const auto placeGuard = [extent, x](QWidget* guard, QToolButton* button, int y) {
            if (!guard || !button)
                return;
            guard->setGeometry(x - extent, y - extent, extent * 3, extent * 3);
            button->setGeometry(x, y, extent, extent);
            guard->raise();
        };
        placeGuard(state.scrollToStartGuard, state.scrollToStartButton,
                   viewportRect.top() + outerInset);
        placeGuard(state.scrollToEndGuard, state.scrollToEndButton,
                   viewportRect.bottom() - bottomCut - outerInset - extent + 1);
        if (state.scrollToEndBadge && state.scrollToEndGuard) {
            const QSize hint = state.scrollToEndBadge->sizeHint();
            const int width = std::max(20, hint.width() + 8);
            const int height = std::max(17, hint.height() + 3);
            state.scrollToEndBadge->setGeometry(
                (state.scrollToEndGuard->width() - width) / 2,
                extent - height - 3, width, height);
            state.scrollToEndBadge->raise();
        }
        if (state.overlayVertical)
            state.overlayVertical->raise();
        if (state.scrollToStartButton)
            state.scrollToStartButton->raise();
        if (state.scrollToEndButton)
            state.scrollToEndButton->raise();
    }
}

void OverlayScrollBarManager::updatePalette(State& state)
{
    if (!state.area || !state.area->viewport()) {
        return;
    }
    if (state.scrollToEndBadge) {
        state.scrollToEndBadge->setPalette(state.area->palette());
    }

    QWidget* viewport = state.area->viewport();
    const QPalette viewportPalette = viewport->palette();
    QColor background = viewportPalette.color(viewport->backgroundRole());
    if (!background.isValid()) {
        background = viewportPalette.color(QPalette::Base);
    }

    // Keep the handle neutral and let opacity, rather than hue or geometry,
    // communicate hover/idle state. This avoids accent-colored hover under
    // Breeze and keeps the shape identical throughout the animation.
    const bool darkBackground = background.lightnessF() < 0.5;
    QColor handle = darkBackground ? QColor(Qt::white) : QColor(Qt::black);
    handle.setAlpha(darkBackground ? 185 : 160);

    const QString styleSheet = overlayStyleSheet(handle);
    if (state.overlayVertical && state.overlayVertical->styleSheet() != styleSheet) {
        state.overlayVertical->setStyleSheet(styleSheet);
    }
    if (state.overlayHorizontal && state.overlayHorizontal->styleSheet() != styleSheet) {
        state.overlayHorizontal->setStyleSheet(styleSheet);
    }
}

void OverlayScrollBarManager::reveal(State& state)
{
    sync(state);
    layout(state);

    if (state.isScrollable(Qt::Vertical)) {
        state.overlayVertical->show();
        animateOpacity(state.verticalOpacity,
                       state.verticalAnimation,
                       1.0,
                       RevealDurationMs);
    }
    if (state.isScrollable(Qt::Horizontal)) {
        state.overlayHorizontal->show();
        state.overlayHorizontal->raise();
        animateOpacity(state.horizontalOpacity,
                       state.horizontalAnimation,
                       1.0,
                       RevealDurationMs);
    }
}

void OverlayScrollBarManager::fade(State& state)
{
    const bool dragging = (state.overlayVertical && state.overlayVertical->isSliderDown())
        || (state.overlayHorizontal && state.overlayHorizontal->isSliderDown());
    if (dragging || cursorOverOverlay(state)) {
        reveal(state);
        return;
    }

    animateOpacity(state.verticalOpacity,
                   state.verticalAnimation,
                   0.0,
                   FadeDurationMs);
    animateOpacity(state.horizontalOpacity,
                   state.horizontalAnimation,
                   0.0,
                   FadeDurationMs);
}

void OverlayScrollBarManager::scheduleFade(State& state)
{
    if (state.fadeTimer) {
        state.fadeTimer->start();
    }
}

bool OverlayScrollBarManager::containsCursor(const State& state) const
{
    if (!state.area || !state.area->isVisible()) {
        return false;
    }
    const QPoint local = state.area->mapFromGlobal(QCursor::pos());
    return state.area->rect().contains(local);
}

bool OverlayScrollBarManager::cursorOverOverlay(const State& state) const
{
    if (!state.area || !state.area->isVisible()) {
        return false;
    }

    const QPoint local = state.area->mapFromGlobal(QCursor::pos());
    const auto containsBar = [local](const QScrollBar* bar) {
        return bar && bar->isVisible() && scrollable(bar) && bar->geometry().contains(local);
    };
    const auto containsGuard = [local](const QWidget* guard) {
        return guard && guard->isVisible() && guard->geometry().contains(local);
    };
    return containsBar(state.overlayVertical)
        || containsBar(state.overlayHorizontal)
        || containsGuard(state.scrollToStartGuard)
        || containsGuard(state.scrollToEndGuard);
}

bool OverlayScrollBarManager::eventFilter(QObject* watched, QEvent* event)
{
    if (!watched || !event) {
        return QObject::eventFilter(watched, event);
    }

    if (auto* area = qobject_cast<QAbstractScrollArea*>(watched)) {
        const auto it = states.constFind(area);
        if (it != states.cend()) {
            State& state = *it.value();
            switch (event->type()) {
            case QEvent::Resize:
            case QEvent::LayoutRequest:
            case QEvent::Show:
                QTimer::singleShot(0, area, [this, statePtr = it.value(), type = event->type()] {
                    sync(*statePtr);
                    layout(*statePtr);
                    // Hiding the arrows after a fade can itself request layout.
                    // Revealing on that request would restart the cycle under a still cursor.
                    if (type == QEvent::LayoutRequest)
                        return;
                    statePtr->cursorInside = containsCursor(*statePtr);
                    if (statePtr->cursorInside) {
                        reveal(*statePtr);
                        scheduleFade(*statePtr);
                    }
                });
                break;
            case QEvent::FontChange:
                if (state.scrollToStartButton) {
                    state.scrollToStartButton->setFont(edgeButtonFont(*state.area));
                }
                if (state.scrollToEndButton) {
                    state.scrollToEndButton->setFont(edgeButtonFont(*state.area));
                }
                layout(state);
                break;
            case QEvent::DynamicPropertyChange:
                sync(state);
                layout(state);
                break;
            case QEvent::Hide:
                state.cursorInside = false;
                if (state.fadeTimer) {
                    state.fadeTimer->stop();
                }
                if (state.verticalAnimation) {
                    state.verticalAnimation->stop();
                }
                if (state.horizontalAnimation) {
                    state.horizontalAnimation->stop();
                }
                if (state.verticalOpacity) {
                    state.verticalOpacity->setOpacity(0.0);
                }
                if (state.horizontalOpacity) {
                    state.horizontalOpacity->setOpacity(0.0);
                }
                break;
            default:
                break;
            }
        }
    }

    QWidget* widget = qobject_cast<QWidget*>(watched);
    State* state = widget ? stateForWidget(widget) : nullptr;
    const bool edgeGuard = state && (widget == state->scrollToStartGuard || widget == state->scrollToEndGuard);
    const bool verticalControl = state && (widget == state->overlayVertical || edgeGuard
        || widget == state->scrollToStartButton || widget == state->scrollToEndButton);
    if (verticalControl && event->type() == QEvent::Wheel && state->area->viewport()) {
        // The overlay is a plain QScrollBar whose own wheel step is
        // singleStep * wheelScrollLines(). Route the wheel to the viewport so it
        // scrolls exactly as it does over the content (the area's own
        // wheelEvent decides the distance, e.g. LongListWidget's text lines).
        auto* wheel = static_cast<QWheelEvent*>(event);
        QWidget* viewport = state->area->viewport();
        const QPointF global = wheel->globalPosition();
        QWheelEvent forwarded(QPointF(viewport->mapFromGlobal(global.toPoint())),
                              global,
                              wheel->pixelDelta(),
                              wheel->angleDelta(),
                              wheel->buttons(),
                              wheel->modifiers(),
                              wheel->phase(),
                              wheel->inverted(),
                              wheel->source()
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
                              , wheel->pointingDevice()
#endif
        );
        forwarded.setTimestamp(wheel->timestamp());
        QCoreApplication::sendEvent(viewport, &forwarded);
        wheel->setAccepted(forwarded.isAccepted());
        return true;
    }
    if (state) {
        const bool overlayWidget = verticalControl || widget == state->overlayHorizontal;
        const bool areaBoundary = widget == state->area
            || (state->area && widget == state->area->viewport());

        switch (event->type()) {
        case QEvent::PaletteChange:
        case QEvent::ApplicationPaletteChange:
        case QEvent::StyleChange:
            if (areaBoundary && !state->paletteRefreshPending) {
                state->paletteRefreshPending = true;
                // The area can receive its palette event before the viewport.
                // Read the final viewport background after propagation.
                QTimer::singleShot(0, state->area, [this, state] {
                    state->paletteRefreshPending = false;
                    updatePalette(*state);
                    layout(*state);
                });
            }
            break;
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonRelease:
        case QEvent::MouseButtonDblClick:
        case QEvent::ContextMenu:
            if (edgeGuard)
                return true; // A halo must never pass the click to the post.
            break;
        case QEvent::Enter:
            if (overlayWidget) {
                scheduleFade(*state);
                reveal(*state);
            } else if (areaBoundary && !state->cursorInside && containsCursor(*state)) {
                state->cursorInside = true;
                reveal(*state);
                scheduleFade(*state);
            }
            break;
        case QEvent::Leave:
            if (widget == state->scrollToStartButton || widget == state->scrollToEndButton)
                state->syncEdgeButtons();
            if (overlayWidget && state->area) {
                QTimer::singleShot(0, state->area, [this, state] {
                    if (cursorOverOverlay(*state)) {
                        scheduleFade(*state);
                        reveal(*state);
                    } else if (containsCursor(*state)) {
                        state->cursorInside = true;
                        scheduleFade(*state);
                    } else {
                        state->cursorInside = false;
                        fade(*state);
                    }
                });
            } else if (areaBoundary && state->area) {
                QTimer::singleShot(0, state->area, [this, state] {
                    if (!containsCursor(*state)) {
                        state->cursorInside = false;
                        fade(*state);
                    }
                });
            }
            break;
        case QEvent::Wheel:
            state->cursorInside = containsCursor(*state);
            reveal(*state);
            scheduleFade(*state);
            break;
        default:
            break;
        }
    }

    return QObject::eventFilter(watched, event);
}

} // namespace Mattermost
