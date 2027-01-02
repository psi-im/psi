#include "LongListWidget.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <utility>

#include <QEvent>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLayout>
#include <QPainter>
#include <QPalette>
#include <QResizeEvent>
#include <QScrollBar>
#include <QScrollEvent>
#include <QScrollPrepareEvent>
#include <QScroller>
#include <QSignalBlocker>
#include <QWheelEvent>

namespace Mattermost {

namespace {

static_assert(int(LongListWidget::Alignment::EnsureVisible) == int(LongListCore::Alignment::EnsureVisible));
static_assert(int(LongListWidget::Alignment::Top) == int(LongListCore::Alignment::Top));
static_assert(int(LongListWidget::Alignment::Center) == int(LongListCore::Alignment::Center));
static_assert(int(LongListWidget::Alignment::Bottom) == int(LongListCore::Alignment::Bottom));
static_assert(int(LongListWidget::SemanticAnchorPoint::ItemCenter) == int(LongListCore::SemanticAnchorPoint::ItemCenter));
static_assert(int(LongListWidget::SemanticAnchorPoint::ItemBottom) == int(LongListCore::SemanticAnchorPoint::ItemBottom));

static_assert(unsigned(LongListWidget::ItemVisibility::Body) == LongListCore::Body);
static_assert(unsigned(LongListWidget::ItemVisibility::Top) == LongListCore::Top);
static_assert(unsigned(LongListWidget::ItemVisibility::Bottom) == LongListCore::Bottom);

constexpr int HoverHighlightAlpha = 24;

int boundedHeight(int height)
{
    return std::max(1, height);
}

} // namespace

LongListWidget::LongListWidget(QWidget* parent, std::function<int(int)> estimateHeight)
    : QAbstractScrollArea(parent)
    , heightEstimator(std::move(estimateHeight))
{
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setFocusPolicy(Qt::StrongFocus);
    viewport()->setAutoFillBackground(true);
    setSmoothScrollingEnabled(true);

    scrollIdle.setSingleShot(true);
    scrollIdle.setInterval(200);
    connect(&scrollIdle, &QTimer::timeout, this, [this] {
        viewport()->setProperty("longListScrollDirection", 0);
    });
    viewport()->setProperty("longListScrollDirection", 0);
    syncTimer.setSingleShot(true);
    connect(&syncTimer, &QTimer::timeout, this, &LongListWidget::synchronize);

    geometryTimer.setSingleShot(true);
    connect(&geometryTimer, &QTimer::timeout, this,
            [this] { commitGeometry(false); });

    resizeQuietTimer.setSingleShot(true);
    resizeQuietTimer.setInterval(1500);
    connect(&resizeQuietTimer, &QTimer::timeout, this, [this] {
        resizeState = {};
        if (viewportResidencyEnabled) {
            core.invalidateViewportSync();
            scheduleSync(RequestReason::Scroll);
        }
    });

    seekTimer.setSingleShot(true);
    seekTimer.setInterval(seekDebounceInterval);
    connect(&seekTimer, &QTimer::timeout, this, &LongListWidget::activateSeekTarget);

    viewportLockTimer.setSingleShot(true);
    connect(&viewportLockTimer, &QTimer::timeout, this, [this] {
        releaseViewportLock(true);
    });

    // Apply relative increments so a layout correction during a fling is retained.
    momentumAnimation.setDuration(ScrollMomentum::DurationMs);
    momentumAnimation.setStartValue(0.0);
    momentumAnimation.setEndValue(1.0);
    connect(&momentumAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant& progress) {
        const int step = momentum.advance(progress.toDouble());
        if (!step) return;
        auto* bar = verticalScrollBar();
        noteScrollDirection(step);
        userScrollApplying = true;
        bar->setValue(bar->value() + step);
        userScrollApplying = false;
        // A clamped fling has ended. Geometry from a subsequent history
        // reply must use its normal anchor, not an expired reading direction.
        if (bar->value() == (step > 0 ? bar->maximum() : bar->minimum()))
            stopScrollAnimation();
        emit userScrollStep(step > 0 ? 1 : -1);
    });

    scrollAnimation.setStartValue(0.0);
    scrollAnimation.setEndValue(1.0);
    scrollAnimation.setEasingCurve(QEasingCurve::OutCubic);
    connect(&scrollAnimation, &QVariantAnimation::valueChanged,
            this, [this](const QVariant& value) {
        QScrollBar* bar = verticalScrollBar();
        const qreal progress = value.toReal();
        const int target = scrollAnimationStartValue
            + qRound((bar->maximum() - scrollAnimationStartValue) * progress);

        scrollAnimationApplying = true;
        internalScrollChange = true;
        bar->setValue(target);
        internalScrollChange = false;
        scrollAnimationApplying = false;

        layoutMaterialized();
        scheduleViewportSyncIfNeeded(RequestReason::Scroll);
    });
    connect(&scrollAnimation, &QVariantAnimation::finished, this, [this] {
        QScrollBar* bar = verticalScrollBar();
        internalScrollChange = true;
        bar->setValue(bar->maximum());
        internalScrollChange = false;
        layoutMaterialized();
        scheduleSync(RequestReason::EnsureVisible);
        emitRangeChanges(VisibilityChangeReason::ProgrammaticScroll);
    });

    QScrollBar* bar = verticalScrollBar();
    connect(bar, &QScrollBar::valueChanged, this, [this] { onScrollValueChanged(); });
    connect(bar, &QScrollBar::sliderMoved, this, &LongListWidget::onSliderMoved);
    connect(bar, &QScrollBar::actionTriggered, this, [this, bar](int action) {
        userScrollActionPending = true;
        noteUserScrollStarted();
        if (action != QAbstractSlider::SliderMove)
            noteScrollDirection(bar->sliderPosition() - bar->value());
        QTimer::singleShot(0, this, [this] { userScrollActionPending = false; });
        // An absolute groove click updates sliderPosition and, with tracking
        // enabled, emits SliderMove before QScrollBar marks its handle down. It
        // therefore has no sliderMoved() signal even though it is the same kind
        // of random logical jump as dragging the thumb. Start that one-shot seek
        // immediately; otherwise a sparse timeline is treated as ordinary scroll
        // and can depend on unrelated model/geometry changes to continue loading.
        if (action == QAbstractSlider::SliderMove && !bar->isSliderDown()) {
            onSliderMoved(bar->sliderPosition());
            seekTimer.stop();
            activateSeekTarget();
        }

    });
    connect(bar, &QScrollBar::sliderReleased, this, [this, bar] {
        noteUserScrollStarted();
        onSliderMoved(bar->value());
        seekTimer.stop();
        activateSeekTarget();
    });
}

LongListWidget::~LongListWidget()
{
    destroyMaterializedWidgets();
}

void LongListWidget::destroyMaterializedWidgets()
{
    // Parents and derived state may already be partially destroyed. Do not
    // commit geometry, update visibility, or announce a logical range change.
    blockSignals(true);
    const auto widgets = materialized;
    materialized.clear();
    widgetIndexes.clear();
    hoveredWidget.clear();
    hoverHighlightOverride.clear();
    for (auto it = widgets.cbegin(); it != widgets.cend(); ++it) {
        if (auto* widget = it.value()) {
            widget->removeEventFilter(this);
            destroyItemWidget(it.key(), widget);
        }
    }
}

void LongListWidget::setItemCount(int count)
{
    if (count <= 0) {
        stopScrollAnimation();
        momentum = {};
        timedRange = {};
    }
    count = std::max(0, count);
    if (count == core.size()) {
        return;
    }

    // Growing the logical tail changes maximumContentOffset immediately, before
    // commitGeometry() can capture its anchor. Remember an existing sticky-end
    // state while the old geometry is still authoritative and restore it after
    // resizing the height index. A semantic viewport lock has stronger intent
    // than sticky-bottom and is restored by commitGeometry() instead.
    const bool preserveBottom = core.size() > 0 && !hasViewportLock() && isAtEnd();

    cancelResizeRetention();
    if (count == 0) {
        core.setEndIntent(false);
        core.takeAvailabilityProgress();
    }
    const int oldCount = core.size();
    core.resize(count, defaultHeight);
    refreshEstimates(oldCount);
    reportPendingRequests();

    const QVector<int> current = materializedIndices();
    for (int index : current) {
        if (index >= count) {
            QWidget* widget = materialized.take(index);
            if (widget) {
                widgetIndexes.remove(widget);
                widget->removeEventFilter(this);
                destroyItemWidget(index, widget);
            }
        }
    }

    if (core.seekTarget() >= count) {
        clearSeek();
    }
    if (core.lockedIndex() >= count) {
        releaseViewportLock(true);
    }

    commitGeometry(true);
    if (preserveBottom && core.size() > 0) {
        scrollToEnd();
    } else {
        scheduleSync(RequestReason::Initial);
    }
}

