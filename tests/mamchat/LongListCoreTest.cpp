/*
 * Copyright (c) 2026 Sergei Ilinykh
 * SPDX-License-Identifier: MIT
 */
#include <QtTest>
#include <algorithm>
#include <climits>
#include <random>
#include <vector>

#include "long-list/LongListCore.h"
#include "long-list/ScrollMomentum.h"

using namespace Mattermost;

class LongListCoreTest : public QObject
{
    Q_OBJECT
private slots:
    void tailAppendPreservesPendingAndMeasuredGeometry()
    {
        LongListCore core;
        core.reset(1024, 60);
        core.measureHeight(17, 142);
        core.setAvailable(17, true);
        const auto pending = core.takeMissingRange({20, 25});
        QCOMPARE(pending.first, 20);
        QCOMPARE(pending.last, 25);
        const qint64 before = core.totalHeight();
        core.insert(core.size(), 2, 90);
        QCOMPARE(core.size(), 1026);
        QCOMPARE(core.prefixHeight(1024), before);
        QCOMPARE(core.totalHeight(), before + 180);
        QCOMPARE(core.indexAtPixel(before), 1024);
        QCOMPARE(core.indexAtPixel(before + 90), 1025);
        QVERIFY(core.isMeasured(17));
        QCOMPARE(core.value(17), 142);
        QVERIFY(core.isAvailable(17));
        QVERIFY(core.hasPendingRequests());
        QVERIFY(!core.takeMissingRange({20, 25}).isValid());
        core.clearPendingRequest(20, 25);
        QVERIFY(!core.hasPendingRequests());
        QCOMPARE(core.takeMissingRange({20, 25}).first, 20);
    }

    void wheelMomentum()
    {
        ScrollMomentum motion;
        QVERIFY(motion.impulse(-120, -500, 500, 0));
        const int first = motion.advance(0.5, 90);
        QCOMPARE(first, -105);
        QVERIFY(motion.impulse(-120, -500, 500, 90));
        QCOMPARE(first + motion.advance(1, 280), -240);
        QVERIFY(motion.impulse(-120, -500, 500, 300));
        QVERIFY(motion.impulse(60, -500, 40, 310));
        QCOMPARE(motion.advance(1, 500), 40);
        QVERIFY(motion.impulse(-120, -500, 500, 600));
        motion.stop();
        QCOMPARE(motion.advance(1, 790), 0);
    }

    void adaptiveDemand()
    {
        using Range = LongListCore::Range;
        ScrollMomentum motion;
        motion.observe(-4000, 1000, 0);
        const auto fast = motion.plan(600, 8, 0);
        QCOMPARE(fast.screens, 3);
        motion.recordLatency(800);
        QVERIFY(motion.plan(600, 8, 1).screens > fast.screens);
        QCOMPARE(motion.plan(600, 8, 200).direction, 0);
        const Range visible{50, 57};
        const Range desired{42, 65};
        auto ready = [](int i) { return i >= 40 || i == 22; };
        auto request = ScrollMomentum::demand(desired, visible, 150, fast, ready);
        QCOMPARE(request.first, 23);
        QCOMPARE(request.last, desired.last);
        QVERIFY(ScrollMomentum::demand(desired, visible, 150, fast,
            [](int i) { return i > 52; }) == desired);
        motion.observe(20000, 1000, 300);
        const auto reversed = motion.plan(400, 20, 300);
        QCOMPARE(reversed.screens, 6);
        QCOMPARE(reversed.rows, 100);
        request = ScrollMomentum::demand(desired, visible, 150, reversed,
            [](int i) { return i < 70; });
        QCOMPARE(request.first, desired.first);
        QCOMPARE(request.last, 149);
    }

