/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "options/colorschemeeditor.h"
#include "schemepalette.h"
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QHelpEvent>
#include <QInputDialog>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QStyle>
#include <QTabWidget>
#include <QToolButton>
#include <QToolTip>
#include <QTreeView>
#include <QtTest>

class ColorSchemeEditorTest : public QObject {
    Q_OBJECT
private slots:
#ifdef Q_OS_WIN
    void nativeStyleFollowsWidgetPalette()
    {
        const auto originalStyle = QApplication::style()->objectName();
        const auto originalPalette = QApplication::palette();
        // Offscreen tests may already be running Fusion.
        QVERIFY(QApplication::setStyle(QStringLiteral("Windows")));
        const auto desktop = QApplication::palette();
        const auto desktopToolTip = QToolTip::palette();
        SchemePalette palette;
        QComboBox combo;
        QTabWidget tabs;
        palette.apply({ { "chat.text", Qt::red } });
        QCOMPARE(combo.style()->objectName(), QStringLiteral("windows"));

        palette.apply({}, "dark");
        QMenu menu;
        auto *fusion = QApplication::style();
        QCOMPARE(fusion->objectName(), QStringLiteral("fusion"));
        QCOMPARE(combo.style(), fusion);
        QCOMPARE(tabs.style(), fusion);
        QCOMPARE(menu.style(), fusion);
        QCOMPARE(menu.palette().color(QPalette::Window), QApplication::palette().color(QPalette::Window));
        QCOMPARE(QToolTip::palette().color(QPalette::ToolTipBase), QApplication::palette().color(QPalette::ToolTipBase));
        QCOMPARE(QToolTip::palette().color(QPalette::ToolTipText), QApplication::palette().color(QPalette::ToolTipText));
        palette.apply({ { "interface.surface", QColor("#eeeeee") } });
        QCOMPARE(QApplication::style(), fusion);
        QCOMPARE(palette.desktop(), desktop);
        palette.apply({}, "auto");
        QCOMPARE(QApplication::style()->objectName(), QStringLiteral("windows"));
        QCOMPARE(QApplication::palette(), desktop);
        QCOMPARE(QToolTip::palette(), desktopToolTip);

        // A custom light palette also needs Fusion on a light desktop.
        palette.apply({ { "interface.surface", QColor("#eeeeee") } });
        QCOMPARE(QApplication::style()->objectName(), QStringLiteral("fusion"));
        palette.clear();
        QCOMPARE(QApplication::style()->objectName(), QStringLiteral("windows"));

        QVERIFY(QApplication::setStyle(originalStyle));
        QApplication::setPalette(originalPalette);
    }
#endif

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
        auto *scheme = editor.findChild<QComboBox *>("systemDarkScheme");
        scheme->setCurrentText("Forest");
        const auto forest = editor.colors()["dark"];
        palette.apply(forest);
        QWidget panel;
        QCOMPARE(panel.palette().color(QPalette::Window), QColor("#15261f"));
        QCOMPARE(panel.palette().color(QPalette::Button), QColor("#345246"));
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
            const auto button = QApplication::palette().button().color();
            QCOMPARE(button, QColor::fromRgb(preset.button));
            QVERIFY(button != QApplication::palette().window().color());
            QVERIFY(button != QApplication::palette().base().color());
            QVERIFY(QApplication::palette().window().color().lightness()
                    < QApplication::palette().base().color().lightness());
            QCOMPARE(QApplication::palette().highlight().color(), QColor::fromRgb(preset.accent));
            QCOMPARE(palette.desktop(), original);
        }
        auto external = original;
        external.setColor(QPalette::Base, QColor("#334455"));
        QApplication::setPalette(external);
        // Fusion and the restored native style can polish inherited roles
        // differently. The explicit desktop override must survive both.
        QCOMPARE(QApplication::palette().base().color(), QColor("#334455"));
        QCOMPARE(palette.desktop(), QApplication::palette());
        palette.clear();
        const auto restored = QApplication::palette();
        QCOMPARE(restored.base().color(), QColor("#334455"));
        QApplication::setPalette(external);
        QCOMPARE(restored, QApplication::palette());
        QApplication::setPalette(original);
    }

    void onlyUneditedPresetsGainNewSurfaces()
    {
        for (const auto &preset : PsiColorScheme::presets) {
            const auto expected = preset.apply({ });
            auto       old      = expected;
            old.remove("interface.button");
            const QString name = QString::fromLatin1(preset.name);
            if (name != "Light" && name != "Dark") {
                if (preset.dark) {
                    old["interface.window"] = old.value("interface.surface");
                } else {
                    for (const auto *key :
                         { "interface.surface", "contactlist.background", "contactlist.status-change-animation2" })
                        old[key] = old.value("interface.window");
                }
            }
            auto custom              = old;
            custom["messages.quote"] = QColor("#987654");
            const auto before        = custom;
            PsiColorScheme::upgradeSurfaces(custom);
            QCOMPARE(custom, before);
            PsiColorScheme::upgradeSurfaces(old);
            QCOMPARE(old, expected);
        }
    }

    void autoFollowsAppModeEvenWithAnUnchangedQtPalette()
    {
        const auto original = QApplication::palette();
        auto light = original;
        light.setColor(QPalette::Base, Qt::white);
        light.setColor(QPalette::Window, Qt::white);
        QApplication::setPalette(light);
        light = QApplication::palette();
        SchemePalette palette;
        palette.apply({}, "auto", "dark");
        QCOMPARE(QApplication::palette().base().color(), QColor("#203442"));
        QCOMPARE(palette.desktop(), light);
        palette.apply({ { "interface.surface", QColor("#224433") } }, "auto", "dark");
        QCOMPARE(QApplication::palette().base().color(), QColor("#224433"));
        QCOMPARE(palette.desktop(), light);
        palette.apply({}, "auto", "light");
        QCOMPARE(QApplication::palette(), light);
        palette.apply({}, "light", "dark");
        QCOMPARE(QApplication::palette().base().color(), QColor("#ffffff"));
        palette.apply({}, "dark", "light");
        QCOMPARE(QApplication::palette().base().color(), QColor("#203442"));
        palette.apply({}, "auto", {});
        QCOMPARE(QApplication::palette(), light);

        auto dark = light;
        dark.setColor(QPalette::Base, Qt::black);
        QApplication::setPalette(dark);
        dark = QApplication::palette();
        palette.apply({}, "auto", "light");
        QCOMPARE(QApplication::palette().base().color(), QColor("#ffffff"));
        palette.apply({}, "auto", "dark");
        QCOMPARE(QApplication::palette(), dark);
        QApplication::setPalette(original);
    }

    void forcedModesKeepBothSchemes()
    {
        QPalette light, dark;
        light.setColor(QPalette::Base, Qt::white);
        dark.setColor(QPalette::Base, Qt::black);
        for (const auto &desktop : { light, dark }) {
            QCOMPARE(DesktopColorPalette::effectiveName("light", desktop), QString("light"));
            QCOMPARE(DesktopColorPalette::effectiveName("dark", desktop), QString("dark"));
            QCOMPARE(DesktopColorPalette::effectiveName("auto", desktop), DesktopColorPalette::name(desktop));
            QCOMPARE(DesktopColorPalette::effectiveName("other", desktop), DesktopColorPalette::name(desktop));
        }
        const QPalette original = QApplication::palette();
        SchemePalette  palette;
        palette.apply({ }, "dark");
        QCOMPARE(QApplication::palette().base().color(), QColor("#203442"));
        palette.apply({ }, "light");
        QCOMPARE(QApplication::palette().base().color(), QColor("#ffffff"));
        palette.apply({ }, "auto");
        QCOMPARE(QApplication::palette(), original);

        ColorSchemeEditor editor(new QWidget, nullptr);
        QSignalSpy        changes(&editor, &ColorSchemeEditor::changed);
        editor.restore({ }, { }, "light", { }, light, "dark");
        auto *lightBox = editor.findChild<QComboBox *>("systemLightScheme");
        auto *darkBox  = editor.findChild<QComboBox *>("systemDarkScheme");
        QVERIFY(lightBox && darkBox);
        QCOMPARE(changes.count(), 0);
        QCOMPARE(editor.mode(), QString("dark"));
        QVERIFY(!lightBox->isHidden() && !lightBox->isEnabled());
        QVERIFY(!darkBox->isHidden() && darkBox->isEnabled());
        darkBox->setCurrentText("Forest");
        editor.findChild<QRadioButton *>("lightMode")->click();
        QVERIFY(lightBox->isEnabled() && !darkBox->isEnabled());
        lightBox->setCurrentText("Lagoon");
        editor.findChild<QRadioButton *>("darkMode")->click();
        QCOMPARE(darkBox->currentText(), QString("Forest"));
        palette.apply(editor.colors()["dark"], editor.mode());
        QCOMPARE(QApplication::palette().base().color(), QColor("#233830"));
        palette.clear();
        editor.findChild<QRadioButton *>("autoMode")->click();
        QCOMPARE(editor.mode(), QString("auto"));
        QVERIFY(lightBox->isEnabled() && darkBox->isEnabled());
        QVERIFY(editor.findChild<QPushButton *>("lightEdit")->isChecked());
        QCOMPARE(lightBox->currentText(), QString("Lagoon"));
        QCOMPARE(changes.count(), 5);
    }

    void previewTooltipsUsePickerRole()
    {
        auto             *controls = new QWidget;
        ColorSchemeEditor editor(controls, nullptr);
        editor.bind("contactlist.profile.header-foreground", QPalette::Text, new QCheckBox("&Profile text:", controls),
                    new QToolButton(controls));
        editor.bind("contactlist.profile.header-background", QPalette::Base,
                    new QCheckBox("Profile background:", controls), new QToolButton(controls));
        editor.restore({ }, { }, "dark", { });
        editor.findChild<QComboBox *>("systemDarkScheme")->setCurrentText("Forest");
        editor.resize(500, 370);
        editor.show();
        QVERIFY(QTest::qWaitForWindowExposed(&editor));
        auto *preview = editor.findChild<QWidget *>("schemePreview");
        preview->grab();
        auto tooltip = [&](const QPoint &p) {
            QHelpEvent help(QEvent::ToolTip, p, preview->mapToGlobal(p));
            QApplication::sendEvent(preview, &help);
            return QToolTip::text();
        };
        const auto text = tooltip({ 9, 9 });
        QVERIFY(text.startsWith("Profile text\ncontactlist.profile.header-foreground"));
        QVERIFY(text.contains("#ffffff"));
        const auto background = tooltip({ 2, 9 });
        QVERIFY(background.startsWith("Profile background\ncontactlist.profile.header-background"));
        QVERIFY(background.contains("#407c5c"));
        QToolTip::hideText();
    }

    void independentSchemes()
    {
        ColorSchemeEditor                 editor(new QWidget, nullptr);
        const ColorSchemeEditor::Palettes initial { { "dark", { { "chat.text", Qt::white } } },
                                                    { "light", { { "chat.text", Qt::black } } } };
        editor.restore(initial, initial, "dark", { });
        auto *light = editor.findChild<QComboBox *>("systemLightScheme");
        auto *dark  = editor.findChild<QComboBox *>("systemDarkScheme");
        auto *edit  = editor.findChild<QPushButton *>("darkEdit");
        QCOMPARE(dark->count(), 6);
        QCOMPARE(light->count(), 6);
        QVERIFY(edit->isChecked());
        dark->setCurrentText("Twilight");
        QCOMPARE(editor.colors()["dark"]["chat.bubble-incoming"], QColor("#182533"));
        QCOMPARE(editor.colors()["dark"]["chat.bubble-outgoing"], QColor("#2b5278"));
        QCOMPARE(editor.colors()["light"], initial["light"]);
        light->setCurrentText("Lagoon");
        QVERIFY(!edit->isChecked());
        QSignalSpy changes(&editor, &ColorSchemeEditor::changed);
        edit->click();
        QCOMPARE(changes.count(), 0);
        QCOMPARE(editor.mode(), QString("auto"));
        QCOMPARE(dark->currentText(), QString("Twilight"));
        QCOMPARE(editor.colors()["light"]["chat.background"], QColor("#e5f1ef"));
        dark->setCurrentIndex(1);
        QCOMPARE(editor.colors()["dark"], initial["dark"]);
    }

    void editTargetKeepsIndependentDrafts()
    {
        auto *controls = new QWidget;
        ColorSchemeEditor editor(controls, nullptr);
        auto *check = new QCheckBox(controls);
        editor.bind("chat.text", QPalette::Text, check, new QToolButton(controls));
        const ColorSchemeEditor::Palettes initial { { "dark", { { "chat.text", Qt::white } } },
                                                    { "light", { { "chat.text", Qt::black } } } };
        editor.restore(initial, initial, "light", {});
        auto *light = editor.findChild<QComboBox *>("systemLightScheme");
        check->click();
        QCOMPARE(light->currentText(), QString("Custom"));
        light->setCurrentText("Lagoon");
        editor.findChild<QPushButton *>("darkEdit")->click();
        QVERIFY(check->isChecked());
        QCOMPARE(editor.colors()["dark"], initial["dark"]);
        light->setCurrentText("Custom");
        QVERIFY(!check->isChecked());
        QVERIFY(!editor.colors()["light"]["chat.text"].isValid());
        QCOMPARE(editor.colors()["dark"], initial["dark"]);
        QCOMPARE(editor.mode(), QString("auto"));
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
        auto *scheme = editor.findChild<QComboBox *>("systemDarkScheme");
        QCOMPARE(scheme->currentText(), QString("Night"));
        auto *light = editor.findChild<QComboBox *>("systemLightScheme");
        QCOMPARE(light->findText("Night"), -1);
        editor.findChild<QPushButton *>("lightEdit")->click();
        QVERIFY(!editor.findChild<QPushButton *>("deleteScheme")->isEnabled());
        editor.findChild<QPushButton *>("darkEdit")->click();
        QVERIFY(editor.findChild<QPushButton *>("deleteScheme")->isEnabled());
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
