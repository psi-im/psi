/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "options/colorschemeeditor.h"
#include "schemepalette.h"
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QInputDialog>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QToolButton>
#include <QTreeView>
#include <QtTest>

class ColorSchemeEditorTest : public QObject {
    Q_OBJECT
private slots:
    void forestReachesExistingAndNewWidgets()
    {
        const auto    desktop = QApplication::palette();
        SchemePalette palette;
        QTreeView     participants;
        QLineEdit     composer;
        participants.show();
        composer.show();
        ColorSchemeEditor editor(new QWidget, nullptr);
        editor.restore({ }, { }, "dark", { });
        auto *scheme = editor.findChild<QComboBox *>("schemeSelector");
        scheme->setCurrentText("Forest");
        const auto forest = editor.colors()["dark"];
        palette.apply(forest);
        QWidget panel;
        QCOMPARE(panel.palette().color(QPalette::Window), QColor("#233830"));
        QTRY_COMPARE(participants.viewport()->palette().color(QPalette::Base), QColor("#233830"));
        QTRY_COMPARE(composer.palette().color(QPalette::Base), QColor("#233830"));
        QTRY_COMPARE(composer.palette().color(QPalette::Text), QColor("#e5f0e8"));
        QTRY_COMPARE(composer.palette().color(QPalette::Highlight), QColor("#407c5c"));
        QTRY_COMPARE(composer.palette().color(QPalette::PlaceholderText), QColor("#789987"));
        QCOMPARE(forest.value("muc.role-participant"), QColor("#b4ddbe"));
        QCOMPARE(palette.desktop(), desktop);
        const auto previous = QApplication::palette().cacheKey();
        palette.apply(forest);
        QCOMPARE(QApplication::palette().cacheKey(), previous);
        auto older = forest;
        for (const auto &key : forest.keys())
            if (key.startsWith("interface."))
                older.remove(key);
        older["muc.role-participant"]    = QColor("#a0b8ff");
        older["contactlist.status.away"] = QColor("#80b8ff");
        PsiColorScheme::upgrade(older);
        QCOMPARE(older, forest);
        scheme->setCurrentText("Twilight");
        palette.apply(editor.colors()["dark"]);
        QTRY_COMPARE(participants.viewport()->palette().color(QPalette::Base), QColor("#17212b"));
        palette.apply({ });
        QCOMPARE(QApplication::palette(), desktop);
        QTRY_COMPARE(composer.palette().color(QPalette::Base), desktop.color(QPalette::Base));
    }

    void allSchemesFollowDesktopChanges()
    {
        SchemePalette palette;
        const auto    original = QApplication::palette();
        for (const auto &preset : PsiColorScheme::presets) {
            const auto values = preset.apply({ });
            palette.apply(values);
            QCOMPARE(QApplication::palette().window().color(), QColor::fromRgb(preset.window));
            QCOMPARE(QApplication::palette().base().color(), QColor::fromRgb(preset.surface));
            QCOMPARE(QApplication::palette().highlight().color(), QColor::fromRgb(preset.accent));
            QCOMPARE(palette.desktop(), original);
        }
        auto external = original;
        external.setColor(QPalette::Base, QColor("#334455"));
        QApplication::setPalette(external);
        QCOMPARE(palette.desktop(), external);
        palette.clear();
        QCOMPARE(QApplication::palette(), external);
        QApplication::setPalette(original);
    }