    void emptyAndHugeExtent()
    {
        LongListCore core;
        QCOMPARE(core.totalHeight(), qint64(0));
        QCOMPARE(core.indexAtPixel(0), -1);
        QVERIFY(!core.visibleRange(0, 100).isValid());
        QVERIFY(!core.desiredRange(0, 100, 0).isValid());
        core.resize(100000, 100000);
        QCOMPARE(core.totalHeight(), qint64(10000000000LL));
        QCOMPARE(core.prefixHeight(50000), qint64(5000000000LL));
        QCOMPARE(core.indexAtPixel(qint64(INT_MAX) + 1), 21474);
        QCOMPARE(core.indexAtPixel(5000000000LL - 1), 49999);
        QCOMPARE(core.indexAtPixel(5000000000LL), 50000);
        QCOMPARE(core.indexAtPixel(-20), 0);
        QCOMPARE(core.indexAtPixel(core.totalHeight()), 99999);
        QCOMPARE(core.maximumOffset(200), qint64(9999999800LL));
        core.setValue(50000, 0);
        QCOMPARE(core.value(50000), 1);
        QCOMPARE(core.totalHeight(), qint64(9999900001LL));
        QCOMPARE(core.indexAtPixel(5000000001LL), 50001);
        core.resize(0, 1);
        QCOMPARE(core.totalHeight(), qint64(0));
        QCOMPARE(core.indexAtPixel(0), -1);
        core.insert(0, 2, -10);
        QCOMPARE(core.totalHeight(), qint64(2));
        core.remove(-1, 20);
        QCOMPARE(core.size(), 0);
    }

    void structuralMutationsMatchDenseOracle()
    {
        LongListCore core;
        std::vector<int> expected;
        // Prepending/removing from the front can leave Qt 6 QList storage
        // with free space before the data rather than after it.
        core.reset(128, 20);
        core.remove(0, 96);
        core.reset(120, 30);
        QCOMPARE(core.size(), 120);
        QCOMPARE(core.value(0), 30);
        QCOMPARE(core.value(119), 30);
        QCOMPARE(core.totalHeight(), qint64(3600));
        core.reset(0, 1);
        std::mt19937 rng(0x6A12026u);
        const auto random = [&rng](int max) { return int(rng() % unsigned(max)); };
        for (int step = 0; step < 400; ++step) {
            const int oldCount = int(expected.size());
            const int first = random(oldCount + 1);
            const int count = random(20);
            const int height = random(500) - 10;
            switch (random(5)) {
            case 0:
                core.reset(count, height);
                expected.assign(count, std::max(1, height));
                break;
            case 1:
                {
                const int nextCount = count + random(60);
                core.resize(nextCount, height);
                expected.resize(nextCount, std::max(1, height));
                }
                break;
            case 2:
                core.insert(first, count, height);
                expected.insert(expected.begin() + first, count, std::max(1, height));
                break;
            case 3:
                core.remove(first, count);
                expected.erase(expected.begin() + first,
                    expected.begin() + std::min(oldCount, first + count));
                break;
            case 4:
                core.setValue(first, height);
                if (first < oldCount)
                    expected[first] = std::max(1, height);
                break;
            }
            QCOMPARE(core.size(), int(expected.size()));
            qint64 prefix = 0;
            QCOMPARE(core.prefixHeight(-1), qint64(0));
            for (int row = 0; row < core.size(); ++row) {
                QCOMPARE(core.prefixHeight(row), prefix);
                QCOMPARE(core.value(row), expected[row]);
                QCOMPARE(core.indexAtPixel(prefix), row);
                prefix += expected[row];
                QCOMPARE(core.indexAtPixel(prefix - 1), row);
            }
            QCOMPARE(core.totalHeight(), prefix);
            QCOMPARE(core.prefixHeight(core.size() + 5), prefix);
            QCOMPARE(core.indexAtPixel(prefix), core.size() - 1);
        }
    }

    void viewportRangesAndSeek()
    {
        LongListCore core;
        core.reset(8, 100);
        core.setValue(2, 300);
        const auto visible = core.visibleRange(100, 200);
        QCOMPARE(visible.first, 1);
        QCOMPARE(visible.last, 2);
        const auto desired = core.desiredRange(100, 200, 0);
        QCOMPARE(desired.first, 0);
        QCOMPARE(desired.last, 3);
        const auto seed = core.seekRange(7, 4, false, 0, 200, 0);
        QCOMPARE(seed.first, 4);
        QCOMPARE(seed.last, 7);
        const auto end = core.seekRange(7, 2, true, core.maximumOffset(300), 300, 0);
        QCOMPARE(end.first, 5);
        QCOMPARE(end.last, 7);
        QCOMPARE(core.logicalTarget(core.maximumOffset(300), 300), 6);
        const auto budget = core.clampToBudget({0, 7}, 4, 3);
        QCOMPARE(budget.first, 3);
        QCOMPARE(budget.last, 5);
        QVERIFY(!core.visibleRange(100, 0).isValid());
        using A = LongListCore::Alignment;
        QCOMPARE(core.alignedOffset(2, A::Center, 100, 200), qint64(200));
        QCOMPARE(core.alignedOffset(2, A::Bottom, 100, 200), qint64(300));
        QCOMPARE(core.alignedOffset(2, A::EnsureVisible, 100, 200), qint64(300));
        QCOMPARE(core.alignedOffset(4, A::Center, 100, 200), qint64(550));
        QCOMPARE(core.seekOffset(2, 200), qint64(250));
    }

