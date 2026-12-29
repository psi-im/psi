#include "rostertoolbar.h"
#include <QtTest/QTest>

class RosterToolbarTest : public QObject {
    Q_OBJECT
private slots:
    void migrate_data()
    {
        QTest::addColumn<bool>("custom");
        QTest::addColumn<bool>("removed");
        QTest::addColumn<bool>("elsewhere");
        QTest::newRow("old default") << false << false << false;
        QTest::newRow("custom toolbar") << true << false << false;
        QTest::newRow("removed by user") << false << true << false;
        QTest::newRow("another toolbar") << false << false << true;
    }

    void migrate()
    {
        QFETCH(bool, custom);
        QFETCH(bool, removed);
        QFETCH(bool, elsewhere);
        QStringList keys { "menu_options", "menu_add_contact", "view_groups", "menu_join_groupchat",
                           "menu_disco", "menu_play_sounds", "menu_xml_console" };
        if (custom)
            keys.swapItemsAt(0, 1);
        const auto xml = QStringLiteral("<options><options><ui><contactlist>%1<toolbars>"
                                        "<m0><actions type='QStringList'><item>%2</item></actions></m0>"
                                        "%3</toolbars></contactlist></ui></options></options>")
                             .arg(removed ? "<activity-mode type='bool'>false</activity-mode>" : "",
                                  keys.join("</item><item>"),
                                  elsewhere ? "<m1><actions><item>show_activity</item></actions></m1>" : "");
        QDomDocument doc;
        QVERIFY(doc.setContent(xml));
        RosterToolbar::migrateActivity(doc.documentElement());
        RosterToolbar::migrateActivity(doc.documentElement());
        QStringList result;
        auto actions = doc.elementsByTagName("actions").at(0);
        for (auto item = actions.firstChildElement(); !item.isNull(); item = item.nextSiblingElement())
            result.append(item.text());
        if (!custom && !removed && !elsewhere) {
            keys.insert(2, "show_activity");
            QCOMPARE(RosterToolbar::defaultActions(), keys);
        }
        QCOMPARE(result, keys);
    }
};

QTEST_GUILESS_MAIN(RosterToolbarTest)
#include "rostertoolbartest.moc"
