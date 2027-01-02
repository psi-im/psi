/*
 * Copyright (c) 2026 Sergei Ilinykh
 * SPDX-License-Identifier: MIT
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 *
 * This license applies to both LongListWidget.h and LongListWidget.cpp.
 */

#pragma once

#include <QAbstractScrollArea>
#include <QColor>
#include <QHash>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QTimer>
#include <QVariantAnimation>
#include <QVector>
#include <functional>
#include "long-list/LongListCore.h"
#include "long-list/ScrollMomentum.h"

class QPaintEvent;

namespace Mattermost {

/**
 * A virtualized widget list for very long, partially available sequences.
 *
 * LongListWidget applies the shared LongListCore geometry and navigation policy
 * to the actual viewport and owns concrete widget materialization.
 * There are no placeholder/gap widgets: unavailable or unmaterialized items are
 * represented only by their estimated heights in the internal height index.
 *
 * Subclasses provide concrete item widgets through createItemWidget(). Data
 * availability is reported independently with setRangeAvailable(). When a range
 * required by the viewport is unavailable, rangeRequested() is emitted.
 */
class LongListWidget : public QAbstractScrollArea
{
    Q_OBJECT
    Q_PROPERTY(bool hoverHighlightEnabled
               READ isHoverHighlightEnabled
               WRITE setHoverHighlightEnabled)
public:
    enum class RequestReason {
        Initial,
        Scroll,
        Seek,
        EnsureVisible,
    };
    Q_ENUM(RequestReason)

    enum class Alignment {
        EnsureVisible,
        Top,
        Center,
        Bottom,
    };
    enum class SemanticAnchorPoint {
        ItemCenter,
        ItemBottom,
    };
    Q_ENUM(Alignment)

    enum class InsertViewportPolicy {
        PreserveIntent,
        PreserveVisibleContent,
    };
    Q_ENUM(InsertViewportPolicy)

    enum class ItemVisibility {
        None   = 0,
        Body   = 1 << 0,
        Top    = 1 << 1,
        Bottom = 1 << 2,
    };
    Q_ENUM(ItemVisibility)
    Q_DECLARE_FLAGS(ItemVisibilities, ItemVisibility)
    Q_FLAG(ItemVisibilities)

    enum class VisibilityChangeReason {
        UserScroll,
        ProgrammaticScroll,
        LayoutChange,
    };
    Q_ENUM(VisibilityChangeReason)

    using Range = LongListCore::Range;

    // An optional per-index estimate is consulted only for unmeasured rows.
    // Without it, bulk changes use the core's uniform-height fast path.
    explicit LongListWidget(QWidget* parent = nullptr, std::function<int(int)> estimateHeight = {});
    ~LongListWidget() override;

    int itemCount() const { return core.size(); }
    void setItemCount(int count);

    /**
     * Insert real logical items.
     *
     * PreserveIntent retains sticky-bottom when it is current viewport intent.
     * PreserveVisibleContent converts sticky-bottom into the concrete old item
     * anchor so an appended row may settle below the viewport before an
     * explicit follow operation.
     */
    void insertItems(int first,
                     int count,
                     InsertViewportPolicy viewportPolicy = InsertViewportPolicy::PreserveIntent);

    /** Remove logical items and shift later identities left without losing the viewport anchor. */
    void removeItems(int first, int count);

    /** Replace one logical identity in-place in one frozen geometry transaction. */
    void replaceItem(int index);

    int defaultItemHeight() const { return defaultHeight; }
    void setDefaultItemHeight(int height);

    // @test-support Bound peak live rows in the desktop scrolling workload.
    int materializationLimit() const { return maxMaterializedItems; }
    void setMaterializationLimit(int count);
    // Optional viewport-relative residency for clients with expensive rows.
    void setViewportResidencyEnabled(bool enabled);
    enum class ResizeAnchor { Top, Center, Bottom };
    Q_ENUM(ResizeAnchor)
    ResizeAnchor resizeAnchor() const { return resizePolicy; }
    void setResizeAnchor(ResizeAnchor anchor);

    int requestBlockSize() const { return blockSize; }
    void setRequestBlockSize(int count);

    /** Optional extra screen buffer beyond the adaptive half-screen row margin. */
    int prefetchScreens() const { return bufferScreens; }
    void setPrefetchScreens(int screens);