    void prefetchUsesHalfScreenCapacity_data()
    {
        QTest::addColumn<int>("rowHeight");
        QTest::addColumn<int>("screenHeight");
        QTest::addColumn<int>("margin");
        QTest::newRow("short-messages") << 30 << 300 << 5;
        QTest::newRow("medium-messages") << 60 << 300 << 3;
        QTest::newRow("tall-message") << 600 << 300 << 1;
        QTest::newRow("larger-viewport") << 30 << 600 << 10;
    }

    void prefetchUsesHalfScreenCapacity()
    {
        QFETCH(int, rowHeight);
        QFETCH(int, screenHeight);
        QFETCH(int, margin);
        LongListCore core;
        core.reset(200, rowHeight);
        for (int i = 50; i < core.size(); ++i)
            core.setAvailable(i, true);

        const int topIndex = 50 + margin;
        const qint64 top = core.prefixHeight(topIndex);
        const int visibleRows = (screenHeight + rowHeight - 1) / rowHeight;
        const auto visible = core.visibleRange(top, screenHeight);
        QCOMPARE(visible.first, topIndex);
        QCOMPARE(visible.last, topIndex + visibleRows - 1);
        const auto desired = core.desiredRange(top, screenHeight, 0);
        QCOMPARE(desired.first, 50);
        QCOMPARE(desired.last, visible.last + margin);
        QVERIFY(!core.takeMissingRange(desired).isValid());

        const auto earlier = core.desiredRange(core.prefixHeight(topIndex - 1),
                                               screenHeight, 0);
        QCOMPARE(earlier.first, 49);
        const auto missing = core.takeMissingRange(earlier);
        QCOMPARE(missing.first, 49);
        QCOMPARE(missing.last, 49);
        QVERIFY(!core.takeMissingRange(earlier).isValid());
    }

    void missingRunsAndCompletionProgress()
    {
        LongListCore core;
        core.reset(12, 100);
        core.setAvailable(0, true);
        core.setAvailable(3, true);
        core.setAvailable(7, true);
        QVERIFY(core.takeAvailabilityProgress());
        const auto first = core.takeMissingRange({0, 8});
        QCOMPARE(first.first, 1);
        QCOMPARE(first.last, 2);

        // Source may synchronously fill more than the requested run.
        core.setAvailable(1, true);
        core.setAvailable(2, true);
        core.setAvailable(4, true);
        core.clearPendingRequest(first.first, first.last);
        const auto next = core.takeMissingRange({first.last + 1, 8});
        QCOMPARE(next.first, 5);
        QCOMPARE(next.last, 6);
        const auto tail = core.takeMissingRange({0, 8});
        QCOMPARE(tail.first, 8);
        QCOMPARE(tail.last, 8);
        QVERIFY(!core.takeMissingRange({0, 8}).isValid());
        QVERIFY(core.hasMissingItems({5, 6}));

        // Concrete off-target progress wakes a missing viewport once.
        QVERIFY(core.shouldSyncAfterCompletion({5, 6}));
        core.clearPendingRequest(5, 6);
        QVERIFY(!core.shouldSyncAfterCompletion({5, 6}));
        const auto retry = core.takeMissingRange({0, 8});
        QCOMPARE(retry.first, 5);
        QCOMPARE(retry.last, 6);
        core.clearPendingRequest(5, 6);
        QVERIFY(!core.shouldSyncAfterCompletion({5, 6}));

        // A silent identity remap is not transport progress.
        core.setAvailable(5, true, false);
        QVERIFY(!core.shouldSyncAfterCompletion({5, 6}));
        core.setAvailable(6, true);
        QVERIFY(!core.shouldSyncAfterCompletion({5, 6}));
        QVERIFY(!core.takeAvailabilityProgress());
        core.setAvailable(6, true);
        QVERIFY(!core.takeAvailabilityProgress());
    }