void LongListWidget::insertItems(int first,
                                 int count,
                                 InsertViewportPolicy viewportPolicy)
{
    first = std::max(0, std::min(first, core.size()));
    count = std::max(0, count);
    if (count == 0) {
        return;
    }

    const qint64 oldOffset = contentOffset();
    const auto* bar = verticalScrollBar();
    const ViewAnchor anchor = core.anchorForInsert(oldOffset, bar->value() == bar->maximum(),
        bar->maximum() > bar->minimum(), first, count,
        viewportPolicy == InsertViewportPolicy::PreserveVisibleContent);
    core.shiftNavigationForInsert(first, count);

    const bool appending = first == core.size();
    if (!appending)
        cancelResizeRetention();
    if (first == 0 && leadingIndicator) {
        leadingIndicator->hide();
        leadingIndicator.clear();
    }
    core.insert(first, count, defaultHeight);
    // Only a structural shift can change the mapping of existing estimates.
    refreshEstimates(appending ? first : 0);

    if (!appending) {
        QHash<int, QWidget*> shiftedMaterialized;
        shiftedMaterialized.reserve(materialized.size());
        for (auto it = materialized.cbegin(); it != materialized.cend(); ++it) {
            const int shiftedIndex = it.key() >= first ? it.key() + count : it.key();
            shiftedMaterialized.insert(shiftedIndex, it.value());
            widgetIndexes[it.value()] = shiftedIndex;
        }
        materialized = std::move(shiftedMaterialized);

        QSet<int> shiftedDirty;
        for (int index : std::as_const(dirtyGeometry)) {
            shiftedDirty.insert(index >= first ? index + count : index);
        }
        dirtyGeometry = std::move(shiftedDirty);
    }

    QSignalBlocker blocker(verticalScrollBar());
    committingGeometry = true;
    updateScrollBarRange(oldOffset);
    restoreViewport(anchor);
    layoutMaterialized();
    committingGeometry = false;

    lastVisibleRange = {};
    lastMaterializedRange = {};
    scheduleSync(core.hasSeek() ? RequestReason::Seek : RequestReason::Scroll);
    reportPendingRequests();
    emitRangeChanges();
}

void LongListWidget::removeItems(int first, int count)
{
    first = std::max(0, std::min(first, core.size()));
    count = std::max(0, std::min(count, core.size() - first));
    if (count == 0) {
        return;
    }

    cancelResizeRetention();
    if (count == core.size()) {
        stopScrollAnimation();
        momentum = {};
        timedRange = {};
    }
    const int removedLast = first + count - 1;
    const auto* bar = verticalScrollBar();
    const ViewAnchor anchor = core.anchorForRemoval(contentOffset(), bar->value() == bar->maximum(),
        bar->maximum() > bar->minimum(), first, count);
    const bool wasSeeking = core.hasSeek();
    if (core.shiftNavigationForRemoval(first, count)) {
        viewportLockTimer.stop();
        emit viewportLockReleased();
    }
    if (wasSeeking && !core.hasSeek())
        seekTimer.stop();

    const qint64 oldOffset = contentOffset();
    QHash<int, QWidget*> shiftedMaterialized;
    shiftedMaterialized.reserve(materialized.size());
    for (auto it = materialized.cbegin(); it != materialized.cend(); ++it) {
        const int index = it.key();
        QWidget* widget = it.value();
        if (index >= first && index <= removedLast) {
            if (widget) {
                widgetIndexes.remove(widget);
                widget->removeEventFilter(this);
                destroyItemWidget(index, widget);
            }
            continue;
        }

        const int shiftedIndex = index > removedLast ? index - count : index;
        shiftedMaterialized.insert(shiftedIndex, widget);
        if (widget) {
            widgetIndexes[widget] = shiftedIndex;
        }
    }
    materialized = std::move(shiftedMaterialized);

    QSet<int> shiftedDirty;
    for (int index : std::as_const(dirtyGeometry)) {
        if (index >= first && index <= removedLast) {
            continue;
        }
        shiftedDirty.insert(index > removedLast ? index - count : index);
    }
    dirtyGeometry = std::move(shiftedDirty);

    core.remove(first, count);

    QSignalBlocker blocker(verticalScrollBar());
    viewport()->setUpdatesEnabled(false);
    committingGeometry = true;
    updateScrollBarRange(oldOffset);
    restoreViewport(anchor);
    layoutMaterialized();
    committingGeometry = false;
    viewport()->setUpdatesEnabled(true);
    viewport()->update();

    lastVisibleRange = {};
    lastMaterializedRange = {};
    scheduleSync(core.hasSeek() ? RequestReason::Seek : RequestReason::Scroll);
    emitRangeChanges();
}

void LongListWidget::replaceItem(int index)
{
    if (index < 0 || index >= core.size()) {
        return;
    }

    QWidget* previous = materialized.value(index, nullptr);
    const bool wasMaterialized = previous != nullptr;
    const int previousHeight = core.value(index);
    const bool nowAvailable = isModelItemAvailable(index);

    dirtyGeometry.remove(index);
    core.setAvailable(index, nowAvailable, false);
    reportPendingRequests();

    if (!wasMaterialized || !nowAvailable) {
        const ViewAnchor anchor = captureAnchor();
        const qint64 oldOffset = contentOffset();

        QSignalBlocker blocker(verticalScrollBar());
        committingGeometry = true;

        previous = materialized.take(index);
        if (previous) {
            if (hoveredWidget == previous) {
                hoveredWidget.clear();
            }
            widgetIndexes.remove(previous);
            previous->removeEventFilter(this);
            destroyItemWidget(index, previous);
        }

        core.forgetMeasurement(index);
        core.setValue(index, estimatedHeight(index));

        updateScrollBarRange(oldOffset);
        restoreViewport(anchor);
        layoutMaterialized();
        committingGeometry = false;
        scheduleSync(core.hasSeek() ? RequestReason::Seek : RequestReason::Scroll);
        return;
    }

    QWidget* replacement = createItemWidget(index);
    if (!replacement) {
        return;
    }
    replacement->setParent(viewport());

    const QString replacementIdentity = itemIdentity(replacement);
    const int firstHeight = naturalWidgetHeight(replacement);

    if (firstHeight != previousHeight) {
        // A freshly constructed complex row can report a transient sizeHint
        // until its queued child-layout work has run (rich text is a common
        // example). Keep the old identity visible and settle the replacement
        // off-screen for one event-loop turn before deciding that geometry
        // truly changed.
        stageReplacement(previous, replacement, replacementIdentity, index, firstHeight);
        return;
    }

    commitReplacement(previous, replacement, replacementIdentity, index);
}

void LongListWidget::stageReplacement(QWidget* previous,
                                      QWidget* replacement,
                                      const QString& replacementIdentity,
                                      int fallbackIndex,
                                      int observedHeight)
{
    QPointer<QWidget> previousGuard(previous);
    QPointer<QWidget> replacementGuard(replacement);

    QTimer::singleShot(0, this,
                       [this, previousGuard, replacementGuard,
                        replacementIdentity, fallbackIndex, observedHeight] {
        if (!replacementGuard) {
            return;
        }

        int index = replacementIdentity.isEmpty()
            ? fallbackIndex
            : indexOfItemIdentity(replacementIdentity);
        if (index < 0 || index >= core.size() || !previousGuard
            || materialized.value(index, nullptr) != previousGuard.data()
            || !isModelItemAvailable(index)) {
            replacementGuard->deleteLater();
            return;
        }

        const int settledHeight = naturalWidgetHeight(replacementGuard.data());
        if (settledHeight != observedHeight) {
            // The first queued layout pass changed the answer. Give any
            // immediately-following child notification one more turn while the
            // old row remains visible; this is still hidden preparation only.
            QPointer<QWidget> previousAgain(previousGuard);
            QPointer<QWidget> replacementAgain(replacementGuard);
            QTimer::singleShot(0, this,
                               [this, previousAgain, replacementAgain,
                                replacementIdentity, fallbackIndex] {
                if (!replacementAgain) {
                    return;
                }
                int currentIndex = replacementIdentity.isEmpty()
                    ? fallbackIndex
                    : indexOfItemIdentity(replacementIdentity);
                if (currentIndex < 0 || currentIndex >= core.size()
                    || !previousAgain
                    || materialized.value(currentIndex, nullptr)
                        != previousAgain.data()
                    || !isModelItemAvailable(currentIndex)) {
                    replacementAgain->deleteLater();
                    return;
                }
                naturalWidgetHeight(replacementAgain.data());
                commitReplacement(previousAgain.data(),
                                  replacementAgain.data(),
                                  replacementIdentity,
                                  currentIndex);
            });
            return;
        }

        commitReplacement(previousGuard.data(),
                          replacementGuard.data(),
                          replacementIdentity,
                          index);
    });
}