    int seekDebounceMs() const { return seekDebounceInterval; }
    void setSeekDebounceMs(int milliseconds);

    /** Generic row hover feedback is enabled by default and can be disabled by subclasses/users. */
    bool isHoverHighlightEnabled() const { return hoverHighlightEnabled; }
    void setHoverHighlightEnabled(bool enabled);
    QColor hoverHighlightSurfaceColor() const;

    // A measured height belongs to one logical identity, even while unavailable.
    enum class Measurement { Invalidate, Preserve };
    void setRangeAvailable(int first, int last, bool available = true,
                           Measurement measurement = Measurement::Invalidate);
    bool isItemAvailable(int index) const;

    /**
     * Complete one source/transport attempt for a logical range.
     *
     * Concrete off-target availability may wake the current viewport once after
     * pending suppression is released. A no-progress completion never polls the
     * source again on its own: semantic cursor convergence belongs to the source,
     * while a network/source failure waits for new progress or a user gesture.
     */
    void finishRangeRequest(int first, int last);
    void resolveSeekTarget(int index, quint64 generation);

    /** Re-measure already materialized items after their presentation changed in-place. */
    void itemsChanged(int first, int last);

    /**
     * Commit an explicit child geometry change synchronously. Use this only for
     * a semantic widget signal that guarantees its size hints are already final;
     * generic Qt LayoutRequest/Resize hints remain coalesced through itemsChanged().
     */
    void commitItemGeometryNow(int index);

    /**
     * Reconcile an identity-to-index mapping change without rebuilding surviving
     * widgets. Subclasses that support arbitrary remaps provide stable semantic
     * identity through itemIdentity()/indexOfItemIdentity(). A widget is kept
     * whenever the same identity still exists and remains available; only its
     * logical index and geometry change. If filtering changes cardinality during
     * a genuine remap, pass the new count to commit it in the same transaction.
     */
    void reconcileItemLayout(int first, int last, int count = -1, bool preferStableNeighbor = false);

    QWidget* itemWidget(int index) const;
    QVector<int> materializedIndices() const;
    int materializedCount() const { return materialized.size(); }

    Range visibleRange() const;
    Range materializedRange() const;

    qint64 contentHeight() const;
    int indexAtViewportPosition(int viewportY) const;
    int viewportCenterIndex() const;
    // Relative to the viewport's same reference point, normalized by height.
    // May be negative, notably when the item's centre lies above the viewport.
    bool captureSemanticAnchorFraction(int index,
                                      SemanticAnchorPoint point,
                                      qreal& fraction) const;
    ItemVisibilities itemVisibility(int index) const;
    bool isAtEnd() const
    {
        return maximumContentOffset() == contentOffset();
    }

    void scrollToIndex(int index, Alignment alignment = Alignment::EnsureVisible);
    void setSmoothScrollingEnabled(bool enabled);
    void scrollToEnd();
    void scrollByUserStep(int delta);
    void scrollToEndAnimated(int durationMs = 180);

    /**
     * Keep a logical item at the requested semantic alignment while its own
     * height settles. Geometry changes elsewhere preserve the current screen Y;
     * a target-height change re-applies the requested alignment. Centering an
     * item taller than the viewport is defined as top alignment. Direct user
     * scrolling releases the lock. A zero quiet period keeps it until that
     * user gesture.
     */
    bool lockViewportToItem(int index,
                            Alignment alignment = Alignment::Center,
                            int quietPeriodMs = 2000);
    // Restore a specific item center relative to viewport center, or item
    // bottom relative to viewport bottom, even across changes in item height.
    bool lockViewportToSemanticAnchor(int index,
                                      SemanticAnchorPoint point,
                                      qreal fraction,
                                      int quietPeriodMs = 0);

    /**
     * Change the logical index represented by an active viewport lock without
     * changing its screen position. Used when source identity is remapped from
     * an estimated slot to an authoritative slot.
     */
    bool remapViewportLockedItem(int index);