    void independentSchemes()
    {
        ColorSchemeEditor                 editor(new QWidget, nullptr);
        const ColorSchemeEditor::Palettes initial { { "dark", { { "chat.text", Qt::white } } },
                                                    { "light", { { "chat.text", Qt::black } } } };
        editor.restore(initial, initial, "dark", { });
        auto *desktop = editor.findChild<QComboBox *>("paletteSelector");
        auto *scheme  = editor.findChild<QComboBox *>("schemeSelector");
        QCOMPARE(scheme->count(), 6);
        scheme->setCurrentText("Twilight");
        QCOMPARE(editor.colors()["dark"]["chat.bubble-incoming"], QColor("#182533"));
        QCOMPARE(editor.colors()["dark"]["chat.bubble-outgoing"], QColor("#2b5278"));
        desktop->setCurrentIndex(0);
        QCOMPARE(scheme->count(), 6);
        QCOMPARE(editor.colors()["light"], initial["light"]);
        scheme->setCurrentText("Lagoon");
        desktop->setCurrentIndex(1);
        QCOMPARE(scheme->currentText(), QString("Twilight"));
        QCOMPARE(editor.colors()["light"]["chat.background"], QColor("#e5f1ef"));
        scheme->setCurrentIndex(1);
        QCOMPARE(editor.colors()["dark"], initial["dark"]);
    }

    void userCopy()
    {
        ColorSchemeEditor                 editor(new QWidget, nullptr);
        const ColorSchemeEditor::Palettes defaults {
            { "dark", { { "chat.text", Qt::white }, { "chat.background", QColor() } } }
        };
        auto initial                 = defaults;
        initial["dark"]["chat.text"] = QColor("#badbee");
        editor.restore(initial, defaults, "dark", { });
        QTimer::singleShot(0, &editor, [&] {
            if (auto *input = editor.findChild<QInputDialog *>()) {
                input->setTextValue("Night");
                input->accept();
            }
        });
        editor.findChild<QPushButton *>("saveScheme")->click();
        auto *scheme = editor.findChild<QComboBox *>("schemeSelector");
        QCOMPARE(scheme->currentText(), QString("Night"));
        editor.restore(defaults, defaults, "dark", editor.savedSchemes());
        scheme->setCurrentText("Night");
        QCOMPARE(editor.colors(), initial);
        QTimer::singleShot(0, &editor, [&] {
            if (auto *question = editor.findChild<QMessageBox *>())
                question->button(QMessageBox::Yes)->click();
        });
        editor.findChild<QPushButton *>("deleteScheme")->click();
        QCOMPARE(scheme->findText("Night"), -1);
        QCOMPARE(editor.colors(), initial);
    }

    void livePicker()
    {
        auto             *controls = new QWidget;
        ColorSchemeEditor editor(controls, nullptr);
        auto             *check = new QCheckBox(controls);
        editor.bind("chat.background", QPalette::Base, check, new QToolButton(controls));
        const ColorSchemeEditor::Palettes initial { { "dark", { { "chat.background", QColor("#102030") } } } };
        editor.restore(initial, initial, "dark", { });
        editor.resize(500, 350);
        editor.show();
        QVERIFY(QTest::qWaitForWindowExposed(&editor));
        auto        *preview = editor.findChild<QWidget *>("schemePreview");
        const QPoint pos(preview->width() - 4, 5);
        auto         sample = [&] { return preview->grab(QRect(pos, QSize(1, 1))).toImage().pixelColor(0, 0); };
        QSignalSpy   changes(&editor, &ColorSchemeEditor::changed);
        for (bool accept : { false, true }) {
            bool live = false;
            QTimer::singleShot(0, &editor, [&] {
                auto *picker = editor.findChild<QColorDialog *>();
                if (!picker)
                    return;
                picker->setCurrentColor(Qt::red);
                live = sample() == QColor(Qt::red);
                picker->setCurrentColor(Qt::green);
                live = live && sample() == QColor(Qt::green) && editor.colors() == initial;
                if (accept)
                    picker->accept();
                else
                    picker->reject();
            });
            QTest::mouseClick(preview, Qt::LeftButton, Qt::NoModifier, pos);
            QVERIFY(live);
            QCOMPARE(changes.count(), accept ? 1 : 0);
            QCOMPARE(sample(), accept ? QColor(Qt::green) : QColor("#102030"));
            QCOMPARE(sample(), editor.colors()["dark"]["chat.background"]);
        }
        QVERIFY(check->isChecked());
        check->click();
        QVERIFY(!editor.colors()["dark"]["chat.background"].isValid());
    }
};
QTEST_MAIN(ColorSchemeEditorTest)
#include "ColorSchemeEditorTest.moc"