void LongListWidget::commitReplacement(QWidget* previous,
                                       QWidget* replacement,
                                       const QString& replacementIdentity,
                                       int fallbackIndex)
{
    if (!previous || !replacement) {
        if (replacement) {
            replacement->deleteLater();
        }
        return;
    }

    int index = replacementIdentity.isEmpty()
        ? fallbackIndex
        : indexOfItemIdentity(replacementIdentity);
    if (index < 0 || index >= core.size()
        || materialized.value(index, nullptr) != previous
        || !isModelItemAvailable(index)) {
        replacement->deleteLater();
        return;
    }

    const ViewAnchor anchor = measurementAnchor();
    const qint64 oldOffset = contentOffset();
    const int previousHeight = core.value(index);
    const int requestedHeight = naturalWidgetHeight(replacement);
    const int width = std::max(1, viewport()->width());
    if (replacement->height() != requestedHeight
        || replacement->width() != width) {
        replacement->resize(width, requestedHeight);
    }
    const int replacementHeight = std::max(1, replacement->height());
    core.measureHeight(index, replacementHeight);

    if (replacementHeight == previousHeight) {
        const QRect oldRect = previous->geometry();
        const qint64 y64 = core.prefixHeight(index) - contentOffset();
        const int y = static_cast<int>(std::max<qint64>(
            INT_MIN, std::min<qint64>(INT_MAX, y64)));
        const QRect finalRect(0, y, width, replacementHeight);
        const QRect affected = oldRect.united(finalRect);

        if (hoveredWidget == previous) {
            hoveredWidget.clear();
        }
        widgetIndexes.remove(previous);
        previous->removeEventFilter(this);

        replacement->setGeometry(finalRect);
        replacement->installEventFilter(this);
        widgetIndexes.insert(replacement, index);
        materialized[index] = replacement;

        replacement->show();
        if (std::max(1, replacement->height()) != replacementHeight) {
            scheduleGeometryCommit(index);
        }
        destroyItemWidget(index, previous);
        viewport()->update(affected);
        return;
    }

    QSignalBlocker blocker(verticalScrollBar());
    committingGeometry = true;

    materialized.remove(index);
    if (hoveredWidget == previous) {
        hoveredWidget.clear();
    }
    widgetIndexes.remove(previous);
    previous->removeEventFilter(this);

    replacement->installEventFilter(this);
    widgetIndexes.insert(replacement, index);
    materialized.insert(index, replacement);
    replacement->show();
    destroyItemWidget(index, previous);

    updateScrollBarRange(oldOffset);
    restoreViewport(anchor);
    layoutMaterialized();
    committingGeometry = false;

    scheduleSync(core.hasSeek() ? RequestReason::Seek : RequestReason::Scroll);
}

void LongListWidget::refreshEstimates(int first)
{
    if (!heightEstimator)
        return;
    for (int index = first; index < core.size(); ++index) {
        if (!core.isMeasured(index))
            core.setValue(index, heightEstimator(index));
    }
}

void LongListWidget::setDefaultItemHeight(int height)
{
    height = boundedHeight(height);
    if (defaultHeight == height) {
        return;
    }
    defaultHeight = height;
    core.invalidateViewportSync();

    if (heightEstimator)
        refreshEstimates(0);
    else
        core.reestimateUnmeasured(defaultHeight);
    commitGeometry(true);
    scheduleSync(RequestReason::Scroll);
}

void LongListWidget::setMaterializationLimit(int count)
{
    maxMaterializedItems = std::max(1, count);
    core.invalidateViewportSync();
    scheduleSync(RequestReason::Scroll);
}

void LongListWidget::setViewportResidencyEnabled(bool enabled)
{
    if (viewportResidencyEnabled == enabled)
        return;
    viewportResidencyEnabled = enabled;
    cancelResizeRetention();
    core.invalidateViewportSync();
    scheduleSync(RequestReason::Scroll);
}

void LongListWidget::setResizeAnchor(ResizeAnchor anchor)
{
    if (resizePolicy == anchor)
        return;
    resizePolicy = anchor;
    cancelResizeRetention();
}

void LongListWidget::cancelResizeRetention()
{
    resizeQuietTimer.stop();
    resizeState = {};
}

void LongListWidget::setRequestBlockSize(int count)
{
    blockSize = std::max(1, count);
}

void LongListWidget::setPrefetchScreens(int screens)
{
    bufferScreens = std::max(0, screens);
    core.invalidateViewportSync();
    scheduleSync(RequestReason::Scroll);
}

void LongListWidget::setSeekDebounceMs(int milliseconds)
{
    seekDebounceInterval = std::max(0, milliseconds);
    seekTimer.setInterval(seekDebounceInterval);
}

QColor LongListWidget::hoverHighlightOverlayColor() const
{
    QColor highlight = palette().color(QPalette::Highlight);
    highlight.setAlpha(HoverHighlightAlpha);
    return highlight;
}

QColor LongListWidget::hoverHighlightSurfaceColor() const
{
    const QColor base = viewport()->palette().color(viewport()->backgroundRole());
    const QColor highlight = hoverHighlightOverlayColor();
    const qreal alpha = highlight.alphaF();
    return QColor::fromRgbF(
        highlight.redF() * alpha + base.redF() * (1 - alpha),
        highlight.greenF() * alpha + base.greenF() * (1 - alpha),
        highlight.blueF() * alpha + base.blueF() * (1 - alpha), 1);
}

void LongListWidget::setHoverHighlightEnabled(bool enabled)
{
    if (hoverHighlightEnabled == enabled) {
        return;
    }
    hoverHighlightEnabled = enabled;
    if (!hoverHighlightEnabled)
        clearItemHover();
    viewport()->update();
}

void LongListWidget::clearItemHover()
{
    hoverHighlightOverride.clear();
    if (hoveredWidget) {
        const int previousIndex = widgetIndexes.value(hoveredWidget.data(), -1);
        hoveredWidget.clear();
        emit hoveredItemChanged(previousIndex, -1);
    }
    viewport()->update();
}

void LongListWidget::setHoverHighlightOverride(QWidget* widget)
{
    if (widget && !widgetIndexes.contains(widget)) {
        widget = nullptr;
    }
    if (hoverHighlightOverride.data() == widget) {
        return;
    }
    hoverHighlightOverride = widget;
    viewport()->update();
}

void LongListWidget::setRangeAvailable(int first, int last, bool isAvailable, Measurement measurement)
{
    const bool preserveMeasurement = measurement == Measurement::Preserve;
    if (core.size() <= 0) {
        return;
    }
    first = std::max(0, first);
    last = std::min(core.size() - 1, last);
    if (last < first) {
        return;
    }

    // A measured height belongs to the concrete logical identity that produced
    // it. If a provisional identity leaves a slot, that measurement must not be
    // reused as if it described the unknown item that will eventually occupy the
    // slot. Capture viewport intent before resetting any such height.
    const ViewAnchor anchor = !isAvailable && !preserveMeasurement ? captureAnchor() : ViewAnchor();
    const qint64 oldOffset = contentOffset();
    bool geometryChanged = false;

    for (int index = first; index <= last; ++index) {
        core.setAvailable(index, isAvailable);
        if (!isAvailable) {
            QWidget* widget = materialized.take(index);
            if (widget) {
                widgetIndexes.remove(widget);
                widget->removeEventFilter(this);
                destroyItemWidget(index, widget);
            }
            dirtyGeometry.remove(index);
            if (!preserveMeasurement && core.forgetMeasurement(index)) {
                core.setValue(index, estimatedHeight(index));
                geometryChanged = true;
            }
        }
    }

    if (geometryChanged) {
        QSignalBlocker blocker(verticalScrollBar());
        viewport()->setUpdatesEnabled(false);
        committingGeometry = true;
        updateScrollBarRange(oldOffset);
        restoreViewport(anchor, materialized.contains(core.seekTarget()));
        layoutMaterialized();
        committingGeometry = false;
        viewport()->setUpdatesEnabled(true);
        viewport()->update();
        emitRangeChanges();
    }

    reportPendingRequests();
    scheduleSync(core.hasSeek() ? RequestReason::Seek : RequestReason::Scroll);
}

bool LongListWidget::isItemAvailable(int index) const
{
    return core.isAvailable(index);
}

void LongListWidget::resolveSeekTarget(int index, quint64 generation)
{
    if (!core.resolveSeek(index, generation)) return;
    QSignalBlocker blocker(verticalScrollBar());
    restoreSeekTarget();
    scheduleSync(RequestReason::Seek);
}

void LongListWidget::finishRangeRequest(int first, int last)
{
    if (timedRange.first == first && timedRange.last == last) {
        if (first >= 0 && last < core.size() && (core.isAvailable(first) || core.isAvailable(last)))
            momentum.recordLatency(ScrollMomentum::nowMs() - requestStarted);
        timedRange = {};
    }
    core.clearPendingRequest(first, last);
    reportPendingRequests();
    emit rangeRequestFinished(first, last);

    if (core.shouldSyncAfterCompletion(visibleRange())) {
        // Concrete off-target progress can establish a better semantic anchor.
        // Re-evaluate once after pending suppression is released. A completion
        // with no progress deliberately does not schedule another transport
        // attempt: source-side cursor convergence owns that responsibility and
        // the view must never turn a failed seek into an HTTP polling loop.
        scheduleSync(core.hasSeek() ? RequestReason::Seek : RequestReason::Scroll);
    }
}

