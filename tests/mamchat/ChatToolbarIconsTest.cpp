#include "ChatToolbarIcons.h"

#include <QtTest>

class ChatToolbarIconsTest : public QObject {
    Q_OBJECT
private slots:
    void resizeAndToggle()
    {
        QToolBar bar;
        QPixmap  image(16, 16);
        image.fill(Qt::red);
        auto *action = bar.addAction(QIcon(image), "Encryption");
        ChatToolbarIcons::apply(&bar, 32, 20);
        auto *button = qobject_cast<QToolButton *>(bar.widgetForAction(action));
        QVERIFY(button);
        QCOMPARE(button->iconSize(), QSize(32, 32));
        QCOMPARE(button->icon().pixmap(32).size(), QSize(32, 32));
        QCOMPARE(action->icon().pixmap(32).size(), QSize(16, 16));

        image.fill(Qt::green);
        action->setIcon(QIcon(image));
        action->setToolTip("Enabled");
        const auto updated = button->icon().pixmap(32);
        QCOMPARE(updated.size(), QSize(32, 32));
        QCOMPARE(updated.toImage().pixelColor(0, 0), QColor(Qt::green));

        bar.show();
        const auto rendered = button->grab();
        const auto pixels   = rendered.toImage();
        int        width    = 0;
        for (int x = 0; x < pixels.width(); ++x) {
            const auto color = pixels.pixelColor(x, pixels.height() / 2);
            if (color.green() > 200 && color.red() < 50 && color.blue() < 50)
                ++width;
        }
        QVERIFY(width >= 30 * rendered.devicePixelRatio());

        bar.clear();
        bar.addAction(action);
        ChatToolbarIcons::apply(&bar, 0, 20);
        button = qobject_cast<QToolButton *>(bar.widgetForAction(action));
        QVERIFY(button);
        QCOMPARE(button->iconSize(), QSize(20, 20));
        QCOMPARE(button->icon().cacheKey(), action->icon().cacheKey());
    }
};

QTEST_MAIN(ChatToolbarIconsTest)
#include "ChatToolbarIconsTest.moc"
