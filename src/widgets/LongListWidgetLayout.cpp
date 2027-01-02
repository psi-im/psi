/*
 * Copyright (c) 2026 Sergei Ilinykh
 * SPDX-License-Identifier: MIT
 */

#include "LongListWidget.h"

#include <algorithm>
#include <utility>

#include <QScrollBar>
#include <QSignalBlocker>

namespace Mattermost {

void LongListWidget::reconcileItemLayout(int first, int last, int count, bool preferStableNeighbor)
{
    const int nextCount = count < 0 ? core.size() : count;
    const int extent = std::max(core.size(), nextCount);
    if (extent <= 0) {
        return;
    }

    first = std::max(0, first);
    last = std::min(extent - 1, last);
    if (last < first) {
        return;
    }

    // A few legacy producers still route an ordinary one-row data update through
    // the structural notification while the migration away from itemsChanged is
    // being completed. If the concrete semantic row is demonstrably still at the
    // same index with the same availability, there is no layout work to do. The
    // presentation-specific path re-measures that widget independently. Besides
    // avoiding needless scrollbar restoration, this makes such notifications
    // harmless during wheel scrolling.
    if (first == last && nextCount == core.size()) {
        if (QWidget* widget = materialized.value(first, nullptr)) {
            const QString identity = itemIdentity(widget);
            if (!identity.isEmpty()
                && indexOfItemIdentity(identity) == first
                && isModelItemAvailable(first) == isItemAvailable(first)) {
                return;
            }
        }
    }

    struct WidgetState {
        QWidget* widget = nullptr;
        QString identity;
        int oldIndex = -1;
        int newIndex = -1;
        int height = 0;
        bool measured = false;
        bool dirty = false;
        bool keep = false;
    };

    cancelResizeRetention();
    const ViewAnchor oldAnchor = captureAnchor();
    ViewAnchor anchor = oldAnchor;
    const qint64 oldOffset = contentOffset();

    const auto identityAtIndex = [this](int index) {
        QWidget* widget = materialized.value(index, nullptr);
        return widget ? itemIdentity(widget) : QString();
    };

    QString anchorIdentity = oldAnchor.kind == ViewAnchor::Item
        ? identityAtIndex(oldAnchor.index) : QString();
    // When a row jumps to the tail, hold a visible neighbor at its old pixel
    // position. Explicit navigation locks and sticky-end intent still take precedence.
    if (preferStableNeighbor && !anchorIdentity.isEmpty() && !hasViewportLock() && !core.hasSeek()
        && indexOfItemIdentity(anchorIdentity) > oldAnchor.index) {
        const int end = visibleRange().last;
        for (int i = oldAnchor.index + 1; i <= end; ++i) {
            const auto id = identityAtIndex(i);
            if (id.isEmpty()) continue;
            const int next = indexOfItemIdentity(id);
            if (next < 0 || next > i) continue;
            anchorIdentity = id;
            anchor.offsetInsideItem = oldOffset - core.prefixHeight(i);
            break;
        }
    }
    const QString lockIdentity = hasViewportLock()
        ? identityAtIndex(core.lockedIndex()) : QString();
    const QString seekIdentity = core.hasSeek()
        ? identityAtIndex(core.seekTarget()) : QString();

    QVector<WidgetState> states;
    states.reserve(materialized.size());
    QSet<int> touched;
    for (int index = first; index <= last; ++index) {
        touched.insert(index);
    }

    for (auto it = materialized.cbegin(); it != materialized.cend(); ++it) {
        WidgetState state;
        state.widget = it.value();
        state.oldIndex = it.key();
        state.identity = itemIdentity(state.widget);
        state.height = core.value(state.oldIndex);
        state.measured = core.isMeasured(state.oldIndex);
        state.dirty = dirtyGeometry.contains(state.oldIndex);

        // Lists that never perform arbitrary remaps may leave semantic identity
        // unsupported. Keeping the existing logical index preserves the normal
        // insert/remove behavior; callers that use reconcileItemLayout() should
        // provide stable identity for every concrete widget.
        state.newIndex = state.identity.isEmpty()
            ? state.oldIndex : indexOfItemIdentity(state.identity);
        state.keep = state.newIndex >= 0 && state.newIndex < nextCount
            && isModelItemAvailable(state.newIndex);

        touched.insert(state.oldIndex);
        if (state.newIndex >= 0 && state.newIndex < nextCount) {
            touched.insert(state.newIndex);
        }
        states.push_back(std::move(state));
    }

    // Snapshot every widget's old geometry before shrinking: a surviving item
    // can move out of the old tail into the new, shorter projection.
    if (nextCount != core.size()) {
        core.resize(nextCount, defaultHeight);
        core.clearPendingRequests();
    }

    // Height measurements belong to semantic items, not logical slots. Reset
    // every touched slot first, then restore the exact measurements alongside
    // widgets that survive the identity remap.
    for (int index : std::as_const(touched)) {
        if (index < 0 || index >= core.size()) {
            continue;
        }
        core.setAvailable(index, isModelItemAvailable(index), false);
        if (core.forgetMeasurement(index)) {
            core.setValue(index, estimatedHeight(index));
        }
    }

    materialized.clear();
    widgetIndexes.clear();
    dirtyGeometry.clear();

    for (WidgetState& state : states) {
        if (!state.keep || materialized.contains(state.newIndex)) {
            if (state.widget) {
                if (hoveredWidget == state.widget) {
                    hoveredWidget.clear();
                }
                state.widget->removeEventFilter(this);
                destroyItemWidget(state.oldIndex, state.widget);
            }
            continue;
        }

        materialized.insert(state.newIndex, state.widget);
        widgetIndexes.insert(state.widget, state.newIndex);
        core.setAvailable(state.newIndex, true, false);
        if (state.measured) {
            core.measureHeight(state.newIndex, state.height);
        }
        if (state.dirty) {
            dirtyGeometry.insert(state.newIndex);
        }
    }

    if (!anchorIdentity.isEmpty()) {
        const int newAnchorIndex = indexOfItemIdentity(anchorIdentity);
        if (newAnchorIndex >= 0 && newAnchorIndex < core.size()) {
            anchor.index = newAnchorIndex;
        }
    }

    if (!lockIdentity.isEmpty()) {
        const int newLockIndex = indexOfItemIdentity(lockIdentity);
        if (newLockIndex >= 0 && newLockIndex < core.size()) {
            core.remapViewportLock(newLockIndex, false);
        } else {
            // A structural remap is not a user gesture. Drop only the physical
            // lock and let a semantic owner decide whether to reacquire it.
            releaseViewportLock(false);
        }
    }

    if (!seekIdentity.isEmpty()) {
        const int newSeekIndex = indexOfItemIdentity(seekIdentity);
        if (newSeekIndex >= 0 && newSeekIndex < core.size()) {
            core.remapSeek(newSeekIndex);
        } else {
            clearSeek();
        }
    }
    if (core.lockedIndex() >= core.size()) {
        releaseViewportLock(false);
    }
    if (core.seekTarget() >= core.size()) {
        clearSeek();
    }

    // Treat a remap as one geometry transaction. New mappings, carried height
    // measurements and the semantic anchor are committed before the scrollbar is
    // touched, so wheel input never observes the old widget disappearing through
    // an intermediate estimated-height state.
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

} // namespace Mattermost