void LongListWidget::itemsChanged(int first, int last)
{
    first = std::max(0, first);
    last = std::min(core.size() - 1, last);
    for (int index = first; index <= last; ++index) {
        if (materialized.contains(index)) {
            dirtyGeometry.insert(index);
        }
    }
    scheduleGeometryCommit();
}

void LongListWidget::commitItemGeometryNow(int index)
{
    QWidget* widget = materialized.value(index, nullptr);
    if (!widget || index < 0 || index >= core.size()) {
        return;
    }

    if (committingGeometry || synchronizing) {
        scheduleGeometryCommit(index);
        return;
    }

    const ViewAnchor anchor = measurementAnchor();
    const qint64 oldOffset = contentOffset();

    QSignalBlocker blocker(verticalScrollBar());
    committingGeometry = true;

    dirtyGeometry.remove(index);
    const bool geometryChanged = measureWidget(index, widget);

    if (geometryChanged) {
        updateScrollBarRange(oldOffset);
        restoreViewport(anchor, materialized.contains(core.seekTarget()));
        layoutMaterialized();
    }

    committingGeometry = false;

    if (geometryChanged) {
        if (core.hasSeek()) {
            scheduleSync(RequestReason::Seek);
        } else {
            scheduleViewportSyncIfNeeded(RequestReason::Scroll);
        }
        emitRangeChanges();
    }
}

QWidget* LongListWidget::itemWidget(int index) const
{
    return materialized.value(index, nullptr);
}

QVector<int> LongListWidget::materializedIndices() const
{
    QVector<int> result;
    result.reserve(materialized.size());
    for (auto it = materialized.cbegin(); it != materialized.cend(); ++it) {
        result.push_back(it.key());
    }
    std::sort(result.begin(), result.end());
    return result;
}

LongListWidget::Range LongListWidget::visibleRange() const
{
    return core.visibleRange(contentOffset(), viewport()->height());
}

LongListWidget::Range LongListWidget::materializedRange() const
{
    Range result;
    const QVector<int> indices = materializedIndices();
    if (!indices.isEmpty()) {
        result.first = indices.first();
        result.last = indices.last();
    }
    return result;
}

qint64 LongListWidget::contentHeight() const
{
    return core.totalHeight();
}

int LongListWidget::viewportCenterIndex() const
{
    return viewport()->height() > 0
        ? indexAtViewportPosition(viewport()->height() / 2)
        : -1;
}

bool LongListWidget::captureSemanticAnchorFraction(int index,
                                                    SemanticAnchorPoint point,
                                                    qreal& fraction) const
{
    return core.captureSemanticAnchorFraction(index,
        static_cast<LongListCore::SemanticAnchorPoint>(point),
        contentOffset(), viewport()->height(), fraction);
}

LongListWidget::ItemVisibilities LongListWidget::itemVisibility(int index) const
{
    const QWidget* widget = materialized.value(index, nullptr);
    if (!widget)
        return {};
    // Qt5-compatible flag conversion; the enum values match the core.
    return ItemVisibilities(static_cast<ItemVisibility>(
        core.visibility(widget->y(), widget->height(), viewport()->height())));
}

int LongListWidget::indexAtViewportPosition(int viewportY) const
{
    if (core.size() <= 0) {
        return -1;
    }
    const qint64 pixel = contentOffset() + std::max(0, viewportY);
    return pixel < 0 ? -1 : core.indexAtPixel(pixel);
}

qint64 LongListWidget::alignedContentOffset(int index, Alignment alignment) const
{
    return core.alignedOffset(index, static_cast<LongListCore::Alignment>(alignment),
                                 contentOffset(), viewport()->height());
}

void LongListWidget::scrollToIndex(int index, Alignment alignment)
{
    if (index < 0 || index >= core.size()) {
        return;
    }

    stopScrollAnimation();
    core.setEndIntent(false);

    if (hasViewportLock() && core.lockedIndex() != index) {
        releaseViewportLock(true);
    }

    clearSeek();
    const qint64 target = alignedContentOffset(index, alignment);

    internalScrollChange = true;
    verticalScrollBar()->setValue(scrollValueForContentOffset(target));
    internalScrollChange = false;
    layoutMaterialized();
    if (hasViewportLock() && core.lockedIndex() == index) {
        captureViewportLockFraction();
    }
    scheduleSync(RequestReason::EnsureVisible);
}

void LongListWidget::scrollToEnd()
{
    stopScrollAnimation();
    // A short estimated list can fit until its rich-text rows settle. Retain
    // explicit end intent even though setting the scrollbar to zero is a no-op.
    core.setEndIntent(true);
    if (hasViewportLock()) {
        releaseViewportLock(true);
    }
    clearSeek();
    internalScrollChange = true;
    verticalScrollBar()->setValue(verticalScrollBar()->maximum());
    internalScrollChange = false;
    layoutMaterialized();
    scheduleSync(RequestReason::EnsureVisible);
}

void LongListWidget::scrollToEndAnimated(int durationMs)
{
    cancelResizeRetention();
    if (hasViewportLock()) {
        releaseViewportLock(true);
    }
    clearSeek();

    QScrollBar* bar = verticalScrollBar();
    const qint64 distance = maximumContentOffset() - contentOffset();
    if (!smoothScrolling || durationMs <= 0 || distance <= 0) {
        scrollToEnd();
        return;
    }

    // Long-distance animation is disorienting and keeps unrelated history in
    // motion. The animated path is intended for a nearby appended tail (for
    // example one optimistic outgoing row just below the viewport).
    if (distance > std::max(1, viewport()->height())) {
        scrollToEnd();
        return;
    }

    stopScrollAnimation();
    scrollAnimationStartValue = bar->value();
    scrollAnimation.setDuration(std::max(1, durationMs));
    scrollAnimation.start();
}

bool LongListWidget::lockViewportToItem(int index,
                                        Alignment alignment,
                                        int quietPeriodMs)
{
    if (index < 0 || index >= core.size()) {
        clearViewportLock();
        return false;
    }

    // Replace any previous lock without reporting an intermediate unlock to the
    // domain layer. Geometry outside the target keeps the target at the current
    // screen Y; a later target-height change re-applies this semantic alignment.
    releaseViewportLock(false);
    scrollToIndex(index, alignment);

    if (!core.beginViewportLock(index, static_cast<LongListCore::Alignment>(alignment),
                                quietPeriodMs, contentOffset(), viewport()->height()))
        return false;
    touchViewportLock();
    return true;
}

bool LongListWidget::lockViewportToSemanticAnchor(int index,
                                                   SemanticAnchorPoint point,
                                                   qreal fraction,
                                                   int quietPeriodMs)
{
    if (!std::isfinite(static_cast<double>(fraction))
        || !lockViewportToItem(index,
                              point == SemanticAnchorPoint::ItemBottom
                                  ? Alignment::Bottom : Alignment::Center,
                              quietPeriodMs)) {
        return false;
    }
    if (!core.setSemanticAnchor(static_cast<LongListCore::SemanticAnchorPoint>(point), fraction))
        return false;
    QSignalBlocker blocker(verticalScrollBar());
    restoreViewportLock();
    layoutMaterialized();
    viewport()->update();
    scheduleSync(RequestReason::EnsureVisible);
    return true;
}

bool LongListWidget::remapViewportLockedItem(int index)
{
    if (!hasViewportLock() || index < 0 || index >= core.size()) {
        return false;
    }
    if (core.lockedIndex() == index) {
        touchViewportLock();
        return true;
    }

    // An authoritative source remap changes identity, not navigation intent.
    // Adopt the destination's current height before restoring so the remap
    // itself preserves screen Y. Any later real height change can then trigger
    // semantic realignment normally.
    core.remapViewportLock(index, true);
    QSignalBlocker blocker(verticalScrollBar());
    viewport()->setUpdatesEnabled(false);
    restoreViewportLock();
    layoutMaterialized();
    viewport()->setUpdatesEnabled(true);
    viewport()->update();
    touchViewportLock();
    scheduleSync(RequestReason::EnsureVisible);
    return true;
}

void LongListWidget::clearViewportLock()
{
    releaseViewportLock(true);
}

void LongListWidget::destroyItemWidget(int, QWidget* widget)
{
    if (widget) {
        widget->hide();
        widget->deleteLater();
    }
}

