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
 */

#pragma once
#include <QBitArray>
#include <QVector>
#include <QtGlobal>

namespace Mattermost {

// Geometry and logical demand of a virtual list in integer logical pixels.
// One instance per viewport; no QWidget, scrollbar, source or item objects.
// Range queries take an effective (already clamped) content offset. Offset
// computations return unclamped values; the adapter applies its scroll bounds.
class LongListCore
{
public:
    enum class Alignment { EnsureVisible, Top, Center, Bottom };
    enum class SemanticAnchorPoint { ItemCenter, ItemBottom };
    struct Range {
        int first = -1;
        int last = -1;

        bool isValid() const { return first >= 0 && last >= first; }
        int count() const { return isValid() ? last - first + 1 : 0; }
        int center() const { return isValid() ? first + (last - first) / 2 : -1; }
        bool operator==(const Range& other) const { return first == other.first && last == other.last; }
        bool operator!=(const Range& other) const { return !(*this == other); }
        bool contains(int index) const
        {
            return isValid() && index >= first && index <= last;
        }
    };

    struct ViewAnchor {
        enum Kind {
            Invalid,
            Item,
            ItemBottom,
            Bottom,
        } kind = Invalid;
        int index = -1;
        qint64 offsetInsideItem = 0;
    };

    // Geometry-only resets may preserve the active seek generation (width
    // change or atomic source remap); replacing the source uses the default.
    void reset(int count, int height, bool preserveSeek = false);
    void resize(int count, int height);
    void insert(int first, int count, int height);
    void remove(int first, int count);
    int size() const { return static_cast<int>(values.size()); }
    int value(int index) const;
    void setValue(int index, int height);
    qint64 prefixHeight(int count) const;
    qint64 totalHeight() const { return prefixHeight(size()); }
    int indexAtPixel(qint64 pixel) const;

    // Measurement belongs to the row identity, not to the resident delegate.
    bool isMeasured(int index) const;
    bool measureHeight(int index, int height);
    bool forgetMeasurement(int index);
    bool reestimateUnmeasured(int height);

    // A replacement/remap may change slot identity without reporting source
    // progress. Availability always releases suppression for the affected row.
    void setAvailable(int index, bool available, bool reportProgress = true);
    bool isAvailable(int index) const;
    bool hasMissingItems(const Range& range) const;
    // Reserve one contiguous missing run immediately before dispatch. The
    // caller advances past the returned run even after synchronous completion.
    Range takeMissingRange(const Range& desired);
    void clearPendingRequest(int first, int last);
    void clearPendingRequests();
    bool hasPendingRequests() const { return pendingItemCount != 0; }
    bool takeAvailabilityProgress();
    bool shouldSyncAfterCompletion(const Range& visible);

    bool needsViewportSync(const Range& desired) const;
    void noteViewportSync(const Range& desired);
    void invalidateViewportSync();
    // Input is the adapter's sorted resident indices. No duplicate resident
    // map is kept here, and the caller owns delegate creation/destruction.
    static QVector<int> evictionPlan(const QVector<int>& resident,
                                     const Range& keepRange, int preferredCenter,
                                     int budget);

    struct SyncPlan {
        Range desired;
        int preferredCenter = -1;
        quint64 generation = 0; // ordinary viewport demand uses zero
        bool seek = false;
    };
    SyncPlan planSync(const Range& desired, int budget) const;
    bool needsSyncAfterMeasurement(const SyncPlan& plan, const Range& measuredDesired,
                                   int budget) const;

    // Visibility is classified from actual delegate geometry, never estimates.
    enum ItemVisibility : unsigned { Body = 1, Top = 2, Bottom = 4 };
    static unsigned visibility(qint64 top, qint64 height, int viewportHeight);

    // Integer scroll adapter mapping. The supplied maximum reflects the
    // adapter's current range, including during a structural transaction.
    static int scrollValue(qint64 offset, qint64 maximumOffset, int barMaximum);
    static qint64 offsetForScrollValue(int value, qint64 maximumOffset, int barMaximum);

