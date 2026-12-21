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

#include "LongListCore.h"

#include <algorithm>
#include <cmath>
#include <climits>

namespace Mattermost {
namespace {
int boundedHeight(int height) { return std::max(1, height); }

QBitArray insertedBits(const QBitArray& source, int first, int count)
{
    const int oldSize = static_cast<int>(source.size());
    first = std::max(0, std::min(first, oldSize));
    count = std::max(0, count);

    QBitArray result(oldSize + count, false);
    for (int index = 0; index < first; ++index) {
        result.setBit(index, source.testBit(index));
    }
    for (int index = first; index < oldSize; ++index) {
        result.setBit(index + count, source.testBit(index));
    }
    return result;
}

QBitArray removedBits(const QBitArray& source, int first, int count)
{
    const int oldSize = static_cast<int>(source.size());
    first = std::max(0, std::min(first, oldSize));
    count = std::max(0, std::min(count, oldSize - first));

    QBitArray result(oldSize - count, false);
    for (int index = 0; index < first; ++index) {
        result.setBit(index, source.testBit(index));
    }
    for (int index = first + count; index < oldSize; ++index) {
        result.setBit(index - count, source.testBit(index));
    }
    return result;
}

}

void LongListCore::reset(int count, int height, bool preserveSeek)
{
    count = std::max(0, count);
    height = boundedHeight(height);
    // QList in Qt 6 can retain front slack after removals at the beginning.
    // Resize first so growth handles that slack; overwrite only live elements.
    values.resize(count);
    std::fill(values.begin(), values.end(), height);
    measured.fill(false, count);
    available.fill(false, count);
    pendingRequest.fill(false, count);
    pendingItemCount = 0;
    availabilityProgress = false;
    if (!preserveSeek || seekTarget() >= count)
        clearSeek();
    clearViewportLock();
    endIntent = false;
    invalidateViewportSync();
    rebuildFenwick();
}

void LongListCore::resize(int count, int height)
{
    count = std::max(0, count);
    const int previous = size();
    if (previous == count)
        return;
    values.resize(count);
    measured.resize(count);
    available.resize(count);
    if (count < previous) {
        for (int i = count; i < previous; ++i)
            pendingItemCount -= pendingRequest.testBit(i) ? 1 : 0;
    }
    pendingRequest.resize(count);
    invalidateViewportSync();
    height = boundedHeight(height);
    // A small tail append must not rebuild the index for an entire archive.
    // For bulk growth the linear rebuild is cheaper than repeated prefix sums.
    const bool incremental = count > previous && count - previous <= previous / 16
        && fenwick.size() == previous + 1;
    if (incremental) {
        for (int index = previous; index < count; ++index) {
            const int position = index + 1;
            const int blockStart = position - (position & -position);
            const qint64 preceding = prefixHeight(index) - prefixHeight(blockStart);
            values[index] = height;
            fenwick.append(preceding + height);
        }
    } else {
        for (int index = previous; index < count; ++index)
            values[index] = height;
        rebuildFenwick();
    }
}

void LongListCore::insert(int first, int count, int height)
{
    first = std::max(0, std::min(first, static_cast<int>(values.size())));
    count = std::max(0, count);
    height = boundedHeight(height);
    if (!count)
        return;
    if (first == size()) {
        // Existing pending ranges and estimates refer to unchanged identities.
        resize(size() + count, height);
        return;
    }
    values.insert(first, count, height);
    measured = insertedBits(measured, first, count);
    available = insertedBits(available, first, count);
    // Structural shifts invalidate logical request coordinates, not cache data.
    clearPendingRequests();
    invalidateViewportSync();
    rebuildFenwick();
}

void LongListCore::remove(int first, int count)
{
    first = std::max(0, std::min(first, static_cast<int>(values.size())));
    count = std::max(0, std::min(count, static_cast<int>(values.size()) - first));
    if (!count)
        return;
    values.remove(first, count);
    measured = removedBits(measured, first, count);
    available = removedBits(available, first, count);
    clearPendingRequests();
    invalidateViewportSync();
    rebuildFenwick();
}

int LongListCore::value(int index) const
{
    return index >= 0 && index < values.size() ? values.at(index) : 0;
}

bool LongListCore::reestimateUnmeasured(int height)
{
    height = boundedHeight(height);
    bool changed = false;
    for (int i = 0; i < size(); ++i) {
        if (!measured.testBit(i) && values.at(i) != height) {
            values[i] = height;
            changed = true;
        }
    }
    if (changed) {
        rebuildFenwick();
        invalidateViewportSync();
    }
    return changed;
}

void LongListCore::setValue(int index, int value)
{
    if (index < 0 || index >= values.size()) {
        return;
    }
    value = boundedHeight(value);
    const qint64 delta = static_cast<qint64>(value) - values.at(index);
    if (delta == 0) {
        return;
    }
    values[index] = value;
    add(index, delta);
}

void LongListCore::add(int index, qint64 delta)
{
    for (qint64 pos = qint64(index) + 1; pos < fenwick.size(); pos += pos & -pos) {
        fenwick[static_cast<int>(pos)] += delta;
    }
}

void LongListCore::rebuildFenwick()
{
    fenwick.resize(values.size() + 1);
    std::fill(fenwick.begin(), fenwick.end(), qint64(0));
    // Each node contributes its completed sum once to its parent.
    // Structural changes rebuild in O(n), rather than n point updates.
    for (int pos = 1; pos <= size(); ++pos) {
        fenwick[pos] += values.at(pos - 1);
        const qint64 parent = qint64(pos) + (pos & -pos);
        if (parent < fenwick.size())
            fenwick[static_cast<int>(parent)] += fenwick.at(pos);
    }
}

qint64 LongListCore::prefixHeight(int count) const
{
    count = std::max(0, std::min(count, static_cast<int>(values.size())));
    qint64 result = 0;
    for (int pos = count; pos > 0; pos -= pos & -pos) {
        result += fenwick.at(pos);
    }
    return result;
}

int LongListCore::indexAtPixel(qint64 pixel) const
{
    if (values.isEmpty()) {
        return -1;
    }

    const qint64 total = totalHeight();
    if (total <= 0) {
        return 0;
    }
    pixel = std::max<qint64>(0, std::min(pixel, total - 1));

    int index = 0;
    qint64 accumulated = 0;
    int bit = 1;
    while (bit <= size() / 2) {
        bit <<= 1;
    }

    for (; bit != 0; bit >>= 1) {
        const qint64 next = qint64(index) + bit;
        if (next < fenwick.size() && accumulated + fenwick.at(static_cast<int>(next)) <= pixel) {
            index = static_cast<int>(next);
            accumulated += fenwick.at(static_cast<int>(next));
        }
    }

    return std::min(index, static_cast<int>(values.size()) - 1);
}

bool LongListCore::isMeasured(int index) const
{
    return index >= 0 && index < size() && measured.testBit(index);
}

bool LongListCore::measureHeight(int index, int height)
{
    if (index < 0 || index >= size())
        return false;
    height = boundedHeight(height);
    const bool changed = !measured.testBit(index) || value(index) != height;
    setValue(index, height);
    measured.setBit(index, true);
    return changed;
}

bool LongListCore::forgetMeasurement(int index)
{
    if (!isMeasured(index))
        return false;
    measured.clearBit(index);
    return true;
}

void LongListCore::setAvailable(int index, bool ready, bool reportProgress)
{
    if (index < 0 || index >= size())
        return;
    if (reportProgress && ready && !available.testBit(index))
        availabilityProgress = true;
    available.setBit(index, ready);
    if (pendingRequest.testBit(index)) {
        pendingRequest.clearBit(index);
        --pendingItemCount;
    }
}

bool LongListCore::isAvailable(int index) const
{
    return index >= 0 && index < size() && available.testBit(index);
}

bool LongListCore::hasMissingItems(const Range& range) const
{
    if (!range.isValid())
        return false;
    const int first = std::max(0, range.first);
    const int last = std::min(size() - 1, range.last);
    for (int index = first; index <= last; ++index) {
        if (!available.testBit(index))
            return true;
    }
    return false;
}

LongListCore::Range LongListCore::takeMissingRange(const Range& desired)
{
    if (!desired.isValid())
        return {};
    int index = desired.first;
    const int last = std::min(size() - 1, desired.last);
    while (index <= last && (available.testBit(index) || pendingRequest.testBit(index)))
        ++index;
    if (index > last)
        return {};
    const int first = index;
    while (index <= last && !available.testBit(index) && !pendingRequest.testBit(index)) {
        pendingRequest.setBit(index, true);
        ++pendingItemCount;
        ++index;
    }
    return {first, index - 1};
}

void LongListCore::clearPendingRequest(int first, int last)
{
    first = std::max(0, first);
    last = std::min(size() - 1, last);
    for (int index = first; index <= last; ++index) {
        if (pendingRequest.testBit(index)) {
            pendingRequest.clearBit(index);
            --pendingItemCount;
        }
    }
}

void LongListCore::clearPendingRequests()
{
    pendingRequest.fill(false, size());
    pendingItemCount = 0;
}

bool LongListCore::takeAvailabilityProgress()
{
    const bool progress = availabilityProgress;
    availabilityProgress = false;
    return progress;
}

bool LongListCore::shouldSyncAfterCompletion(const Range& visible)
{
    // Consume progress even when the current window is complete. A failed
    // request with no new availability must not cause another request.
    const bool progress = takeAvailabilityProgress();
    return progress && hasMissingItems(visible);
}

bool LongListCore::needsViewportSync(const Range& desired) const
{
    return desired != lastSynchronizedViewportRange;
}

void LongListCore::noteViewportSync(const Range& desired)
{
    lastSynchronizedViewportRange = desired;
}

void LongListCore::invalidateViewportSync()
{
    lastSynchronizedViewportRange = {};
}

QVector<int> LongListCore::evictionPlan(const QVector<int>& resident,
                                       const Range& keepRange, int preferredCenter, int budget)
{
    const int excess = static_cast<int>(resident.size()) - std::max(0, budget);
    if (excess <= 0)
        return {};
    QVector<int> candidates;
    candidates.reserve(resident.size());
    for (int index : resident) {
        if (!keepRange.contains(index))
            candidates.push_back(index);
    }
    std::sort(candidates.begin(), candidates.end(), [preferredCenter](int lhs, int rhs) {
        const qint64 lhsDistance = std::abs(qint64(lhs) - preferredCenter);
        const qint64 rhsDistance = std::abs(qint64(rhs) - preferredCenter);
        return lhsDistance > rhsDistance;
    });
    candidates.resize(std::min(excess, static_cast<int>(candidates.size())));
    return candidates;
}

LongListCore::Range LongListCore::visibleRange(qint64 top, int viewportHeight) const
{
    Range result;
    if (size() <= 0 || viewportHeight <= 0) {
        return result;
    }

    const qint64 bottom = std::min<qint64>(totalHeight() - 1,
        top + std::max(0, viewportHeight - 1));
    result.first = indexAtPixel(top);
    result.last = indexAtPixel(bottom);
    return result;
}

LongListCore::Range LongListCore::desiredRange(qint64 top, int viewportHeight, int bufferScreens) const
{
    Range result;
    if (size() <= 0 || viewportHeight <= 0) {
        return result;
    }

    const qint64 buffer = static_cast<qint64>(viewportHeight) * bufferScreens;
    const qint64 firstPixel = std::max<qint64>(0, top - buffer);
    const qint64 lastPixel = std::min<qint64>(totalHeight() - 1,
        top + viewportHeight + buffer - 1);
    result.first = indexAtPixel(firstPixel);
    result.last = indexAtPixel(std::max(firstPixel, lastPixel));

    // Estimate screen capacity from the average height of the visible rows.
    // Unknown rows retain their estimated height; measurements refine the margin
    // through the normal geometry sync. Keep at least one neighbour for tall posts.
    Range visible;
    const qint64 visibleBottom = std::min<qint64>(totalHeight() - 1,
        top + std::max(0, viewportHeight - 1));
    visible.first = indexAtPixel(top);
    visible.last = indexAtPixel(visibleBottom);
    if (visible.isValid()) {
        const qint64 rowHeightSum = prefixHeight(visible.last + 1)
            - prefixHeight(visible.first);
        const qint64 numerator = qint64(viewportHeight) * visible.count();
        const qint64 denominator = 2 * std::max<qint64>(1, rowHeightSum);
        const int margin = static_cast<int>(std::clamp<qint64>(
            (numerator + denominator - 1) / denominator, 1, size()));
        result.first = std::min(result.first,
                                std::max(0, visible.first - margin));
        result.last = std::max(result.last,
                               std::min(size() - 1,
                                        visible.last + std::min(margin, size() - 1 - visible.last)));
    }
    return result;
}

LongListCore::Range LongListCore::boundedAround(int center, int count) const
{
    Range result;
    if (size() <= 0 || center < 0 || center >= size() || count <= 0) {
        return result;
    }
    count = std::min(count, size());
    int first = center - (count - 1) / 2;
    first = std::max(0, std::min(first, size() - count));
    result.first = first;
    result.last = first + count - 1;
    return result;
}

LongListCore::Range LongListCore::clampToBudget(const Range& range, int preferredCenter, int budget) const
{
    if (!range.isValid() || range.count() <= budget) {
        return range;
    }
    preferredCenter = std::max(range.first, std::min(range.last, preferredCenter));
    Range result = boundedAround(preferredCenter, budget);
    result.first = std::max(result.first, range.first);
    result.last = std::min(result.last, range.last);
    return result;
}

qint64 LongListCore::alignedOffset(int index, Alignment alignment, qint64 currentTop, int viewportHeight) const
{
    if (index < 0 || index >= size()) {
        return currentTop;
    }

    const qint64 itemTop = prefixHeight(index);
    const qint64 itemBottom = prefixHeight(index + 1);
    const qint64 itemHeight = value(index);
    viewportHeight = std::max(0, viewportHeight);
    const qint64 currentBottom = currentTop + viewportHeight;

    switch (alignment) {
    case Alignment::Top:
        return itemTop;
    case Alignment::Center:
        // A widget that does not fit has no useful visual centre: clipping its
        // beginning hides the context the user navigated to. Show its beginning
        // instead, while ordinary rows stay genuinely centred.
        if (itemHeight >= viewportHeight) {
            return itemTop;
        }
        return itemTop - (viewportHeight - itemHeight) / 2;
    case Alignment::Bottom:
        return itemBottom - viewportHeight;
    case Alignment::EnsureVisible:
        if (itemTop < currentTop) {
            return itemTop;
        }
        if (itemBottom > currentBottom) {
            return itemBottom - viewportHeight;
        }
        return currentTop;
    }
    return currentTop;
}

bool LongListCore::captureSemanticAnchorFraction(int index, SemanticAnchorPoint point,
                                                  qint64 offset, int viewportHeight, qreal& fraction) const
{
    if (index < 0 || index >= size() || viewportHeight <= 0) {
        return false;
    }
    const qint64 h = value(index);
    const qint64 itemAnchor = prefixHeight(index)
        + (point == SemanticAnchorPoint::ItemCenter ? h / 2 : h);
    const qint64 viewportAnchor = offset
        + (point == SemanticAnchorPoint::ItemCenter
            ? viewportHeight / 2 : viewportHeight);
    fraction = static_cast<qreal>(itemAnchor - viewportAnchor)
        / static_cast<qreal>(viewportHeight);
    return true;
}

bool LongListCore::beginSeek(int index)
{
    if (index < 0 || index >= size())
        return false;
    if (seekIndex != index) {
        ++generation;
        seekIndex = index;
        clearPendingRequests();
        takeAvailabilityProgress();
    }
    return true;
}

bool LongListCore::resolveSeek(int index, quint64 requestGeneration)
{
    return requestGeneration == generation && remapSeek(index);
}

bool LongListCore::remapSeek(int index)
{
    if (!hasSeek() || index < 0 || index >= size())
        return false;
    seekIndex = index;
    return true;
}

void LongListCore::clearSeek()
{
    if (hasSeek())
        ++generation;
    seekIndex = -1;
}

bool LongListCore::beginViewportLock(int index, Alignment alignment, int quietPeriodMs,
                                     qint64 effectiveOffset, int viewportHeight)
{
    if (index < 0 || index >= size())
        return false;
    lock = {};
    lock.index = index;
    lock.itemHeight = value(index);
    lock.alignment = alignment;
    lock.quietPeriodMs = std::max(0, quietPeriodMs);
    captureLockFraction(effectiveOffset, viewportHeight);
    return true;
}

bool LongListCore::setSemanticAnchor(SemanticAnchorPoint point, qreal fraction)
{
    if (!hasViewportLock() || !std::isfinite(static_cast<double>(fraction)))
        return false;
    lock.explicitSemanticAnchor = true;
    lock.semanticPoint = point;
    lock.semanticFraction = static_cast<long double>(fraction);
    return true;
}

bool LongListCore::remapViewportLock(int index, bool adoptHeight)
{
    if (!hasViewportLock() || index < 0 || index >= size())
        return false;
    lock.index = index;
    if (adoptHeight)
        lock.itemHeight = value(index);
    return true;
}

bool LongListCore::clearViewportLock()
{
    const bool wasLocked = hasViewportLock();
    lock = {};
    return wasLocked;
}

void LongListCore::captureLockFraction(qint64 effectiveOffset, int viewportHeight)
{
    if (hasViewportLock() && lock.index < size())
        lock.itemTopFraction = itemTopFraction(lock.index, effectiveOffset, viewportHeight);
}

qint64 LongListCore::restoreLockOffset(qint64 currentOffset, int viewportHeight, bool& recapture)
{
    recapture = false;
    if (!hasViewportLock() || lock.index >= size())
        return currentOffset;

    const int currentHeight = value(lock.index);
    recapture = currentHeight != lock.itemHeight && !lock.explicitSemanticAnchor;
    lock.itemHeight = currentHeight;
    if (recapture)
        return alignedOffset(lock.index, lock.alignment, currentOffset, viewportHeight);

    return lockedOffset(lock.index, viewportHeight, lock.itemTopFraction,
                        lock.explicitSemanticAnchor, lock.semanticPoint, lock.semanticFraction);
}

void LongListCore::shiftNavigationForInsert(int first, int count)
{
    if (count <= 0)
        return;
    if (lock.index >= first)
        lock.index += count;
    if (seekIndex >= first) {
        seekIndex += count;
        ++generation;
    }
}

bool LongListCore::shiftNavigationForRemoval(int first, int count)
{
    if (count <= 0)
        return false;
    const int last = first + count - 1;
    bool released = false;
    if (lock.index > last)
        lock.index -= count;
    else if (lock.index >= first)
        released = clearViewportLock();
    if (seekIndex > last) {
        seekIndex -= count;
        ++generation;
    } else if (seekIndex >= first) {
        clearSeek();
    }
    return released;
}

LongListCore::ViewAnchor LongListCore::captureViewportAnchor(qint64 offset, bool atEnd,
                                                            bool scrollable) const
{
    return captureAnchor(offset, atEnd && (scrollable || endIntent));
}

qint64 LongListCore::restoreViewportAnchor(const ViewAnchor& anchor, qint64 currentOffset,
                                           int viewportHeight)
{
    endIntent = anchor.kind == ViewAnchor::Bottom;
    return restoreAnchor(anchor, currentOffset, viewportHeight);
}

qint64 LongListCore::restoreViewportOffset(const ViewAnchor& anchor, qint64 currentOffset,
                                           int viewportHeight, bool centerSeek, bool& recapture)
{
    recapture = false;
    if (centerSeek && hasSeek() && seekTarget() < size())
        return seekOffset(seekTarget(), viewportHeight);
    if (hasViewportLock())
        return restoreLockOffset(currentOffset, viewportHeight, recapture);
    return restoreViewportAnchor(anchor, currentOffset, viewportHeight);
}

LongListCore::ViewAnchor LongListCore::anchorForInsert(qint64 offset, bool atEnd, bool scrollable,
                                                      int first, int count, bool preserveVisibleContent) const
{
    auto anchor = captureViewportAnchor(offset, atEnd, scrollable);
    if (preserveVisibleContent && anchor.kind == ViewAnchor::Bottom)
        anchor = captureAnchor(offset, false);
    if (anchor.kind == ViewAnchor::Item && anchor.index >= first)
        anchor.index += count;
    return anchor;
}

LongListCore::ViewAnchor LongListCore::anchorForRemoval(qint64 offset, bool atEnd, bool scrollable,
                                                       int first, int count) const
{
    auto anchor = captureViewportAnchor(offset, atEnd, scrollable);
    if (anchor.kind != ViewAnchor::Item)
        return anchor;
    const int newCount = size() - count;
    const int last = first + count - 1;
    if (anchor.index > last)
        anchor.index -= count;
    else if (anchor.index >= first) {
        if (newCount <= 0)
            return {};
        anchor.index = std::min(first, newCount - 1);
        anchor.offsetInsideItem = 0;
    }
    return anchor;
}

LongListCore::ViewAnchor LongListCore::measurementAnchor(qint64 offset, int viewportHeight,
                                                        bool stickyEnd, bool upwards) const
{
    if (!upwards || stickyEnd || viewportHeight <= 0 || !size())
        return captureAnchor(offset, stickyEnd);

    // Preserve the lower edge of the last intersecting row, including a
    // partially clipped or taller-than-screen row. This is not tail intent.
    const int index = indexAtPixel(offset + viewportHeight - 1);
    return {ViewAnchor::ItemBottom, index, offset - prefixHeight(index + 1)};
}

LongListCore::ViewAnchor LongListCore::captureAnchor(qint64 offset, bool stickyEnd) const
{
    ViewAnchor anchor;
    if (size() <= 0) {
        return anchor;
    }

    if (stickyEnd) {
        anchor.kind = ViewAnchor::Bottom;
        return anchor;
    }

    const int index = indexAtPixel(offset);
    if (index < 0) {
        return anchor;
    }
    anchor.kind = ViewAnchor::Item;
    anchor.index = index;
    anchor.offsetInsideItem = offset - prefixHeight(index);
    return anchor;
}


LongListCore::SyncPlan LongListCore::planSync(const Range& desired, int budget) const
{
    SyncPlan plan;
    plan.seek = hasSeek();
    plan.generation = plan.seek ? seekGeneration() : 0;
    plan.preferredCenter = plan.seek ? seekTarget() : desired.center();
    plan.desired = clampToBudget(desired, plan.preferredCenter, budget);
    return plan;
}

bool LongListCore::needsSyncAfterMeasurement(const SyncPlan& plan,
                                            const Range& measuredDesired, int budget) const
{
    return plan.desired != clampToBudget(measuredDesired, plan.preferredCenter, budget);
}

unsigned LongListCore::visibility(qint64 top, qint64 height, int viewportHeight)
{
    if (viewportHeight <= 0 || height <= 0)
        return 0;
    const qint64 bottom = top + height;
    unsigned result = 0;
    if (bottom > 0 && top < viewportHeight)
        result |= Body;
    if (top >= 0 && top < viewportHeight)
        result |= Top;
    if (bottom > 0 && bottom <= viewportHeight)
        result |= Bottom;
    return result;
}

int LongListCore::scrollValue(qint64 offset, qint64 maximumOffset, int barMaximum)
{
    if (maximumOffset <= 0 || barMaximum <= 0)
        return 0;
    offset = std::clamp<qint64>(offset, 0, maximumOffset);
    if (maximumOffset <= INT_MAX)
        return static_cast<int>(offset);
    const long double fraction = static_cast<long double>(offset) / maximumOffset;
    return static_cast<int>(std::llround(fraction * barMaximum));
}

qint64 LongListCore::offsetForScrollValue(int value, qint64 maximumOffset, int barMaximum)
{
    if (maximumOffset <= 0 || barMaximum <= 0)
        return 0;
    value = std::clamp(value, 0, barMaximum);
    if (maximumOffset <= INT_MAX)
        return value;
    const long double fraction = static_cast<long double>(value) / barMaximum;
    return static_cast<qint64>(std::llround(fraction * maximumOffset));
}

qint64 LongListCore::maximumOffset(int viewportHeight) const
{
    return std::max<qint64>(0, totalHeight() - viewportHeight);
}

qint64 LongListCore::restoreAnchor(const ViewAnchor& anchor, qint64 currentOffset,
                                  int viewportHeight) const
{
    if (anchor.kind == ViewAnchor::Bottom)
        return maximumOffset(viewportHeight);
    if (anchor.kind == ViewAnchor::ItemBottom && anchor.index >= 0 && anchor.index < size())
        return prefixHeight(anchor.index + 1) + anchor.offsetInsideItem;
    if (anchor.kind == ViewAnchor::Item && anchor.index >= 0 && anchor.index < size())
        return prefixHeight(anchor.index) + anchor.offsetInsideItem;
    return currentOffset;
}

qint64 LongListCore::seekOffset(int index, int viewportHeight) const
{
    return prefixHeight(index) + value(index) / 2 - viewportHeight / 2;
}

LongListCore::Range LongListCore::seekRange(int target, int seedCount, bool targetMaterialized,
                                           qint64 effectiveTop, int viewportHeight, int bufferScreens) const
{
    if (target < 0 || target >= size())
        return {};
    if (!targetMaterialized)
        return boundedAround(target, seedCount);
    const qint64 buffer = qint64(viewportHeight) * bufferScreens;
    const qint64 firstPixel = std::max<qint64>(0, effectiveTop - buffer);
    const qint64 lastPixel = std::min<qint64>(totalHeight() - 1,
        effectiveTop + viewportHeight + buffer - 1);
    Range result{indexAtPixel(firstPixel), indexAtPixel(lastPixel)};
    const Range minimum = boundedAround(target, seedCount);
    if (minimum.isValid()) {
        result.first = std::min(result.first, minimum.first);
        result.last = std::max(result.last, minimum.last);
    }
    return result;
}

int LongListCore::logicalTarget(qint64 top, int viewportHeight) const
{
    if (size() <= 0)
        return -1;
    const qint64 center = std::min<qint64>(std::max<qint64>(0, totalHeight() - 1),
        top + std::max(0, viewportHeight / 2));
    return indexAtPixel(center);
}

long double LongListCore::itemTopFraction(int index, qint64 offset, int viewportHeight) const
{
    return static_cast<long double>(prefixHeight(index) - offset)
        / static_cast<long double>(std::max(1, viewportHeight));
}

qint64 LongListCore::lockedOffset(int index, int viewportHeight, long double topFraction,
                                  bool explicitAnchor, SemanticAnchorPoint point,
                                  long double semanticFraction) const
{
    const int viewHeight = std::max(1, viewportHeight);
    const long double desiredViewportY = explicitAnchor
        ? ((point == SemanticAnchorPoint::ItemBottom
                ? static_cast<long double>(viewHeight)
                : static_cast<long double>(viewHeight) / 2)
            + semanticFraction * viewHeight)
        : (topFraction * viewHeight);
    const qint64 itemAnchor = prefixHeight(index)
        + (explicitAnchor
            ? (point == SemanticAnchorPoint::ItemBottom ? value(index) : value(index) / 2)
            : 0);
    return itemAnchor - static_cast<qint64>(std::llround(desiredViewportY));
}

} // namespace Mattermost