    void clearViewportLock();
    bool hasViewportLock() const { return core.hasViewportLock(); }
    bool hasPendingRequests() const { return core.hasPendingRequests(); }

signals:
    /**
     * Request logical items. first/last are inclusive. generation changes for
     * every new random-seek target; ordinary scroll requests use generation 0.
     */
    void rangeRequested(int first,
                        int last,
                        Mattermost::LongListWidget::RequestReason reason,
                        quint64 generation);
    /** Emitted once for every rangeRequested() after the source completes it. */
    void rangeRequestFinished(int first, int last);
    void pendingRequestsChanged();
    void visibleRangeChanged(int first, int last);
    void materializedRangeChanged(int first, int last);

    /** Emitted when the same top-level item hover used by the row highlight changes. */
    void hoveredItemChanged(int previousIndex, int currentIndex);

    void itemVisibilityChanged(
        int index,
        Mattermost::LongListWidget::ItemVisibilities visibility,
        Mattermost::LongListWidget::VisibilityChangeReason reason);

    /** Direct user scrolling took ownership of the viewport. */
    void userScrollStarted();
    /** Upward user input, never a programmatic scroll or geometry correction. */
    void userScrolledUp();
    // A wheel/page step was applied (or attempted at a scroll boundary).
    void userScrollStep(int direction);

    /** Emitted when a viewport lock is released by timeout, user input or caller. */
    void viewportLockReleased();

protected:
    int adjacentBottomIndex(int direction) const;
    void scrollToUserBottom(int index, int direction);
    // A viewport child centered before row zero until the next prepend.
    void setLeadingSpacer(QWidget* indicator);

    /** Return a new widget for an available logical item. Ownership is transferred. */
    virtual QWidget* createItemWidget(int index) = 0;

    /**
     * Stable semantic identity carried by a concrete widget. Empty means that
     * this list does not support arbitrary identity remapping; insert/remove
     * operations still preserve widgets by their shifted logical index.
     */
    virtual QString itemIdentity(const QWidget* widget) const
    {
        Q_UNUSED(widget)
        return {};
    }

    /** Return the current logical index of a stable semantic identity. */
    virtual int indexOfItemIdentity(const QString& identity) const
    {
        Q_UNUSED(identity)
        return -1;
    }

    /** Current model-side availability used while reconciling a remapped span. */
    virtual bool isModelItemAvailable(int index) const
    {
        return isItemAvailable(index);
    }

    /** Default destruction policy for an evicted materialized widget. */
    virtual void destroyItemWidget(int index, QWidget* widget);

    // Terminal teardown, not a logical model reset. Derived destructors may
    // call this while their row retirement hooks are still available.
    void destroyMaterializedWidgets();

    /**
     * Keep hover paint on a materialized item while an external overlay
     * logically belonging to that row owns the pointer. This affects only the
     * painted highlight; hoveredItemChanged continues to report physical row
     * enter/leave events.
     */
    void setHoverHighlightOverride(QWidget* widget);
    // Reset physical hover as well as the painted override after a lost Leave.
    void clearItemHover();
    virtual QColor hoverHighlightOverlayColor() const;
    // Return the paintable part of a row in viewport coordinates.
    virtual QRect hoverHighlightRect(const QWidget* row) const { return row->geometry(); }
    QWidget* hoverHighlightOverrideWidget() const
    {
        return hoverHighlightOverride.data();
    }

