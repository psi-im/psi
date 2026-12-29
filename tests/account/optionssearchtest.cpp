#include "optionstree.h"
#include "optionstreemodel.h"

#include <QSortFilterProxyModel>
#include <QtTest/QTest>

class OptionsSearchTest : public QObject {
    Q_OBJECT
private slots:
    void searchAcrossViews()
    {
        OptionsTree tree;
        tree.setOption("chat.sound.startup", QStringLiteral("Bell"));
        tree.setOption("chat.sound.end", QStringLiteral("Click"));
        tree.setOption("chat.other", 7);
        OptionsTreeModel model(&tree);
        QSortFilterProxyModel proxy;
        proxy.setSourceModel(&model);
        proxy.setFilterRole(OptionsTreeModel::SearchRole);
        proxy.setFilterKeyColumn(-1);
        proxy.setFilterCaseSensitivity(Qt::CaseInsensitive);
        proxy.setRecursiveFilteringEnabled(true);

        for (const auto &query : { "STARTUP", "bEll", "chat.sound.st*" }) {
            proxy.setFilterWildcard(QString::fromLatin1(query));
            for (bool flat : { true, false }) {
                model.setFlat(flat);
                QModelIndex index;
                for (int level = 0; level < (flat ? 1 : 3); ++level) {
                    QCOMPARE(proxy.rowCount(index), 1);
                    index = proxy.index(0, 0, index);
                }
                QCOMPARE(model.indexToOptionName(proxy.mapToSource(index)), QStringLiteral("chat.sound.startup"));
            }
        }
        proxy.setFilterWildcard(QStringLiteral("no-result"));
        QCOMPARE(proxy.rowCount(), 0);
        QVERIFY(model.indexToOptionName(proxy.mapToSource(proxy.index(0, 0))).isEmpty());
        proxy.setFilterWildcard(QString());
        model.setFlat(true);
        QCOMPARE(proxy.rowCount(), 3);
    }
};

QTEST_GUILESS_MAIN(OptionsSearchTest)
#include "optionssearchtest.moc"