    void structuralDemandAndMeasurementLifetime()
    {
        LongListCore core;
        core.reset(6, 20);
        QVERIFY(core.measureHeight(2, 80));
        QVERIFY(!core.measureHeight(2, 80));
        QVERIFY(core.measureHeight(4, 50));
        core.setAvailable(2, true);
        const auto pending = core.takeMissingRange({3, 5});
        QCOMPARE(pending.first, 3);
        QCOMPARE(pending.last, 5);
        core.noteViewportSync({2, 5});
        QVERIFY(!core.needsViewportSync({2, 5}));
        QVERIFY(core.needsViewportSync({2, 6}));

        // Tail resize preserves in-flight coordinates and row measurements.
        core.resize(8, 20);
        QVERIFY(core.needsViewportSync({2, 5}));
        QVERIFY(!core.takeMissingRange({3, 5}).isValid());
        QVERIFY(core.isMeasured(2));
        QVERIFY(core.isAvailable(2));
        QVERIFY(!core.isAvailable(7));
        QVERIFY(!core.isMeasured(7));

        // Prepend changes coordinates: discard suppression, shift known state.
        core.insert(0, 2, 30);
        QVERIFY(core.isMeasured(4));
        QCOMPARE(core.value(4), 80);
        QVERIFY(core.isAvailable(4));
        QVERIFY(core.isMeasured(6));
        QCOMPARE(core.value(6), 50);
        QVERIFY(!core.isMeasured(2));
        QVERIFY(!core.isAvailable(2));
        const auto shifted = core.takeMissingRange({5, 7});
        QCOMPARE(shifted.first, 5);
        QCOMPARE(shifted.last, 7);
        core.remove(0, 2);
        QVERIFY(core.isMeasured(2));
        QVERIFY(core.isAvailable(2));
        QCOMPARE(core.value(2), 80);
        const auto removed = core.takeMissingRange({3, 5});
        QCOMPARE(removed.first, 3);
        QCOMPARE(removed.last, 5);

        // Eviction does not touch the measured height; identity replacement does.
        QVERIFY(core.forgetMeasurement(2));
        QVERIFY(!core.forgetMeasurement(2));
        core.setValue(2, 20);
        QVERIFY(!core.isMeasured(2));
        QCOMPARE(core.value(2), 20);
        core.setAvailable(2, false);
        QVERIFY(core.hasMissingItems({2, 2}));
        core.reset(3, 20);
        QVERIFY(!core.isAvailable(2));
        QVERIFY(!core.isMeasured(2));
        QVERIFY(!core.takeAvailabilityProgress());
        const auto reset = core.takeMissingRange({0, 2});
        QCOMPARE(reset.first, 0);
        QCOMPARE(reset.last, 2);
    }

    void residentBudgetAndViewportProtection()
    {
        const QVector<int> resident{0, 1, 2, 3, 4, 5, 6, 7, 8};
        QVERIFY(LongListCore::evictionPlan(resident, {3, 5}, 4, 9).isEmpty());
        const auto victims = LongListCore::evictionPlan(resident, {3, 5}, 4, 5);
        QCOMPARE(victims.size(), 4);
        QVERIFY(victims.contains(0));
        QVERIFY(victims.contains(8));
        QVERIFY(victims.contains(1));
        QVERIFY(victims.contains(7));
        // Protected rows may exceed the budget; never evict from keepRange.
        const auto overBudget = LongListCore::evictionPlan(resident, {2, 6}, 4, 2);
        QCOMPARE(overBudget.size(), 4);
        for (int index : overBudget)
            QVERIFY(index < 2 || index > 6);
    }