bool LongListWidget::eventFilter(QObject* watched, QEvent* event)
{
    const auto it = widgetIndexes.constFind(watched);
    if (it != widgetIndexes.cend()) {
        if (event->type() == QEvent::Enter && hoverHighlightEnabled) {
            QWidget* current = qobject_cast<QWidget*>(watched);
            if (current && hoveredWidget.data() != current) {
                const int previousIndex = widgetIndexes.value(hoveredWidget.data(), -1);
                hoveredWidget = current;
                emit hoveredItemChanged(previousIndex, it.value());
            }
            viewport()->update();
        } else if ((event->type() == QEvent::Leave || event->type() == QEvent::Hide)
                   && hoveredWidget.data() == watched) {
            const int previousIndex = it.value();
            hoveredWidget.clear();
            emit hoveredItemChanged(previousIndex, -1);
            viewport()->update();
        }

        if ((event->type() == QEvent::LayoutRequest || event->type() == QEvent::Resize)
            && !synchronizing && !committingGeometry) {
            scheduleGeometryCommit(it.value());
        }
    }
    return QAbstractScrollArea::eventFilter(watched, event);
}

void LongListWidget::paintEvent(QPaintEvent* event)
{
    QAbstractScrollArea::paintEvent(event);

    QWidget* highlightWidget = hoverHighlightOverride
        ? hoverHighlightOverride.data() : hoveredWidget.data();
    if (!hoverHighlightEnabled || !highlightWidget
        || !highlightWidget->isVisible()) {
        return;
    }

    const QColor background = hoverHighlightOverlayColor();
    QPainter painter(viewport());
    const QRect area = hoverHighlightRect(highlightWidget);
    if (!area.isEmpty())
        painter.fillRect(area, background);
}

void LongListWidget::resizeEvent(QResizeEvent* event)
{
    const ViewAnchor anchor = captureAnchor();
    core.invalidateViewportSync();
    if (resizePolicy != ResizeAnchor::Top && (!resizeQuietTimer.isActive()
        || (!resizeState.atEnd && resizeState.index < 0))) {
        resizeState = captureResizeAnchor(event->oldSize().height());
    }
    if (resizePolicy != ResizeAnchor::Top || viewportResidencyEnabled)
        resizeQuietTimer.start();

    // Preserve the default adapter's established resize ordering unless
    // the client explicitly requests the viewport-relative policy.
    const bool specialResize = viewportResidencyEnabled || resizePolicy != ResizeAnchor::Top;
    if (!specialResize)
        QAbstractScrollArea::resizeEvent(event);
    const qint64 oldOffset = contentOffset();
    QSignalBlocker blocker(verticalScrollBar());
    viewport()->setUpdatesEnabled(false);
    committingGeometry = true;
    if (specialResize)
        QAbstractScrollArea::resizeEvent(event);
    if (viewportResidencyEnabled) {
        settleVisibleWidthGeometry(anchor, oldOffset);
    } else {
        for (auto it = materialized.cbegin(); it != materialized.cend(); ++it)
            dirtyGeometry.insert(it.key());
        QSet<int> dirtyBatch;
        dirtyBatch.swap(dirtyGeometry);
        for (int index : std::as_const(dirtyBatch)) {
            if (QWidget* widget = materialized.value(index, nullptr))
                measureWidget(index, widget);
        }
        updateScrollBarRange(oldOffset);
        restoreViewport(resizeViewAnchor(anchor));
    }
    layoutMaterialized();
    committingGeometry = false;
    viewport()->setUpdatesEnabled(true);
    viewport()->update();

    emitRangeChanges(VisibilityChangeReason::LayoutChange);
    scheduleSync(RequestReason::Scroll);
}

LongListWidget::ResizeState LongListWidget::captureResizeAnchor(int oldViewportHeight) const
{
    ResizeState result;
    if (core.size() <= 0)
        return result;
    if (oldViewportHeight <= 0)
        oldViewportHeight = viewport()->height();
    const auto* bar = verticalScrollBar();
    const auto maximum = core.maximumOffset(oldViewportHeight);
    const auto offset = LongListCore::offsetForScrollValue(bar->value(), maximum, bar->maximum());
    const auto anchor = core.captureViewportAnchor(offset, offset >= maximum, maximum > 0);
    if (anchor.kind == ViewAnchor::Bottom) {
        result.atEnd = true;
        return result;
    }
    if (resizePolicy == ResizeAnchor::Bottom) {
        // Preserve the clipped amount of the last visible row. This is
        // independent of following the live end of the list.
        const auto bottom = offset + oldViewportHeight;
        result.index = core.indexAtPixel(bottom - 1);
        result.bottomOffset = bottom - core.prefixHeight(result.index + 1);
        return result;
    }
    result.index = core.logicalTarget(offset, oldViewportHeight);
    core.captureSemanticAnchorFraction(result.index, LongListCore::SemanticAnchorPoint::ItemCenter,
                                       offset, oldViewportHeight, result.fraction);
    return result;
}

LongListWidget::ViewAnchor LongListWidget::resizeViewAnchor(const ViewAnchor& fallback) const
{
    if (resizePolicy == ResizeAnchor::Top || !resizeQuietTimer.isActive())
        return fallback;
    if (resizeState.atEnd)
        return { ViewAnchor::Bottom, -1, 0 };
    const int index = resizeState.index;
    if (index < 0 || index >= core.size())
        return fallback;
    if (resizePolicy == ResizeAnchor::Bottom)
        return { ViewAnchor::ItemBottom, index, resizeState.bottomOffset - viewport()->height() };
    const qint64 offset = core.lockedOffset(index, viewport()->height(), 0, true,
        LongListCore::SemanticAnchorPoint::ItemCenter, resizeState.fraction);
    return { ViewAnchor::Item, index, offset - core.prefixHeight(index) };
}

void LongListWidget::settleVisibleWidthGeometry(const ViewAnchor& fallback, qint64 oldOffset)
{
    // Restore the chosen viewport against the new dimensions first, then
    // measure only newly visible rows; reflow may expose another row.
    updateScrollBarRange(oldOffset);
    restoreViewport(resizeViewAnchor(fallback));
    for (int pass = 0; pass <= materialized.size(); ++pass) {
        bool measuredAny = false;
        const Range visible = visibleRange();
        for (int index = visible.first; visible.isValid() && index <= visible.last; ++index) {
            if (QWidget* widget = materialized.value(index, nullptr)) {
                if (widget->width() == viewport()->width() && !dirtyGeometry.contains(index))
                    continue;
                dirtyGeometry.remove(index);
                measureWidget(index, widget);
                measuredAny = true;
            }
        }
        updateScrollBarRange(oldOffset);
        restoreViewport(resizeViewAnchor(fallback));
        if (!measuredAny)
            break;
    }
}

ScrollMomentum::Plan LongListWidget::scrollPlan() const
{
    return momentum.plan(viewport()->height(), visibleRange().count());
}

void LongListWidget::setSmoothScrollingEnabled(bool enabled)
{
    if (smoothScrolling == enabled) return;
    smoothScrolling = enabled;
    if (!enabled) {
        stopScrollAnimation();
        QScroller::ungrabGesture(viewport());
        return;
    }
    // Leave mouse drags available for text selection.
    QScroller::grabGesture(viewport(), QScroller::TouchGesture);
    auto* scroller = QScroller::scroller(viewport());
    auto properties = scroller->scrollerProperties();
    properties.setScrollMetric(QScrollerProperties::VerticalOvershootPolicy,
                               QVariant::fromValue(QScrollerProperties::OvershootAlwaysOff));
    scroller->setScrollerProperties(properties);
}

void LongListWidget::animateScrollStep(int delta)
{
    steppingRows = false;
    if (!smoothScrolling) {
        noteUserScrollStarted();
        noteScrollDirection(delta);
        userScrollApplying = true;
        verticalScrollBar()->setValue(verticalScrollBar()->value() + delta);
        userScrollApplying = false;
        if (delta) emit userScrollStep(delta > 0 ? 1 : -1);
        return;
    }
    QScroller::scroller(viewport())->stop();
    const auto previous = scrollPlan();
    noteUserScrollStarted(true);
    auto* bar = verticalScrollBar();
    if (momentum.impulse(delta, bar->minimum() - bar->value(), bar->maximum() - bar->value())) {
        const auto next = scrollPlan();
        if (next.screens > 1 && (next.direction != previous.direction || next.screens > previous.screens))
            scheduleSync(RequestReason::Scroll);
        // Keep Qt's animation clock running even when pulses arrive faster than frames.
        if (momentumAnimation.state() == QAbstractAnimation::Running)
            momentumAnimation.setCurrentTime(0);
        else
            momentumAnimation.start();
    } else if (delta) {
        // Outward input at an unmoving boundary is a demand, not a change
        // of the geometric anchor or an active fling.
        stopScrollAnimation();
        emit userScrollStep(delta > 0 ? 1 : -1);
    }
}

int LongListWidget::adjacentBottomIndex(int direction) const
{
    // A burst of key presses steps from the pending bottom, even before the first frame.
    const auto* bar = verticalScrollBar();
    const int carry = steppingRows && momentumAnimation.state() == QAbstractAnimation::Running ? momentum.pendingDelta() : 0;
    const auto value = qBound(qint64(bar->minimum()), qint64(bar->value()) + carry, qint64(bar->maximum()));
    const auto offset = contentOffsetForScrollValue(int(value));
    const int last = core.visibleRange(offset, viewport()->height()).last;
    if (last < 0) return -1;
    if (direction < 0) return last - 1;
    return alignedContentOffset(last, Alignment::Bottom) > offset ? last : last + 1;
}

