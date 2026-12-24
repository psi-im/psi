// Adapted from MatterLeast's SidebarUpdateBannerTest (author-authorized port).
#include <QtTest>

#include "../../src/update/SidebarUpdateBanner.h"

#include <QMenu>
#include <QContextMenuEvent>
#include <QProgressBar>
#include <QPushButton>
#include <QSignalSpy>

using PsiUpdater::SidebarUpdateBanner;

class SidebarUpdateBannerTest : public QObject
{
    Q_OBJECT

private slots:
    void hiddenUntilAnUpdateIsFound()
    {
        QWidget window;
        SidebarUpdateBanner banner(&window);
        window.show();
        QVERIFY(banner.isHidden());
        banner.showUpdate(SidebarUpdateBanner::Phase::Ready,
                          QStringLiteral("2.1"));
        QVERIFY(banner.isVisible());
        banner.clearUpdate();
        QVERIFY(banner.isHidden());
    }

    void downloadingRemainsClickableAndShowsProgress()
    {
        QWidget window;
        SidebarUpdateBanner banner(&window);
        window.show();
        QSignalSpy activated(&banner, &SidebarUpdateBanner::activated);
        banner.showUpdate(SidebarUpdateBanner::Phase::Downloading,
                          QStringLiteral("2.1"), 42);
        auto* button = banner.findChild<QPushButton*>(QStringLiteral("sidebarUpdateButton"));
        auto* progress = banner.findChild<QProgressBar*>(QStringLiteral("sidebarUpdateProgress"));
        QVERIFY(button);
        QVERIFY(progress);
        QVERIFY(button->isEnabled());
        QVERIFY(button->text().contains(QStringLiteral("42%")));
        QVERIFY(progress->isVisible());
        QCOMPARE(progress->value(), 42);

        QTest::mouseClick(button, Qt::LeftButton);
        QCOMPARE(activated.size(), 1);
        banner.showUpdate(SidebarUpdateBanner::Phase::Downloading,
                          QStringLiteral("2.1"), 68, true);
        QVERIFY(button->text().contains(QStringLiteral("Restart after download")));

        banner.showUpdate(SidebarUpdateBanner::Phase::Ready,
                          QStringLiteral("2.1"));
        QVERIFY(!progress->isVisible());
        QTest::mouseClick(button, Qt::LeftButton);
        QCOMPARE(activated.size(), 2);
    }

    void sameMenuForArrowAndContextClick()
    {
        SidebarUpdateBanner banner;
        banner.showUpdate(SidebarUpdateBanner::Phase::Available, QStringLiteral("2.1"));
        auto* button = banner.findChild<QPushButton*>(QStringLiteral("sidebarUpdateButton"));
        auto* arrow = banner.findChild<QPushButton*>(QStringLiteral("sidebarUpdateMenuButton"));
        auto* menu = banner.findChild<QMenu*>();
        QVERIFY(button && arrow && menu);
        QSignalSpy later(&banner, &SidebarUpdateBanner::laterRequested);
        QSignalSpy skip(&banner, &SidebarUpdateBanner::skipRequested);
        QSignalSpy restart(&banner, &SidebarUpdateBanner::activated);
        arrow->click();
        QVERIFY(menu->isVisible());
        menu->actions().at(2)->trigger();
        menu->close();
        QCOMPARE(later.size(), 1);
        QContextMenuEvent event(QContextMenuEvent::Mouse, QPoint(1, 1), button->mapToGlobal(QPoint(1, 1)));
        QApplication::sendEvent(button, &event);
        QVERIFY(menu->isVisible());
        menu->actions().last()->trigger();
        QCOMPARE(skip.size(), 1);
        QCOMPARE(restart.size(), 0);
        banner.clearUpdate();
        QVERIFY(!menu->isVisible());
    }

    void failedUpdateRemainsRetryable()
    {
        QWidget window;
        SidebarUpdateBanner banner(&window);
        window.show();
        banner.showUpdate(SidebarUpdateBanner::Phase::Failed,
                          QStringLiteral("2.1"),
                          -1, false, QStringLiteral("Download failed"));
        const auto* button = banner.findChild<QPushButton*>(QStringLiteral("sidebarUpdateButton"));
        QVERIFY(button);
        QVERIFY(button->text().contains(QStringLiteral("Retry")));
        QVERIFY(button->toolTip().contains(QStringLiteral("Download failed")));
    }
};

QTEST_MAIN(SidebarUpdateBannerTest)
#include "banner_test.moc"
