/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "widgets/tabbar.h"

#include <QAbstractButton>
#include <QApplication>
#include <QPainter>
#include <QProxyStyle>
#include <QSignalSpy>
#include <QStyle>
#include <QStyleOptionTab>
#include <QTest>
#include <utility>

class TabPaintProbe : public QProxyStyle {
public:
    mutable QList<qreal> scales;
    mutable QStringList  labels;

    void drawControl(ControlElement element, const QStyleOption *option, QPainter *painter,
                     const QWidget *widget = nullptr) const override
    {
        // Unselected tabs are painted whole, the active label is drawn separately.
        if (element == CE_TabBarTab || element == CE_TabBarTabLabel) {
            labels.append(static_cast<const QStyleOptionTab *>(option)->text);
            scales.append(painter->deviceTransform().m11());
            return;
        }
        QProxyStyle::drawControl(element, option, painter, widget);
    }
};

class TabCloseTest : public QObject {
    Q_OBJECT

private slots:
    void independentMultiRowWidths()
    {
        TabPaintProbe style;
        TabBar        bar;
        bar.setStyle(&style);
        bar.resize(1000, 100);
        bar.setUsesScrollButtons(false);
        bar.setMultiRow(true);
        const QString first = QStringLiteral("A&&B&&Cdefghijk");
        const QString second = QString::fromUtf8("x😀yzabcdef");
        bar.addTab(first);
        bar.addTab(second);
        bar.setTabPinned(0, true);
        bar.show();
        bar.setMultiRowWidths(5, 3);
        const int narrow = bar.tabRect(0).width();
        const int shortLabel = bar.tabRect(1).width();
        style.labels.clear();
        bar.grab();
        QVERIFY(style.labels.contains(QStringLiteral("A&&B&&C")));
        QVERIFY(style.labels.contains(QString::fromUtf8("x😀…")));
        QCOMPARE(bar.tabText(0), first);
        QCOMPARE(bar.tabText(1), second);

        bar.setMultiRowWidths(16, 3);
        QVERIFY(bar.tabRect(0).width() > narrow);
        QCOMPARE(bar.tabRect(1).width(), shortLabel);
        bar.setMultiRowWidths(16, 40);
        QVERIFY(bar.tabRect(1).width() > shortLabel);
        style.labels.clear();
        bar.grab();
        QVERIFY(style.labels.contains(first));
        QVERIFY(style.labels.contains(second));
    }

    void pinnedTabsExactlyFillRow()
    {
        TabBar bar;
        bar.resize(1000, 100);
        bar.setUsesScrollButtons(false);
        bar.setMultiRow(true);
        bar.setMultiRowWidths(6, 20);
        bar.addTab(QStringLiteral("Alpha"));
        bar.addTab(QStringLiteral("Beta"));
        bar.setTabPinned(0, true);
        bar.setTabPinned(1, true);
        bar.show();
        bar.layoutTabs();
        const int width = bar.tabRect(0).width();
        bar.resize(2 * width, 100);
        bar.layoutTabs();
        QCOMPARE(bar.tabRect(0).top(), bar.tabRect(1).top());
        QCOMPARE(bar.tabRect(1).right(), bar.width() - 1);
        bar.setMultiRowWidths(12, 20);
        QVERIFY(bar.tabRect(0).top() != bar.tabRect(1).top());
        QCOMPARE(bar.tabAt(bar.tabRect(1).center()), 1);
    }

    void multiRowLabelsUseDisplayScale()
    {
        TabPaintProbe style;
        TabBar        bar;
        bar.setStyle(&style);
        bar.resize(451, 400);
        bar.setUsesScrollButtons(false);
        bar.setMultiRow(true);
        for (int i = 0; i < 9; ++i)
            bar.addTab(QStringLiteral("Sample Tab %1").arg(i));
        bar.setCurrentIndex(4);
        bar.show();
        bar.layoutTabs();
        QVERIFY(bar.tabRect(0).top() != bar.tabRect(8).top());

        style.scales.clear();
        const auto image = bar.grab();
        QCOMPARE(style.scales.size(), bar.count());
        for (qreal scale : std::as_const(style.scales))
            QCOMPARE(scale, image.devicePixelRatioF());
    }

    void removedTabButtonDoesNotEmitCloseRequested()
    {
        TabBar bar;
        bar.resize(480, 48);
        bar.setTabsClosable(true);
        bar.setMultiRow(true);
        bar.addTab(QStringLiteral("First"));
        bar.addTab(QStringLiteral("Second"));
        bar.show();
        const auto side = static_cast<QTabBar::ButtonPosition>(
            bar.style()->styleHint(QStyle::SH_TabBar_CloseButtonPosition, nullptr, &bar));
        auto *removed = qobject_cast<QAbstractButton *>(bar.tabButton(1, side));
        auto *remaining = qobject_cast<QAbstractButton *>(bar.tabButton(0, side));
        QVERIFY(removed);
        QVERIFY(remaining);
        QVERIFY(removed != remaining);

        QSignalSpy requested(&bar, &QTabBar::tabCloseRequested);
        bar.removeTab(1);
        QCOMPARE(bar.count(), 1);
        QVERIFY(!removed->isEnabled());
        // The close button survives until DeferredDelete is processed.
        // Even an already queued clicked(bool) signal must be disconnected.
        QVERIFY(QMetaObject::invokeMethod(removed, "clicked", Qt::DirectConnection, Q_ARG(bool, false)));
        QCOMPARE(requested.count(), 0);

        remaining->click();
        QCOMPARE(requested.count(), 1);
        QCOMPARE(requested.takeFirst().at(0).toInt(), 0);
    }

    void removedAndUnmappedTabsCannotBeClosed()
    {
        TabBar bar;
        bar.resize(480, 48);
        bar.setTabsClosable(true);
        bar.setMultiRow(true);
        bar.addTab(QStringLiteral("First"));
        bar.addTab(QStringLiteral("Second"));
        bar.show();
        const auto side = static_cast<QTabBar::ButtonPosition>(
            bar.style()->styleHint(QStyle::SH_TabBar_CloseButtonPosition, nullptr, &bar));
        auto *last = qobject_cast<QAbstractButton *>(bar.tabButton(1, side));
        QVERIFY(last);
        QSignalSpy requested(&bar, &QTabBar::tabCloseRequested);
        bar.removeTab(1);
        // A direct, late click on the removed close-button must not be
        // interpreted as tab -1 by TabDlg.
        last->click();
        QCOMPARE(requested.count(), 0);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
};

QTEST_MAIN(TabCloseTest)
#include "TabCloseTest.moc"