    void seekGenerationsFollowLogicalIdentity()
    {
        LongListCore core;
        core.reset(20, 100);
        QVERIFY(!core.hasSeek());
        QVERIFY(!core.beginSeek(-1));
        QVERIFY(core.beginSeek(8));
        const auto first = core.seekGeneration();
        QVERIFY(first != 0);
        QCOMPARE(core.seekTarget(), 8);
        const auto pending = core.takeMissingRange({6, 10});
        QCOMPARE(pending.first, 6);
        QCOMPARE(pending.last, 10);
        QVERIFY(core.beginSeek(8));
        QCOMPARE(core.seekGeneration(), first);
        QVERIFY(!core.takeMissingRange({6, 10}).isValid());

        QVERIFY(core.beginSeek(12));
        const auto second = core.seekGeneration();
        QVERIFY(second != first);
        QVERIFY(core.takeMissingRange({6, 10}).isValid());
        QVERIFY(!core.resolveSeek(7, first));
        QCOMPARE(core.seekTarget(), 12);
        QVERIFY(core.resolveSeek(13, second));
        QCOMPARE(core.seekTarget(), 13);
        QVERIFY(core.remapSeek(14));
        QCOMPARE(core.seekGeneration(), second);

        core.shiftNavigationForInsert(0, 2);
        core.insert(0, 2, 100);
        QCOMPARE(core.seekTarget(), 16);
        const auto shifted = core.seekGeneration();
        QVERIFY(shifted != second);
        QVERIFY(!core.resolveSeek(5, second));
        QVERIFY(!core.shiftNavigationForRemoval(0, 1));
        core.remove(0, 1);
        QCOMPARE(core.seekTarget(), 15);
        QVERIFY(core.seekGeneration() != shifted);
        const auto beforeRemoval = core.seekGeneration();
        QVERIFY(!core.shiftNavigationForRemoval(15, 1));
        core.remove(15, 1);
        QVERIFY(!core.hasSeek());
        QVERIFY(!core.resolveSeek(5, beforeRemoval));
        QVERIFY(core.beginSeek(5));
        const auto beforeClear = core.seekGeneration();
        core.clearSeek();
        QVERIFY(!core.resolveSeek(5, beforeClear));
    }

    void viewportLockReflowAndRemapping()
    {
        using A = LongListCore::Alignment;
        using P = LongListCore::SemanticAnchorPoint;
        LongListCore core;
        core.reset(10, 100);
        QVERIFY(core.beginViewportLock(3, A::Center, 2000, 250, 200));
        QCOMPARE(core.lockQuietPeriodMs(), 2000);
        QCOMPARE(core.lockedIndex(), 3);
        bool recapture = true;
        core.setValue(0, 150);
        QCOMPARE(core.restoreLockOffset(250, 200, recapture), qint64(300));
        QVERIFY(!recapture);

        // Only reflow of the target changes ordinary semantic alignment.
        core.setValue(3, 300);
        QCOMPARE(core.restoreLockOffset(300, 200, recapture), qint64(350));
        QVERIFY(recapture);
        core.captureLockFraction(350, 200);
        core.setValue(1, 150);
        QCOMPARE(core.restoreLockOffset(350, 200, recapture), qint64(400));
        QVERIFY(!recapture);

        // A provisional-to-authoritative remap adopts the new height before
        // restoring the existing screen position, rather than centering again.
        QVERIFY(core.remapViewportLock(4, true));
        QCOMPARE(core.restoreLockOffset(400, 200, recapture), qint64(700));
        QVERIFY(!recapture);

        QVERIFY(core.setSemanticAnchor(P::ItemBottom, qreal(-0.25)));
        QCOMPARE(core.restoreLockOffset(700, 200, recapture), qint64(650));
        core.setValue(4, 400);
        QCOMPARE(core.restoreLockOffset(650, 200, recapture), qint64(950));
        QVERIFY(!recapture);

        core.shiftNavigationForInsert(0, 2);
        core.insert(0, 2, 40);
        QCOMPARE(core.lockedIndex(), 6);
        QCOMPARE(core.restoreLockOffset(950, 200, recapture), qint64(1030));
        QVERIFY(!core.shiftNavigationForRemoval(0, 2));
        core.remove(0, 2);
        QCOMPARE(core.lockedIndex(), 4);
        QVERIFY(core.shiftNavigationForRemoval(4, 1));
        core.remove(4, 1);
        QVERIFY(!core.hasViewportLock());
        QVERIFY(!core.clearViewportLock());
    }

