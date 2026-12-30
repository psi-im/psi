#include "RosterAccountLayout.h"

#include <QtTest>

class RosterAccountLayoutTest : public QObject {
    Q_OBJECT
private slots:
    void largeFont()
    {
        QFont font;
        font.setPointSize(14);
        QImage screen(1024, 80, QImage::Format_ARGB32);
        screen.setDotsPerMeterX(7559);
        screen.setDotsPerMeterY(7559); // 192 dpi
        const QFontMetrics metrics(font, &screen);
        const QString name = QStringLiteral("ACCOUNT123456789");
        const QString count = QStringLiteral("(10/123)");
        const QSize lock(32, 32);
        const int full = metrics.horizontalAdvance(name) + lock.width() + metrics.horizontalAdvance(count) + 6;
        for (auto direction : { Qt::LeftToRight, Qt::RightToLeft }) {
            for (int width : { full + 100, full, full - 40, 100, 20 }) {
                const QRect area(32, 4, width, 60);
                const auto layout = RosterAccountLayout::calculate(area, direction, metrics, name, lock, count);
                QCOMPARE(layout.count.isValid(), width > 100);
                QCOMPARE(layout.lock.isValid(), width >= lock.width());
                QCOMPARE(layout.label == name, width >= full);
                for (const auto &box : { layout.name, layout.lock, layout.count })
                    QVERIFY(!box.isValid() || area.contains(box));
                QVERIFY(!layout.name.intersects(layout.lock));
                QVERIFY(!layout.name.intersects(layout.count));
                QVERIFY(!layout.lock.intersects(layout.count));
                if (layout.count.isValid()) {
                    QCOMPARE(layout.count.width(), metrics.horizontalAdvance(count));
                    QCOMPARE(layout.name.left() < layout.lock.left(), direction == Qt::LeftToRight);
                    QCOMPARE(layout.lock.left() < layout.count.left(), direction == Qt::LeftToRight);
                }
            }
        }
    }
};

QTEST_MAIN(RosterAccountLayoutTest)
#include "RosterAccountLayoutTest.moc"