void LongListWidget::scrollToUserBottom(int index, int direction)
{
    clearSeek();
    if (itemCount()) {
        const auto target = index < 0 ? alignedContentOffset(0, Alignment::Top)
            : alignedContentOffset(qMin(index, itemCount() - 1), Alignment::Bottom);
        const int delta = scrollValueForContentOffset(target) - verticalScrollBar()->value();
        if (delta) {
            // The new delta already includes pending travel. Keep the timer cadence.
            momentum.stop();
            animateScrollStep(delta);
            steppingRows = smoothScrolling;
            return;
        }
    }
    noteUserScrollStarted();
    noteScrollDirection(direction);
    emit userScrollStep(direction);
}

void LongListWidget::scrollByUserStep(int delta)
{
    clearSeek();
    animateScrollStep(delta);
}

void LongListWidget::keyPressEvent(QKeyEvent* event)
{
    const bool up = event->matches(QKeySequence::MoveToPreviousPage);
    if (up || event->matches(QKeySequence::MoveToNextPage)) {
        scrollByUserStep(up ? -verticalScrollBar()->pageStep() : verticalScrollBar()->pageStep());
        event->accept();
        return;
    }
    QAbstractScrollArea::keyPressEvent(event);
}

namespace {
bool preciseWheelDelta(const QWheelEvent& event)
{
    if (!event.pixelDelta().y())
        return false;
    if (!event.angleDelta().y() || event.phase() != Qt::NoScrollPhase)
        return true;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    if (const auto* device = event.pointingDevice())
        return device->type() == QInputDevice::DeviceType::TouchPad;
#endif
    return false;
}
}

void LongListWidget::applyPixelScroll(int delta)
{
    const auto now = ScrollMomentum::nowMs();
    const auto elapsed = now - lastPixelTime;
    lastPixelTime = now;
    noteScrollDirection(delta);
    momentum.observe(1000.0 * delta / (elapsed > 0 && elapsed < 100 ? elapsed : 16), 0, now);
    userScrollApplying = true;
    verticalScrollBar()->setValue(verticalScrollBar()->value() + delta);
    userScrollApplying = false;
    emit userScrollStep(delta > 0 ? 1 : -1);
}

bool LongListWidget::viewportEvent(QEvent* event)
{
    if (event->type() == QEvent::ScrollPrepare) {
        const bool handled = QAbstractScrollArea::viewportEvent(event);
        lastTouchPosition = qRound(static_cast<QScrollPrepareEvent*>(event)->contentPos().y());
        return handled;
    }
    if (event->type() == QEvent::Scroll) {
        auto* scroll = static_cast<QScrollEvent*>(event);
        if (scroll->scrollState() == QScrollEvent::ScrollStarted) {
            clearSeek();
            momentumAnimation.stop();
            momentum.stop();
            lastPixelTime = 0;
            noteUserScrollStarted(true);
        }
        // History may have been prepended since Qt prepared this gesture.
        const int position = qRound(scroll->contentPos().y());
        const int delta = position - lastTouchPosition;
        lastTouchPosition = position;
        if (delta) applyPixelScroll(delta);
        event->accept();
        return true;
    }
    return QAbstractScrollArea::viewportEvent(event);
}

void LongListWidget::changeEvent(QEvent* event)
{
    QAbstractScrollArea::changeEvent(event);
    if (event->type() == QEvent::FontChange)
        updateScrollLineStep();
}

void LongListWidget::wheelEvent(QWheelEvent* event)
{
    clearSeek();
    if (event->phase() == Qt::ScrollBegin) {
        stopScrollAnimation();
        lastPixelTime = 0;
    }

    // Native pixel gestures already include the platform's acceleration and inertia.
    if (preciseWheelDelta(*event)) {
        noteUserScrollStarted();
        applyPixelScroll(-event->pixelDelta().y());
        event->accept();
        return;
    }

    const QPoint angle = event->angleDelta();
    if (!angle.y() || std::abs(angle.x()) > std::abs(angle.y())) {
        QAbstractScrollArea::wheelEvent(event);
        return;
    }

    auto* bar = verticalScrollBar();
    const int before = bar->value();
    int delta;
    {
        // Let Qt handle wheel lines, modifiers, fractional detents and page limits.
        // Commit only the resulting motion through the list's user-scroll path.
        const QSignalBlocker blocker(bar);
        QAbstractScrollArea::wheelEvent(event);
        delta = bar->value() - before;
        bar->setValue(before);
    }
    if (!delta) {
        // Qt cannot move at an edge, but an outward gesture can request history.
        if (event->isAccepted())
            return;
        const int direction = (angle.y() > 0) == bar->invertedControls() ? -1 : 1;
        if (before != (direction < 0 ? bar->minimum() : bar->maximum()))
            return;
        delta = direction;
    }
    if (animateWheelSteps() && event->phase() == Qt::NoScrollPhase) {
        animateScrollStep(delta);
    } else {
        noteUserScrollStarted();
        applyPixelScroll(delta);
    }
    event->accept();
}

void LongListWidget::scheduleSync(RequestReason reason)
{
    if (reason == RequestReason::Seek
        || pendingSyncReason == RequestReason::Initial
        || reason == RequestReason::EnsureVisible) {
        pendingSyncReason = reason;
    } else if (pendingSyncReason != RequestReason::Seek) {
        pendingSyncReason = reason;
    }
    if (!syncTimer.isActive()) {
        syncTimer.start(0);
    }
}

void LongListWidget::scheduleViewportSyncIfNeeded(RequestReason reason, int scrollValue)
{
    if (core.hasSeek()) {
        scheduleSync(RequestReason::Seek);
        return;
    }

    const auto plan = core.planSync(desiredRangeForViewport(scrollValue), maxMaterializedItems);
    if (core.needsViewportSync(plan.desired)) {
        scheduleSync(reason);
    }
}

void LongListWidget::synchronize()
{
    if (synchronizing || core.size() <= 0) {
        if (core.size() <= 0) {
            core.invalidateViewportSync();
        }
        emitRangeChanges();
        return;
    }

    synchronizing = true;
    const RequestReason reason = core.hasSeek() ? RequestReason::Seek : pendingSyncReason;
    pendingSyncReason = RequestReason::Scroll;
    const auto plan = core.planSync(
        core.hasSeek() ? desiredRangeForSeek() : desiredRangeForViewport(), maxMaterializedItems);
    if (!plan.seek)
        core.noteViewportSync(plan.desired);
    synchronizeRange(plan.desired, reason, plan.generation, plan.seek);
    synchronizing = false;

    // Measuring the first real rows can expose additional logical rows around
    // a seek target. Re-evaluate that changed geometry even if the source has
    // already finished the original demand; no further availability signal is
    // guaranteed. This is one layout update, not a retry of an unchanged gap.
    if (core.needsSyncAfterMeasurement(plan,
            core.hasSeek() ? desiredRangeForSeek() : desiredRangeForViewport(), maxMaterializedItems)) {
        scheduleSync(reason);
    }
}

void LongListWidget::synchronizeRange(const Range& desired,
                                      RequestReason reason,
                                      quint64 generation,
                                      bool centerSeekTarget)
{
    if (!desired.isValid()) {
        emitRangeChanges();
        return;
    }

    const ViewAnchor anchor = measurementAnchor();
    const qint64 oldOffset = contentOffset();
    QSignalBlocker blocker(verticalScrollBar());

    // synchronizeRange() is one synchronous event-loop transaction. Painting
    // cannot occur between materialization, anchor restoration and final child
    // geometry unless we explicitly re-enter the event loop, which we do not.
    // Disabling/re-enabling viewport updates here only invalidates the entire
    // viewport and makes every post repaint on ordinary tail materialization.
    materializeAvailable(desired);
    evictOutside(desired, centerSeekTarget ? core.seekTarget() : desired.center());
    updateScrollBarRange(oldOffset);
    restoreViewport(resizeViewAnchor(anchor), centerSeekTarget && materialized.contains(core.seekTarget()));
    layoutMaterialized();

    auto demand = desired;
    if (reason == RequestReason::Scroll && !core.hasSeek() && !core.hasPendingRequests()) {
        demand = ScrollMomentum::demand(desired, visibleRange(), core.size(), scrollPlan(),
            [this](int i) { return core.isAvailable(i); });
    }
    requestMissing(demand, reason, generation);
    emitRangeChanges(centerSeekTarget || reason == RequestReason::EnsureVisible
                         ? VisibilityChangeReason::ProgrammaticScroll
                         : VisibilityChangeReason::LayoutChange);
}

LongListWidget::Range LongListWidget::desiredRangeForViewport(int scrollValue) const
{
    const qint64 top = scrollValue >= 0
        ? contentOffsetForScrollValue(scrollValue) : contentOffset();
    return core.desiredRange(top, viewport()->height(), bufferScreens);
}