    void syncPlanAndRestorePriority()
    {
        LongListCore core;
        core.reset(20, 100);
        const auto ordinary = core.planSync({0, 9}, 5);
        QVERIFY(!ordinary.seek);
        QCOMPARE(ordinary.generation, quint64(0));
        QCOMPARE(ordinary.preferredCenter, 4);
        QCOMPARE(ordinary.desired.first, 2);
        QCOMPARE(ordinary.desired.last, 6);
        QVERIFY(!core.needsSyncAfterMeasurement(ordinary, {1, 9}, 5));
        QVERIFY(core.needsSyncAfterMeasurement(ordinary, {5, 9}, 5));

        using A = LongListCore::Alignment;
        QVERIFY(core.beginViewportLock(3, A::Center, 0, 250, 200));
        const auto anchor = core.captureAnchor(25, false);
        QVERIFY(core.beginSeek(12));
        const auto seek = core.planSync({9, 15}, 5);
        QVERIFY(seek.seek);
        QCOMPARE(seek.generation, core.seekGeneration());
        QCOMPARE(seek.preferredCenter, 12);
        QCOMPARE(seek.desired.first, 10);
        QCOMPARE(seek.desired.last, 14);
        bool recapture = true;
        QCOMPARE(core.restoreViewportOffset(anchor, 25, 200, true, recapture), qint64(1150));
        QVERIFY(!recapture);
        QCOMPARE(core.restoreViewportOffset(anchor, 25, 200, false, recapture), qint64(250));
        QVERIFY(!recapture);
        core.setValue(3, 300);
        QCOMPARE(core.restoreViewportOffset(anchor, 250, 200, false, recapture), qint64(300));
        QVERIFY(recapture);
        core.clearViewportLock();
        core.clearSeek();
        QCOMPARE(core.restoreViewportOffset(anchor, 250, 200, true, recapture), qint64(25));
        QVERIFY(!recapture);
    }

    void actualGeometryVisibilityAndScrollMapping()
    {
        using C = LongListCore;
        QCOMPARE(C::visibility(-10, 10, 100), 0u);
        QCOMPARE(C::visibility(100, 10, 100), 0u);
        QCOMPARE(C::visibility(0, 100, 100), unsigned(C::Body | C::Top | C::Bottom));
        QCOMPARE(C::visibility(-10, 110, 100), unsigned(C::Body | C::Bottom));
        QCOMPARE(C::visibility(0, 101, 100), unsigned(C::Body | C::Top));
        QCOMPARE(C::visibility(-1, 102, 100), unsigned(C::Body));
        QCOMPARE(C::visibility(0, 100, 0), 0u);

        QCOMPARE(C::scrollValue(123, 1000, 1000), 123);
        QCOMPARE(C::offsetForScrollValue(123, 1000, 1000), qint64(123));
        QCOMPARE(C::scrollValue(-1, 1000, 1000), 0);
        QCOMPARE(C::scrollValue(1001, 1000, 1000), 1000);
        constexpr qint64 extent = 10000000000LL;
        QCOMPARE(C::scrollValue(extent, extent, INT_MAX), INT_MAX);
        QCOMPARE(C::offsetForScrollValue(INT_MAX, extent, INT_MAX), extent);
        const qint64 offset = 3571234567LL;
        const int value = C::scrollValue(offset, extent, INT_MAX);
        QVERIFY(qAbs(C::offsetForScrollValue(value, extent, INT_MAX) - offset) <= 3);
        QCOMPARE(C::scrollValue(offset, 0, 0), 0);
        QCOMPARE(C::offsetForScrollValue(value, 0, 0), qint64(0));
    }

    void normalizedLockAndBoundaryAlignment()
    {
        using A = LongListCore::Alignment;
        using P = LongListCore::SemanticAnchorPoint;
        LongListCore core;
        core.reset(30, 100);
        QVERIFY(core.beginViewportLock(10, A::Center, 0, 850, 400));
        bool recapture = true;
        QCOMPARE(core.restoreLockOffset(850, 200, recapture), qint64(925));
        QVERIFY(!recapture);
        QCOMPARE(core.restoreLockOffset(925, 400, recapture), qint64(850));
        QVERIFY(!recapture);

        core.setValue(10, 900);
        qreal fraction = 0;
        QVERIFY(core.captureSemanticAnchorFraction(10, P::ItemCenter, 1650, 320, fraction));
        QCOMPARE(fraction, qreal(-1.125));
        QVERIFY(core.setSemanticAnchor(P::ItemCenter, fraction));
        core.setValue(10, 1100);
        QCOMPARE(core.restoreLockOffset(1650, 320, recapture), qint64(1750));
        QVERIFY(!recapture);

        // The adapter clamps the requested centered offset to the real end.
        const qint64 lastCentered = core.alignedOffset(29, A::Center, 0, 400);
        QVERIFY(lastCentered > core.maximumOffset(400));
        QCOMPARE(core.alignedOffset(10, A::Center, 0, 400), core.prefixHeight(10));
    }