    bool eventFilter(QObject* watched, QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    bool viewportEvent(QEvent* event) override;
    void changeEvent(QEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    ScrollMomentum::Plan scrollPlan() const;
    virtual bool animateWheelSteps() const { return false; }

private:
    using ViewAnchor = LongListCore::ViewAnchor;
    struct ResizeState {
        bool atEnd = false;
        int index = -1;
        qreal fraction = 0;
        qint64 bottomOffset = 0;
    };
    ResizeState captureResizeAnchor(int oldViewportHeight) const;
    ViewAnchor resizeViewAnchor(const ViewAnchor& fallback) const;
    void cancelResizeRetention();
    void settleVisibleWidthGeometry(const ViewAnchor& fallback, qint64 oldOffset);
    QTimer resizeQuietTimer;
    ResizeState resizeState;
    bool viewportResidencyEnabled = false;
    ResizeAnchor resizePolicy = ResizeAnchor::Top;

    void scheduleSync(RequestReason reason);
    void scheduleViewportSyncIfNeeded(RequestReason reason, int scrollValue = -1);
    void synchronize();
    void synchronizeRange(const Range& desired,
                          RequestReason reason,
                          quint64 generation,
                          bool centerSeekTarget);

    Range desiredRangeForViewport(int scrollValue = -1) const;
    Range desiredRangeForSeek() const;

    void materializeAvailable(const Range& range);
    void evictOutside(const Range& keepRange, int preferredCenter);
    void layoutMaterialized();
    /** Measure one widget at viewport width without mutating the logical HeightIndex. */
    int naturalWidgetHeight(QWidget* widget);
    /** Measure one materialized row; returns true only if its logical height changed. */
    bool measureWidget(int index, QWidget* widget);
    void commitReplacement(QWidget* previous,
                           QWidget* replacement,
                           const QString& replacementIdentity,
                           int fallbackIndex);
    void stageReplacement(QWidget* previous,
                          QWidget* replacement,
                          const QString& replacementIdentity,
                          int fallbackIndex,
                          int observedHeight);
    void scheduleGeometryCommit(int index = -1);
    void commitGeometry(bool heightIndexChanged = false);

    void requestMissing(const Range& desired,
                        RequestReason reason,
                        quint64 generation);

    ViewAnchor captureAnchor() const;
    ViewAnchor measurementAnchor() const;
    void noteScrollDirection(int delta);
    bool readingUpwards = false;
    QTimer scrollIdle;
    void restoreViewport(const ViewAnchor& anchor, bool centerSeek = false);
    void restoreSeekTarget();
    qint64 alignedContentOffset(int index, Alignment alignment) const;
    void captureViewportLockFraction();
    void restoreViewportLock();
    void touchViewportLock();
    void releaseViewportLock(bool notify);
    void animateScrollStep(int delta);
    void applyPixelScroll(int delta);
    void noteUserScrollStarted(bool preserveMomentum = false);
    void stopScrollAnimation();

    qint64 maximumContentOffset() const;
    qint64 contentOffset() const;
    int scrollValueForContentOffset(qint64 offset) const;
    qint64 contentOffsetForScrollValue(int value) const;
    void updateScrollLineStep();
    void updateScrollBarRange(qint64 preservedOffset);

    void onScrollValueChanged();
    void onSliderMoved(int value);
    void activateSeekTarget();
    int logicalTargetForScrollValue(int value) const;
    void clearSeek();

    void emitRangeChanges(VisibilityChangeReason reason = VisibilityChangeReason::LayoutChange);
    void updateItemVisibilities(VisibilityChangeReason reason);

    QPointer<QWidget> leadingIndicator;
    const std::function<int(int)> heightEstimator;
    int estimatedHeight(int index) const { return heightEstimator ? heightEstimator(index) : defaultHeight; }
    void refreshEstimates(int first);

    int defaultHeight = 96;
    int maxMaterializedItems = 200;
    int blockSize = 10;
    int bufferScreens = 0;
    int seekDebounceInterval = 100;

    LongListCore core;
    bool reportedPendingRequests = false;
    void reportPendingRequests();

    QHash<int, QWidget*> materialized;
    QHash<QObject*, int> widgetIndexes;
    QSet<int> dirtyGeometry;
    QPointer<QWidget> hoveredWidget;
    QPointer<QWidget> hoverHighlightOverride;

    QTimer syncTimer;
    QTimer geometryTimer;
    QTimer seekTimer;
    QTimer viewportLockTimer;
    QVariantAnimation scrollAnimation;
    bool smoothScrolling = false;
    int lastTouchPosition = 0;
    QVariantAnimation momentumAnimation;
    bool steppingRows = false;
    ScrollMomentum momentum;
    ScrollMomentum::Time lastPixelTime = 0;
    ScrollMomentum::Time requestStarted = 0;
    Range timedRange;
    RequestReason pendingSyncReason = RequestReason::Initial;

    bool synchronizing = false;
    bool committingGeometry = false;
    bool internalScrollChange = false;
    bool userScrollApplying = false;
    bool userScrollActionPending = false;
    bool scrollAnimationApplying = false;
    bool hoverHighlightEnabled = true;

    int scrollAnimationStartValue = 0;



    Range lastVisibleRange;
    Range lastMaterializedRange;
    QHash<int, ItemVisibilities> lastItemVisibilities;
};

} // namespace Mattermost

Q_DECLARE_OPERATORS_FOR_FLAGS(Mattermost::LongListWidget::ItemVisibilities)