LongListWidget::Range LongListWidget::desiredRangeForSeek() const
{
    if (!core.hasSeek() || core.size() <= 0)
        return {};
    const bool ready = materialized.contains(core.seekTarget());
    const qint64 top = ready ? contentOffsetForScrollValue(scrollValueForContentOffset(
        core.seekOffset(core.seekTarget(), viewport()->height()))) : 0;
    return core.seekRange(core.seekTarget(), blockSize, ready, top, viewport()->height(), bufferScreens);
}

void LongListWidget::materializeAvailable(const Range& range)
{
    for (int index = range.first; index <= range.last; ++index) {
        if (!core.isAvailable(index) || materialized.contains(index)) {
            continue;
        }

        QWidget* widget = createItemWidget(index);
        if (!widget) {
            continue;
        }
        widget->setParent(viewport());
        widget->installEventFilter(this);
        widgetIndexes.insert(widget, index);
        materialized.insert(index, widget);

        // Deliver the first show at the viewport width so wrapping rows
        // do not lay out once at the factory size and immediately reflow.
        const int width = std::max(1, viewport()->width());
        widget->resize(width, std::max(1, core.value(index)));
        widget->show();
        if (QLayout* layout = widget->layout()) {
            layout->activate();
        }
        measureWidget(index, widget);
    }
}

void LongListWidget::evictOutside(const Range& keepRange, int preferredCenter)
{
    // Compact lists normally retain only the desired range. During a resize
    // burst, keep nearby existing rows subject to the same hard budget.
    const int budget = viewportResidencyEnabled && !resizeQuietTimer.isActive()
        ? 0 : maxMaterializedItems;
    if (materialized.size() <= budget)
        return;

    const auto victims = LongListCore::evictionPlan(
        materializedIndices(), keepRange, preferredCenter, budget);
    for (int index : victims) {
        QWidget* widget = materialized.take(index);
        if (!widget)
            continue;
        dirtyGeometry.remove(index);
        widgetIndexes.remove(widget);
        widget->removeEventFilter(this);
        destroyItemWidget(index, widget);
    }
}

void LongListWidget::setLeadingSpacer(QWidget* indicator)
{
    if (leadingIndicator == indicator)
        return;
    if (leadingIndicator)
        leadingIndicator->hide();
    leadingIndicator = indicator;
    const auto offset = contentOffset();
    QSignalBlocker blocker(verticalScrollBar());
    updateScrollBarRange(indicator && offset == 0 ? -defaultHeight : offset);
    layoutMaterialized();
    scheduleSync(RequestReason::Scroll);
    emitRangeChanges();
}

void LongListWidget::layoutMaterialized()
{
    if (leadingIndicator) {
        const int exposed = std::max(0, -verticalScrollBar()->value());
        leadingIndicator->move((viewport()->width() - leadingIndicator->width()) / 2,
                               exposed - (defaultHeight + leadingIndicator->height()) / 2);
        leadingIndicator->setVisible(exposed > 0 && leadingIndicator->y() + leadingIndicator->height() > 0);
    }
    if (materialized.isEmpty()) {
        return;
    }

    const qint64 top = contentOffset();
    const int width = std::max(1, viewport()->width());
    const Range visible = viewportResidencyEnabled ? visibleRange() : Range();
    for (auto it = materialized.begin(); it != materialized.end(); ++it) {
        const int index = it.key();
        QWidget* widget = it.value();
        if (!widget) {
            continue;
        }
        const qint64 y64 = core.prefixHeight(index) - top;
        const int y = static_cast<int>(std::max<qint64>(INT_MIN,
            std::min<qint64>(INT_MAX, y64)));
        if (viewportResidencyEnabled && widget->width() != width) {
            widget->move(0, y);
            if (visible.contains(index))
                scheduleGeometryCommit(index);
            continue;
        }
        widget->setGeometry(0, y, width, core.value(index));
        // Qt can constrain the requested geometry, including during child reflow.
        // Reconcile the accepted height in an anchor-preserving transaction.
        if (std::max(1, widget->height()) != core.value(index)) {
            scheduleGeometryCommit(index);
        }
    }
}

int LongListWidget::naturalWidgetHeight(QWidget* widget)
{
    if (!widget) {
        return 0;
    }

    const int width = std::max(1, viewport()->width());
    if (widget->width() != width) {
        widget->resize(width, std::max(1, widget->height()));
    }
    if (QLayout* layout = widget->layout()) {
        layout->activate();
    }
    widget->updateGeometry();

    const int heightForWidth = widget->heightForWidth(width);
    const int desiredHeight = std::max({
        1,
        heightForWidth,
        widget->sizeHint().height(),
        widget->minimumSizeHint().height(),
        widget->minimumHeight(),
    });
    return std::max(1, std::min(desiredHeight, widget->maximumHeight()));
}

bool LongListWidget::measureWidget(int index, QWidget* widget)
{
    if (!widget || index < 0 || index >= core.size()) {
        return false;
    }

    const int width = std::max(1, viewport()->width());
    const int height = naturalWidgetHeight(widget);
    if (widget->height() != height || widget->width() != width) {
        widget->resize(width, height);
    }
    // The index describes real row geometry, not just the requested size.
    return core.measureHeight(index, widget->height());
}

void LongListWidget::scheduleGeometryCommit(int index)
{
    if (index >= 0) {
        dirtyGeometry.insert(index);
    }
    if (!geometryTimer.isActive()) {
        geometryTimer.start(0);
    }
}

void LongListWidget::commitGeometry(bool heightIndexChanged)
{
    if (committingGeometry || synchronizing) {
        if (!geometryTimer.isActive()) {
            geometryTimer.start(0);
        }
        return;
    }

    const ViewAnchor anchor = measurementAnchor();
    const qint64 oldOffset = contentOffset();
    QSignalBlocker blocker(verticalScrollBar());
    committingGeometry = true;

    bool geometryChanged = heightIndexChanged;
    // Measuring a child can synchronously enqueue another geometry change.
    // Consume only this batch so those notifications survive.
    QSet<int> dirtyBatch;
    dirtyBatch.swap(dirtyGeometry);
    for (int index : std::as_const(dirtyBatch)) {
        if (QWidget* widget = materialized.value(index, nullptr)) {
            if (viewportResidencyEnabled && widget->width() != viewport()->width()
                && !visibleRange().contains(index))
                continue;
            geometryChanged = measureWidget(index, widget) || geometryChanged;
        }
    }

    if (geometryChanged) {
        updateScrollBarRange(oldOffset);
        restoreViewport(resizeViewAnchor(anchor), materialized.contains(core.seekTarget()));
        layoutMaterialized();
    }

    committingGeometry = false;

    // Structural HeightIndex changes (item-count/default-estimate changes)
    // are real geometry changes even when no concrete row is dirty. They must
    // update the scrollbar range. LayoutRequest/Resize, by contrast, is only a
    // hint that geometry *might* have changed.
    // Hover affordances and other child-widget activity can emit that hint while
    // the row's measured height remains identical. A no-op remeasure must not
    // wake sparse-range demand, otherwise ordinary mouse movement can turn an
    // unresolved off-screen gap into repeated transport requests.
    if (!geometryChanged) {
        return;
    }

    viewport()->update();
    if (core.hasSeek()) {
        scheduleSync(RequestReason::Seek);
    } else {
        scheduleViewportSyncIfNeeded(RequestReason::Scroll);
    }
    emitRangeChanges();
}

void LongListWidget::requestMissing(const Range& desired,
                                    RequestReason reason,
                                    quint64 generation)
{
    // Reserve immediately before each signal. A synchronous response can
    // update the next run's availability, so do not pre-plan all requests.
    Range remaining = desired;
    while (remaining.isValid()) {
        const auto next = core.takeMissingRange(remaining);
        if (!next.isValid())
            break;
        reportPendingRequests();
        if (!timedRange.isValid() && reason == RequestReason::Scroll) {
            timedRange = next;
            requestStarted = ScrollMomentum::nowMs();
        }
        emit rangeRequested(next.first, next.last, reason, generation);
        remaining.first = next.last + 1;
    }
}



LongListWidget::ViewAnchor LongListWidget::measurementAnchor() const
{
    if (!readingUpwards || isAtEnd())
        return captureAnchor();
    return core.measurementAnchor(contentOffset(), viewport()->height(), false, true);
}

LongListWidget::ViewAnchor LongListWidget::captureAnchor() const
{
    const auto* bar = verticalScrollBar();
    return core.captureViewportAnchor(contentOffset(), bar->value() == bar->maximum(),
                                      bar->maximum() > bar->minimum());
}

void LongListWidget::restoreViewport(const ViewAnchor& anchor, bool centerSeek)
{
    bool recapture = false;
    const qint64 target = core.restoreViewportOffset(anchor, contentOffset(),
                                                    viewport()->height(), centerSeek, recapture);
    verticalScrollBar()->setValue(scrollValueForContentOffset(target));
    if (recapture)
        captureViewportLockFraction();
}

