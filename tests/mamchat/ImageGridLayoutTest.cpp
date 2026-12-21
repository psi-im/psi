// SPDX-License-Identifier: MIT
#include <QtTest>
#include "widgets/ImageGridLayout.h"

using namespace Psi;

class ImageGridLayoutTest : public QObject
{
    Q_OBJECT
private slots:
    void empty()
    {
        const auto result = ImageGridLayout::calculate({}, {});
        QVERIFY(result.items.isEmpty());
        QCOMPARE(result.size, QSize(0, 0));
    }

    void justifiedRow()
    {
        ImageGridLayout::Options options;
        options.maxWidth = 648;
        const auto result = ImageGridLayout::calculate(
            {QSize(160, 160), QSize(320, 160), QSize(160, 160)}, options);
        QCOMPARE(result.items.size(), 3);
        QCOMPARE(result.items[0].top(), result.items[1].top());
        QCOMPARE(result.items[1].left(), result.items[0].right() + 1 + options.spacing);
        QCOMPARE(result.items[1].width(), 2 * result.items[0].width());
        QCOMPARE(result.items[2].right() + 1, options.maxWidth);
    }

    void manyAndExtremeImages()
    {
        QVector<QSize> images;
        for (int i = 0; i < 60; ++i) {
            images.append(QSize(400, 300));
            images.append(QSize(1, 10000));
            images.append(QSize(10000, 1));
            images.append(QSize());
        }
        for (int width : {1, 73, 96, 240, 360, 600}) {
            ImageGridLayout::Options options;
            options.maxWidth = width;
            const auto result = ImageGridLayout::calculate(images, options);
            QCOMPARE(result.items.size(), images.size());
            QVERIFY(result.size.width() <= width);
            QVERIFY(result.size.height() > options.maxRowHeight);
            const QRect bounds(QPoint(), result.size);
            QRect previous;
            for (const auto& item : result.items) {
                QVERIFY(bounds.contains(item));
                QVERIFY(item.width() >= qMin(width, options.minItemWidth));
                QVERIFY(item.height() >= options.minItemHeight);
                QVERIFY(item.height() <= options.maxRowHeight);
                if (!previous.isNull()) {
                    if (item.top() == previous.top()) {
                        QCOMPARE(item.left(), previous.right() + 1 + options.spacing);
                        QCOMPARE(item.height(), previous.height());
                    } else {
                        QCOMPARE(item.left(), 0);
                        QCOMPARE(item.top(), previous.bottom() + 1 + options.spacing);
                    }
                }
                previous = item;
            }
        }
    }

    void narrowWidthAddsRows()
    {
        QVector<QSize> images(12, QSize(100, 100));
        ImageGridLayout::Options options;
        const auto wide = ImageGridLayout::calculate(images, options);
        options.maxWidth = 240;
        const auto narrow = ImageGridLayout::calculate(images, options);
        QVERIFY(narrow.size.height() > wide.size.height());
    }
};

QTEST_APPLESS_MAIN(ImageGridLayoutTest)
#include "ImageGridLayoutTest.moc"
