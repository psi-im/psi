/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "mediadownloadpolicy.h"
#include "mediaplaybackpolicy.h"

#include <QtTest>

class MediaDownloadPolicyTest final : public QObject {
    Q_OBJECT

    static MediaDownloadPolicy::Settings settings()
    {
        MediaDownloadPolicy::Settings settings;
        settings.chatLimit      = 5 * 1024 * 1024;
        settings.groupchatLimit = 1024 * 1024;
        return settings;
    }

private slots:
    void sharedConsumersReleaseOnlyTheirOwnLease()
    {
        MediaDownloadPolicy::DownloadBudget budget;
        QObject first, second, third;
        const auto half = MediaDownloadPolicy::TemporaryLimit;
        auto a = budget.reserve(&first, half);
        auto b = budget.reserve(&first, half);
        QVERIFY(a && a == b);
        auto c = budget.reserve(&second, half);
        QVERIFY(c);
        a.reset();
        QVERIFY(!budget.reserve(&third, 1));
        b.reset();
        QVERIFY(budget.reserve(&third, half));
    }

    void unknownSizeIsCappedByRemainingSpace()
    {
        MediaDownloadPolicy::DownloadBudget budget;
        QObject first, second;
        const auto half = MediaDownloadPolicy::TemporaryLimit;
        auto a = budget.reserve(&first, half);
        QVERIFY(a);
        auto b = budget.reserve(&second, std::nullopt, half - 7);
        QVERIFY(b);
        QCOMPARE(b->bytes, quint64(7));
        b.reset();
        QVERIFY(!budget.reserve(&second, std::nullopt, half));
        QVERIFY(!budget.reserve(&second, 1, MediaDownloadPolicy::SharesQuota + 1));
        QVERIFY(!budget.reserve(&second, half + 1));
    }

    void onlyFilesAboveHalfTheQuotaRequireADestination()
    {
        const auto half = MediaDownloadPolicy::SharesQuota / 2;
        QVERIFY(!MediaDownloadPolicy::needsDestination(half));
        QVERIFY(MediaDownloadPolicy::needsDestination(half + 1));
        QVERIFY(MediaDownloadPolicy::needsDestination(quint64(1) << 34));
        auto policy = settings();
        policy.groupchatLimit = policy.chatLimit = half + 1;
        QCOMPARE(MediaDownloadPolicy::limit(policy, true, false), half);
        QCOMPARE(MediaDownloadPolicy::limit(policy, false, true), half);
        QCOMPARE(MediaDownloadPolicy::limit(policy, false, false), quint64(0));
    }

    void playbackBackendsKeepTheSupportedBaselinesUsable()
    {
        QVERIFY(!MediaPlaybackPolicy::deviceStreaming(QT_VERSION_CHECK(5, 15, 0), {}));
        QVERIFY(!MediaPlaybackPolicy::deviceStreaming(QT_VERSION_CHECK(6, 4, 0), {}));
        QVERIFY(MediaPlaybackPolicy::deviceStreaming(QT_VERSION_CHECK(6, 4, 0), "ffmpeg"));
        QVERIFY(MediaPlaybackPolicy::deviceStreaming(QT_VERSION_CHECK(6, 10, 0), {}));
        QVERIFY(!MediaPlaybackPolicy::deviceStreaming(QT_VERSION_CHECK(6, 10, 0), "gstreamer"));
        QVERIFY(!MediaPlaybackPolicy::deviceStreaming(QT_VERSION_CHECK(6, 10, 0), "darwin"));
    }

    void jingleSaveKeepsPartialAndSeekableDownloadsRanged()
    {
        using MediaDownloadPolicy::preferWholeJingle;
        QVERIFY(preferWholeJingle(QStringLiteral("application/octet-stream"), true));
        QVERIFY(preferWholeJingle(QStringLiteral("application/x-msdownload"), true));
        QVERIFY(!preferWholeJingle(QStringLiteral("application/x-msdownload"), false));
        QVERIFY(!preferWholeJingle(QStringLiteral("audio/ogg"), true));
        QVERIFY(!preferWholeJingle(QStringLiteral("video/mp4"), true));
    }

    void chatsDownloadOnlyFromTrustedSenders()
    {
        QCOMPARE(MediaDownloadPolicy::limit(settings(), false, true), quint64(5 * 1024 * 1024));
        QCOMPARE(MediaDownloadPolicy::limit(settings(), false, false), quint64(0));
    }

    void groupchatsDownloadFromEveryone()
    {
        QCOMPARE(MediaDownloadPolicy::limit(settings(), true, false), quint64(1024 * 1024));
        QCOMPARE(MediaDownloadPolicy::limit(settings(), true, true), quint64(1024 * 1024));
    }

    void nothingDownloadsWithoutPreviews()
    {
        auto withoutPreviews     = settings();
        withoutPreviews.previews = false;
        withoutPreviews.groupchatPreviews = false;
        QCOMPARE(MediaDownloadPolicy::limit(withoutPreviews, false, true), quint64(0));
        QCOMPARE(MediaDownloadPolicy::limit(withoutPreviews, true, true), quint64(0));
    }

    void chatAndGroupchatPreviewsAreIndependent()
    {
        auto policy = settings();
        policy.groupchatPreviews = false;
        QVERIFY(MediaDownloadPolicy::previewsEnabled(policy, false));
        QVERIFY(!MediaDownloadPolicy::previewsEnabled(policy, true));
        QCOMPARE(MediaDownloadPolicy::limit(policy, false, true), policy.chatLimit);
        QCOMPARE(MediaDownloadPolicy::limit(policy, true, false), quint64(0));
        policy.previews = false;
        policy.groupchatPreviews = true;
        QVERIFY(!MediaDownloadPolicy::previewsEnabled(policy, false));
        QVERIFY(MediaDownloadPolicy::previewsEnabled(policy, true));
        QCOMPARE(MediaDownloadPolicy::limit(policy, false, true), quint64(0));
        QCOMPARE(MediaDownloadPolicy::limit(policy, true, false), policy.groupchatLimit);
    }

    void choicesStartWithNeverAndGrow()
    {
        const auto choices = MediaDownloadPolicy::choices();
        QVERIFY(choices.size() > 1);
        QCOMPARE(choices.first(), quint64(0));
        for (int i = 1; i < choices.size(); ++i)
            QVERIFY(choices.at(i) > choices.at(i - 1));
        // The defaults in options/default.xml are among them.
        QVERIFY(choices.contains(5 * 1024 * 1024));
        QVERIFY(choices.contains(1024 * 1024));
    }
};

QTEST_GUILESS_MAIN(MediaDownloadPolicyTest)
#include "downloadpolicy.moc"