    void explicitEndIntentAndStructuralAnchors()
    {
        using Anchor = LongListCore::ViewAnchor;
        LongListCore core;
        core.reset(2, 100);
        QCOMPARE(core.captureViewportAnchor(0, true, false).kind, Anchor::Item);
        core.setEndIntent(true);
        const auto bottom = core.captureViewportAnchor(0, true, false);
        QCOMPARE(bottom.kind, Anchor::Bottom);
        core.setValue(1, 400);
        QCOMPARE(core.restoreViewportAnchor(bottom, 0, 200), qint64(300));
        QCOMPARE(core.captureViewportAnchor(299, false, true).kind, Anchor::Item);

        const auto preserve = core.anchorForInsert(300, true, true, 2, 1, true);
        QCOMPARE(preserve.kind, Anchor::Item);
        QCOMPARE(preserve.index, 1);
        QCOMPARE(preserve.offsetInsideItem, qint64(200));
        const auto follow = core.anchorForInsert(300, true, true, 2, 1, false);
        QCOMPARE(follow.kind, Anchor::Bottom);
        core.insert(2, 1, 100);
        QCOMPARE(core.restoreViewportAnchor(preserve, 300, 200), qint64(300));
        QCOMPARE(core.restoreViewportAnchor(follow, 300, 200), qint64(400));

        const auto removed = core.anchorForRemoval(350, false, true, 1, 1);
        QCOMPARE(removed.kind, Anchor::Item);
        QCOMPARE(removed.index, 1);
        QCOMPARE(removed.offsetInsideItem, qint64(0));
        core.remove(1, 1);
        QCOMPARE(core.restoreViewportAnchor(removed, 350, 100), qint64(100));
        const auto empty = core.anchorForRemoval(0, false, true, 0, 2);
        QCOMPARE(empty.kind, Anchor::Invalid);
    }

    void anchorsSurviveStructuralAndHeightChanges()
    {
        LongListCore core;
        core.reset(8, 100);
        core.setValue(2, 300);
        auto anchor = core.anchorForInsert(225, false, true, 0, 2, false);
        QCOMPARE(anchor.kind, LongListCore::ViewAnchor::Item);
        QCOMPARE(anchor.index, 4);
        QCOMPARE(anchor.offsetInsideItem, qint64(25));
        core.insert(0, 2, 40);
        QCOMPARE(core.restoreAnchor(anchor, 225, 200), qint64(305));
        core.setValue(0, 80);
        QCOMPARE(core.restoreAnchor(anchor, 225, 200), qint64(345));
        anchor = core.anchorForRemoval(345, false, true, 0, 2);
        QCOMPARE(anchor.index, 2);
        core.remove(0, 2);
        QCOMPARE(core.restoreAnchor(anchor, 345, 200), qint64(225));

        const auto bottom = core.captureAnchor(core.maximumOffset(200), true);
        QCOMPARE(bottom.kind, LongListCore::ViewAnchor::Bottom);
        core.insert(core.size(), 1, 150);
        QCOMPARE(core.restoreAnchor(bottom, 800, 200), qint64(950));
        QCOMPARE(core.captureAnchor(949, false).kind, LongListCore::ViewAnchor::Item);

        using P = LongListCore::SemanticAnchorPoint;
        qreal fraction = 0;
        QVERIFY(core.captureSemanticAnchorFraction(2, P::ItemBottom, 350, 200, fraction));
        QCOMPARE(fraction, qreal(-0.25));
        core.setValue(2, 400);
        QCOMPARE(core.lockedOffset(2, 200, 0, true, P::ItemBottom, fraction), qint64(450));
        const auto topFraction = core.itemTopFraction(2, 250, 200);
        QCOMPARE(core.lockedOffset(2, 400, topFraction, false, P::ItemCenter, 0), qint64(300));
    }
};

QTEST_APPLESS_MAIN(LongListCoreTest)
#include "LongListCoreTest.moc"
