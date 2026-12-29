// SPDX-License-Identifier: GPL-2.0-or-later
#include "rostertablist.h"

#include <QSignalSpy>
#include <QtTest/QTest>

class RosterTabListTest : public QObject {
    Q_OBJECT
private slots:
    void selectionAndLifetime()
    {
        QTabBar bar;
        RosterTabList list(&bar, nullptr);
        list.setActive(true);
        QVERIFY(list.isHidden());
        bar.addTab("One");
        bar.addTab("Two");
        bar.addTab("Three");
        list.syncTabs();
        QVERIFY(!list.isHidden());
        QCOMPARE(list.currentRow(), 0);
        QTest::keyClick(&list, Qt::Key_Down);
        QCOMPARE(bar.currentIndex(), 1);
        bar.setCurrentIndex(2);
        QCOMPARE(list.currentRow(), 2);
        bar.moveTab(2, 0);
        QCOMPARE(list.item(0)->text(), QStringLiteral("Three"));
        QCOMPARE(list.currentRow(), bar.currentIndex());
        bar.removeTab(1);
        list.syncTabs();
        QCOMPARE(list.count(), 2);
        QCOMPARE(list.item(1)->text(), QStringLiteral("Two"));
        list.setActive(false);
        QVERIFY(list.isHidden());
        bar.setCurrentIndex(1);
        list.setActive(true);
        QCOMPARE(list.currentRow(), 1);
        bar.removeTab(1);
        bar.removeTab(0);
        list.syncTabs();
        QVERIFY(list.isHidden());
        QCOMPARE(list.count(), 0);
    }

    void labelsAndMiddleClick()
    {
        QTabBar bar;
        bar.addTab("One");
        bar.addTab("Two");
        RosterTabList list(&bar, nullptr);
        list.setActive(true);
        bar.setTabData(1, "[3] Alice && Bob");
        bar.setTabTextColor(1, Qt::red);
        list.syncTab(1);
        QCOMPARE(list.item(1)->text(), QStringLiteral("[3] Alice & Bob"));
        QCOMPARE(list.item(1)->foreground().color(), QColor(Qt::red));
        QSignalSpy clicks(&list, &RosterTabList::middleClicked);
        QTest::mouseClick(list.viewport(), Qt::MiddleButton, {}, list.visualItemRect(list.item(1)).center());
        QCOMPARE(clicks.count(), 1);
        QCOMPARE(clicks.first().first().toInt(), 1);
        QCOMPARE(bar.currentIndex(), 0);
    }
};

QTEST_MAIN(RosterTabListTest)
#include "rostertablisttest.moc"
