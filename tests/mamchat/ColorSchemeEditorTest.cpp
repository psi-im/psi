/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "options/colorschemeeditor.h"
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QInputDialog>
#include <QMessageBox>
#include <QPushButton>
#include <QToolButton>
#include <QtTest>

class ColorSchemeEditorTest : public QObject {
    Q_OBJECT
private slots:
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
