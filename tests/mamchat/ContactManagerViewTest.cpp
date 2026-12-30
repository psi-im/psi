// SPDX-License-Identifier: GPL-2.0-or-later
#include "contactmanager/contactmanagerview.h"
#include "contactmanager/contactmanagermodel.h"
#include <QSortFilterProxyModel>
#include <QStandardItemModel>
#include <QtTest>

class ContactManagerViewTest : public QObject {
    Q_OBJECT
private slots:
    void keyboardAndBulkEdit()
    {
        QStandardItemModel model(3, 5);
        ContactManagerView view;
        view.setModel(&model);
        view.init();
        view.show();
        QSignalSpy search(&view, &ContactManagerView::searchRequested);
        QTest::keyClick(&view, Qt::Key_B);
        QCOMPARE(search.takeFirst().first().toString(), QString("b"));
        view.selectRow(0);
        QSignalSpy bulk(&view, &ContactManagerView::editSelectionRequested);
        QTest::mouseDClick(view.viewport(), Qt::LeftButton, Qt::ControlModifier,
                           view.visualRect(model.index(1, 0)).center());
        QCOMPARE(bulk.size(), 1);
        QCOMPARE(view.selectionModel()->selectedRows().size(), 2);
    }

    void filterAndSelect()
    {
        QStandardItemModel source(3, 5);
        using CM = ContactManagerModel;
        auto add = [&](int row, const QString &name, const QStringList &groups) {
            source.setData(source.index(row, CM::Nick), name);
            source.setData(source.index(row, CM::Nick), name + "@test.org", CM::JidRole);
            source.setData(source.index(row, CM::Group), groups, CM::GroupsRole);
        };
        add(0, "Alice", { "Friends", "Work" });
        add(1, "Bob", { "Workshop" });
        add(2, "Carol", {});
        QSortFilterProxyModel proxy;
        proxy.setSourceModel(&source);
        ContactManagerView view;
        view.setModel(&proxy);
        view.init();
        view.setFilter("work", CM::Group, false);
        QCOMPARE(view.visibleCount(), 2);
        view.setFilter("work", CM::Group, true);
        QCOMPARE(view.visibleCount(), 1);
        view.selectAll();
        QCOMPARE(view.selectionModel()->selectedRows().size(), 1);
        view.setFilter("", CM::Group, true);
        QCOMPARE(view.visibleCount(), 1);
        QCOMPARE(view.hiddenSelectionCount(), 1);
        view.selectAll();
        QCOMPARE(view.selectionModel()->selectedRows().size(), 2);
        view.sortByColumn(CM::Nick, Qt::DescendingOrder);
        QVERIFY(!view.isRowHidden(0));
        QCOMPARE(view.hiddenSelectionCount(), 1);
        view.setFilter("ALICE@test.org", -1, true);
        QCOMPARE(view.visibleCount(), 1);
        QVERIFY(!view.isRowHidden(2));
        source.removeRow(0);
        QCOMPARE(view.visibleCount(), 0);
        QCOMPARE(view.selectionModel()->selectedRows().size(), 1);
        view.setFilter("", -1, false);
        QCOMPARE(view.selectionModel()->selectedRows().first().data().toString(), QString("Carol"));
        view.clearSelection();
        view.setFilter("new", CM::Group, true);
        source.setData(source.index(0, CM::Group), QStringList { "New" }, CM::GroupsRole);
        QCOMPARE(view.visibleCount(), 1);
        QVERIFY(view.selectionModel()->selectedRows().isEmpty());
    }
};

QTEST_MAIN(ContactManagerViewTest)
#include "ContactManagerViewTest.moc"