void LongListWidget::restoreSeekTarget()
{
    if (!core.hasSeek() || core.seekTarget() >= core.size()) {
        return;
    }
    const qint64 offset = core.seekOffset(core.seekTarget(), viewport()->height());
    verticalScrollBar()->setValue(scrollValueForContentOffset(offset));
}

void LongListWidget::captureViewportLockFraction()
{
    core.captureLockFraction(contentOffset(), viewport()->height());
}

void LongListWidget::restoreViewportLock()
{
    if (!hasViewportLock() || core.lockedIndex() >= core.size())
        return;
    bool recapture = false;
    const qint64 target = core.restoreLockOffset(contentOffset(), viewport()->height(), recapture);
    verticalScrollBar()->setValue(scrollValueForContentOffset(target));
    if (recapture)
        captureViewportLockFraction();
}

void LongListWidget::touchViewportLock()
{
    if (!hasViewportLock()) {
        return;
    }
    viewportLockTimer.stop();
    if (core.lockQuietPeriodMs() > 0) {
        viewportLockTimer.start(core.lockQuietPeriodMs());
    }
}

void LongListWidget::releaseViewportLock(bool notify)
{
    viewportLockTimer.stop();
    const bool wasLocked = core.clearViewportLock();
    if (wasLocked && notify) {
        emit viewportLockReleased();
    }
}

void LongListWidget::noteUserScrollStarted(bool preserveMomentum)
{
    cancelResizeRetention();
    if (preserveMomentum) {
        scrollAnimation.stop();
    } else {
        stopScrollAnimation();
    }
    core.setEndIntent(false);
    releaseViewportLock(true);
    // A new viewport consumes only progress observed after this gesture.
    core.takeAvailabilityProgress();
    emit userScrollStarted();
}

void LongListWidget::noteScrollDirection(int delta)
{
    if (!delta) return;
    readingUpwards = delta < 0;
    if (readingUpwards)
        emit userScrolledUp();
    viewport()->setProperty("longListScrollDirection", readingUpwards ? -1 : 1);
    scrollIdle.start();
}

void LongListWidget::stopScrollAnimation()
{
    if (QScroller::hasScroller(viewport()))
        QScroller::scroller(viewport())->stop();
    cancelResizeRetention();
    readingUpwards = false;
    scrollIdle.stop();
    viewport()->setProperty("longListScrollDirection", 0);
    momentum.stop();
    momentumAnimation.stop();
    if (scrollAnimation.state() != QAbstractAnimation::Stopped) {
        scrollAnimation.stop();
    }
}

qint64 LongListWidget::maximumContentOffset() const
{
    return core.maximumOffset(viewport()->height());
}

qint64 LongListWidget::contentOffset() const
{
    return contentOffsetForScrollValue(verticalScrollBar()->value());
}

int LongListWidget::scrollValueForContentOffset(qint64 offset) const
{
    if (offset < 0 && leadingIndicator)
        return int(std::max<qint64>(-defaultHeight, offset));
    return core.scrollValue(offset, maximumContentOffset(), verticalScrollBar()->maximum());
}

qint64 LongListWidget::contentOffsetForScrollValue(int value) const
{
    if (value < 0)
        return value;
    return core.offsetForScrollValue(value, maximumContentOffset(), verticalScrollBar()->maximum());
}

void LongListWidget::updateScrollLineStep()
{
    // A wheel line is one line of text, independent of measured or estimated row heights.
    // Very large archives map several content pixels to one scrollbar unit.
    const int line = fontMetrics().lineSpacing();
    const int step = maximumContentOffset() > INT_MAX ? scrollValueForContentOffset(line) : line;
    verticalScrollBar()->setSingleStep(std::max(1, step));
}

void LongListWidget::updateScrollBarRange(qint64 preservedOffset)
{
    const qint64 maximumOffset = maximumContentOffset();
    const int maximum = static_cast<int>(std::min<qint64>(maximumOffset, INT_MAX));
    QScrollBar* bar = verticalScrollBar();
    bar->setRange(leadingIndicator ? -defaultHeight : 0, maximum);

    if (maximumOffset <= INT_MAX) {
        bar->setPageStep(std::max(1, viewport()->height()));
    } else {
        const long double scale = static_cast<long double>(maximum)
            / static_cast<long double>(maximumOffset);
        bar->setPageStep(std::max(1,
            static_cast<int>(std::llround(viewport()->height() * scale))));
    }
    updateScrollLineStep();
    bar->setValue(scrollValueForContentOffset(preservedOffset));
}

void LongListWidget::onScrollValueChanged()
{
    layoutMaterialized();

    const bool userScroll =
        userScrollApplying || verticalScrollBar()->isSliderDown() || userScrollActionPending;
    const VisibilityChangeReason visibilityReason = userScroll
        ? VisibilityChangeReason::UserScroll
        : ((internalScrollChange || scrollAnimationApplying)
               ? VisibilityChangeReason::ProgrammaticScroll
               : VisibilityChangeReason::LayoutChange);
    emitRangeChanges(visibilityReason);

    if (internalScrollChange || committingGeometry || synchronizing) {
        return;
    }
    if (!userScroll && !scrollAnimationApplying)
        stopScrollAnimation();
    if (verticalScrollBar()->isSliderDown()) {
        return;
    }
    scheduleViewportSyncIfNeeded(RequestReason::Scroll);
}

void LongListWidget::onSliderMoved(int value)
{
    // This path is used by an interactive thumb move and by the explicit
    // SliderMove action generated for an absolute groove click. Either gesture
    // gives the user authority over the viewport before sparse data is loaded.
    releaseViewportLock(true);

    const int target = logicalTargetForScrollValue(value);
    if (target < 0) {
        return;
    }

    // A thumb/groove move is also direct user input. Compare its requested
    // value before Qt copies sliderPosition to the scrollbar value.
    if (value < verticalScrollBar()->value())
        emit userScrolledUp();

    // sliderMoved()/actionTriggered(SliderMove) can arrive before Qt copies the
    // new sliderPosition into value. Test availability against the requested
    // position itself; using the current viewport here makes a jump from a
    // resident window into sparse data look falsely ready and suppresses seek.
    const Range viewportDesired = desiredRangeForViewport(value);
    const bool viewportBodiesReady = viewportDesired.isValid()
        && !core.hasMissingItems(viewportDesired);
    if (materialized.contains(target) || viewportBodiesReady) {
        clearSeek();
        scheduleViewportSyncIfNeeded(RequestReason::Scroll, value);
        return;
    }

    if (!core.beginSeek(target))
        return;
    reportPendingRequests();
    seekTimer.start(seekDebounceInterval);
}

void LongListWidget::activateSeekTarget()
{
    if (!core.hasSeek()) {
        return;
    }
    scheduleSync(RequestReason::Seek);
}

int LongListWidget::logicalTargetForScrollValue(int value) const
{
    return core.logicalTarget(contentOffsetForScrollValue(value), viewport()->height());
}

void LongListWidget::clearSeek()
{
    core.clearSeek();
    seekTimer.stop();
}

void LongListWidget::reportPendingRequests()
{
    const bool pending = core.hasPendingRequests();
    if (reportedPendingRequests != pending) {
        reportedPendingRequests = pending;
        emit pendingRequestsChanged();
    }
}

void LongListWidget::emitRangeChanges(VisibilityChangeReason reason)
{
    reportPendingRequests();
    const Range visible = visibleRange();
    if (visible != lastVisibleRange) {
        lastVisibleRange = visible;
        emit visibleRangeChanged(visible.first, visible.last);
    }

    const Range concrete = materializedRange();
    if (concrete != lastMaterializedRange) {
        lastMaterializedRange = concrete;
        emit materializedRangeChanged(concrete.first, concrete.last);
    }

    updateItemVisibilities(reason);
}

void LongListWidget::updateItemVisibilities(VisibilityChangeReason reason)
{
    QSet<int> indices;
    for (auto it = lastItemVisibilities.cbegin(); it != lastItemVisibilities.cend(); ++it) {
        indices.insert(it.key());
    }
    for (auto it = materialized.cbegin(); it != materialized.cend(); ++it) {
        indices.insert(it.key());
    }

    QVector<int> ordered;
    ordered.reserve(indices.size());
    for (int index : std::as_const(indices)) {
        ordered.push_back(index);
    }
    std::sort(ordered.begin(), ordered.end());

    QHash<int, ItemVisibilities> current;
    for (int index : std::as_const(ordered)) {
        const ItemVisibilities visibility = itemVisibility(index);
        const ItemVisibilities previous = lastItemVisibilities.value(index);
        if (visibility != previous) {
            emit itemVisibilityChanged(index, visibility, reason);
        }
        if (visibility != ItemVisibilities()) {
            current.insert(index, visibility);
        }
    }
    lastItemVisibilities = std::move(current);
}

} // namespace Mattermost