    qint64 maximumOffset(int viewportHeight) const;
    Range visibleRange(qint64 top, int viewportHeight) const;
    Range desiredRange(qint64 top, int viewportHeight, int bufferScreens) const;
    Range seekRange(int target, int seedCount, bool targetMaterialized,
                    qint64 effectiveTop, int viewportHeight, int bufferScreens) const;
    Range boundedAround(int center, int count) const;
    Range clampToBudget(const Range& range, int preferredCenter, int budget) const;
    qint64 alignedOffset(int index, Alignment alignment, qint64 currentTop,
                         int viewportHeight) const;
    // Random seek centers the estimated row even if it is oversized.
    qint64 seekOffset(int index, int viewportHeight) const;
    int logicalTarget(qint64 top, int viewportHeight) const;

    // Navigation state is independent of gesture/timer delivery. A seek target
    // is active until explicitly cleared; obsolete generations cannot resolve it.
    bool hasSeek() const { return seekIndex >= 0; }
    int seekTarget() const { return seekIndex; }
    quint64 seekGeneration() const { return generation; }
    bool beginSeek(int index);
    bool resolveSeek(int index, quint64 requestGeneration);
    bool remapSeek(int index);
    void clearSeek();

    bool hasViewportLock() const { return lock.index >= 0; }
    int lockedIndex() const { return lock.index; }
    int lockQuietPeriodMs() const { return lock.quietPeriodMs; }
    bool beginViewportLock(int index, Alignment alignment, int quietPeriodMs,
                           qint64 effectiveOffset, int viewportHeight);
    bool setSemanticAnchor(SemanticAnchorPoint point, qreal fraction);
    bool remapViewportLock(int index, bool adoptHeight);
    bool clearViewportLock();
    void captureLockFraction(qint64 effectiveOffset, int viewportHeight);
    // recapture is true after target-height realignment: report the offset
    // actually applied by the adapter, including its scroll quantization.
    qint64 restoreLockOffset(qint64 currentOffset, int viewportHeight, bool& recapture);

    // Prepare navigation identities before a structural transaction mutates
    // delegate maps and geometry. Removal returns whether a lock was released.
    void shiftNavigationForInsert(int first, int count);
    bool shiftNavigationForRemoval(int first, int count);
    ViewAnchor anchorForInsert(qint64 offset, bool atEnd, bool scrollable,
                               int first, int count, bool preserveVisibleContent) const;
    ViewAnchor anchorForRemoval(qint64 offset, bool atEnd, bool scrollable,
                                int first, int count) const;

    void setEndIntent(bool enabled) { endIntent = enabled; }
    ViewAnchor captureViewportAnchor(qint64 offset, bool atEnd, bool scrollable) const;
    qint64 restoreViewportAnchor(const ViewAnchor& anchor, qint64 currentOffset,
                                 int viewportHeight);
    // A materialized seek wins when allowed by the transaction, then the
    // persistent lock, then the ordinary captured anchor.
    qint64 restoreViewportOffset(const ViewAnchor& anchor, qint64 currentOffset,
                                 int viewportHeight, bool centerSeek, bool& recapture);

    ViewAnchor measurementAnchor(qint64 offset, int viewportHeight, bool stickyEnd, bool upwards) const;
    ViewAnchor captureAnchor(qint64 offset, bool stickyEnd) const;
    qint64 restoreAnchor(const ViewAnchor& anchor, qint64 currentOffset,
                         int viewportHeight) const;
    bool captureSemanticAnchorFraction(int index, SemanticAnchorPoint point,
                                       qint64 offset, int viewportHeight, qreal& fraction) const;
    long double itemTopFraction(int index, qint64 offset, int viewportHeight) const;
    qint64 lockedOffset(int index, int viewportHeight, long double topFraction,
                        bool explicitAnchor, SemanticAnchorPoint point,
                        long double semanticFraction) const;

private:
    void add(int index, qint64 delta);
    void rebuildFenwick();
    QVector<int> values;
    QVector<qint64> fenwick;
    QBitArray measured;
    QBitArray available;
    QBitArray pendingRequest;
    int pendingItemCount = 0;
    bool availabilityProgress = false;
    Range lastSynchronizedViewportRange;
    struct ViewportLock {
        int index = -1;
        long double itemTopFraction = 0.0L;
        int itemHeight = 0;
        Alignment alignment = Alignment::EnsureVisible;
        bool explicitSemanticAnchor = false;
        SemanticAnchorPoint semanticPoint = SemanticAnchorPoint::ItemCenter;
        long double semanticFraction = 0.0L;
        int quietPeriodMs = 0;
    } lock;
    int seekIndex = -1;
    quint64 generation = 0;
    bool endIntent = false;
};

} // namespace Mattermost
