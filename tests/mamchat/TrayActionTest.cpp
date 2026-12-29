#include "TrayAction.h"

#include <QtTest>

class TrayActionTest : public QObject {
    Q_OBJECT
private slots:
    void onlineAccountsChange()
    {
        QMenu tray, accounts;
        QAction source("Join", nullptr);
        source.setEnabled(false);
        auto *copy = TrayAction::addWithPixmap(&tray, &source, 16);
        QVERIFY(!copy->isEnabled());
        QVERIFY(!copy->menu());

        QSignalSpy direct(&source, &QAction::triggered);
        source.setEnabled(true);
        QVERIFY(copy->isEnabled());
        copy->trigger();
        QCOMPARE(direct.count(), 1);

        accounts.addAction("A");
        auto *second = accounts.addAction("B");
        QSignalSpy selected(second, &QAction::triggered);
        source.setMenu(&accounts);
        QCOMPARE(copy->menu(), &accounts);
        copy->menu()->actions().last()->trigger();
        QCOMPARE(selected.count(), 1);
        QCOMPARE(direct.count(), 1);

        source.setMenu(nullptr);
        QVERIFY(!copy->menu());
        source.setEnabled(false);
        QVERIFY(!copy->isEnabled());
        source.setVisible(false);
        QVERIFY(!copy->isVisible());
        source.setVisible(true);
        QVERIFY(copy->isVisible());
        QVERIFY(!copy->isEnabled());
    }
};

QTEST_MAIN(TrayActionTest)
#include "TrayActionTest.moc"
