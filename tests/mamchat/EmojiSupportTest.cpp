/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "anim.h"
#include "clienticonrules.h"
#include "defaulticonset.h"
#include "qiteanimation.h"
#include "tooltipicon.h"
#include <QBuffer>
#include <QImageReader>
#include <QPainter>
#include "widgets/EmojiSupport.h"
#include "widgets/emojiregistry.h"
#include "widgets/ReactionUsage.h"
#include "widgets/iconselect.h"
#include "widgets/psirichtext.h"
#include "iconset.h"
#include <QAbstractButton>
#include <QAbstractTextDocumentLayout>
#include <QAction>
#include <QLineEdit>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QFont>
#include <QKeyEvent>
#include <QTextBlock>
#include <QTextBoundaryFinder>
#include <QTextCharFormat>
#include <QTextEdit>
#include <QtTest/QtTest>

// Standalone composer with the same key routing as ChatEdit, so the UI
// behavior is exercised without requiring accounts or Psi application state.
class TestEmojiComposer : public QTextEdit {
public:
    void setEnabledSmileys(bool enabled) { conversion_.setEnabled(enabled); }
    bool sent = false;

protected:
    void keyPressEvent(QKeyEvent *event) override
    {
        if (event->key() == Qt::Key_Backspace && event->modifiers() == Qt::NoModifier
            && conversion_.restoreOnBackspace(this)) {
            event->accept();
            return;
        }
        conversion_.clear();
        if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
            sent = true;
            event->accept();
            return;
        }
        const bool typed = event->text().size() == 1 && !textCursor().hasSelection()
            && !(event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier));
        const int before = typed ? textCursor().position() : -1;
        QTextEdit::keyPressEvent(event);
        if (typed)
            conversion_.replaceTyped(this, before);
    }

private:
    EmojiSupport::ClassicSmileyConversion conversion_;
};

class EmojiSupportTest : public QObject {
    Q_OBJECT

private slots:
    void clientIconLookup()
    {
        const auto rules = ClientIconRules::parse(
            { "psi psi,psi-im", "psi-plus psi+,psi#fork,psi#plus", "both psi#fork#plus", "psi-ny psi#ny" },
            { "psi", "psi-plus", "both", "psi-ny" });
        QCOMPARE(ClientIconRules::match(rules, "psiplus.com"), QStringLiteral("psi-plus"));
        QCOMPARE(ClientIconRules::match(rules, "psi fork"), QStringLiteral("psi-plus"));
        QCOMPARE(ClientIconRules::match(rules, "psi plus fork"), QStringLiteral("both"));
        QCOMPARE(ClientIconRules::match(rules, "psi ny"), QStringLiteral("psi-ny"));
        QCOMPARE(ClientIconRules::match(rules, "psi.org"), QStringLiteral("psi"));
        QCOMPARE(ClientIconRules::match(rules, "psi-im plus"), QStringLiteral("psi"));
    }

    void bundledClientRules()
    {
        Iconset clients;
        QVERIFY(clients.load(QStringLiteral(":/iconsets/clients/default")));
        QSet<QString> names;
        auto it = clients.iterator();
        while (it.hasNext())
            names.insert(it.next()->name().section('/', 1, 1));

        QFile file(QFINDTESTDATA("../../client_icons.txt"));
        QVERIFY(file.open(QIODevice::ReadOnly | QIODevice::Text));
        const auto rules = ClientIconRules::parse(QString::fromUtf8(file.readAll()).split('\n'), names);
        QCOMPARE(ClientIconRules::match(rules, "stork im"), QStringLiteral("stork"));
        QCOMPARE(ClientIconRules::match(rules, "beagleim"), QStringLiteral("beagle"));
        QCOMPARE(ClientIconRules::match(rules, "siskin im"), QStringLiteral("siskin"));
        QCOMPARE(ClientIconRules::match(rules, "tigase.org/tigaseswiftx"), QStringLiteral("tigase"));
        QCOMPARE(ClientIconRules::match(rules, "converse"), QStringLiteral("converse"));
        QCOMPARE(ClientIconRules::match(rules, "conversejs.org"), QStringLiteral("converse"));
        QCOMPARE(ClientIconRules::match(rules, "conversations"), QStringLiteral("conversations"));
    }

    void bundledPsiLogos()
    {
        Iconset psi, plus, clients;
        QVERIFY(DefaultIconset::loadSystem(psi, QStringLiteral("psi")));
        QVERIFY(DefaultIconset::loadSystem(plus, QStringLiteral("psi+")));
        QVERIFY(clients.load(QStringLiteral(":/iconsets/clients/default")));
        for (const auto &name : { "clients/blabber", "clients/sawim", "clients/beagle", "clients/siskin", "clients/stork" }) {
            const auto *icon = clients.icon(name);
            QVERIFY2(icon && icon->isScalable(), name);
            QCOMPARE(icon->pixmap(QSize(32, 32)).size(), QSize(32, 32));
        }
        const auto *psiMark = clients.icon("clients/psi");
        const auto *plusMark = clients.icon("clients/psiplus");
        QVERIFY(psiMark && plusMark && psiMark->isScalable() && plusMark->isScalable());
        QVERIFY(psiMark->image() != plusMark->image());
        for (auto *system : { &psi, &plus }) {
            const auto *main = system->icon("psi/main");
            const auto *banner = system->icon("psi/logo");
            const auto *cleaner = system->icon("psi/psiplus_logo");
            QVERIFY(main && banner && cleaner);
            QCOMPARE(banner->image().size(), QSize(320, 80));
            QCOMPARE(cleaner->icon().pixmap(48, 48).toImage(), plusMark->icon().pixmap(48, 48).toImage());
            DefaultIconset::addLegacyLogoAliases(*system);
            for (int size : { 16, 32, 48, 64, 128 }) {
                const QSize dimensions(size, size);
                const auto *alias = system->icon(QStringLiteral("psi/logo_%1").arg(size));
                QVERIFY(alias && alias->isScalable());
                const auto expected = (system == &psi ? psiMark : plusMark)->image(dimensions);
                QCOMPARE(main->pixmap(dimensions).size(), dimensions);
                QCOMPARE(main->image(dimensions), expected);
                QCOMPARE(alias->image(dimensions), expected);
            }
        }
        QVERIFY(psi.icon("psi/logo")->image() != plus.icon("psi/logo")->image());
    }

    void bundledIcons()
    {
        for (const auto &kind : { QStringLiteral("system"), QStringLiteral("roster") }) {
            Iconset pack;
            const auto dir = QFINDTESTDATA("../../iconsets") + '/' + kind + "/default";
            QVERIFY2(pack.load(dir), qPrintable(dir));
            QVERIFY(pack.count() >= (kind == "system" ? 151 : 22));
            for (const auto *icon : pack) {
                const auto name = icon->name().toUtf8();
                if (icon->isAnimated()) {
                    QVERIFY2(!icon->frameImpix().isNull(), name.constData());
                    continue;
                }
                QVERIFY2(icon->isScalable(), name.constData());
                QVERIFY2(!icon->impix().isNull(), name.constData());
                QCOMPARE(icon->frameImpix().size(), icon->image().size());
                const auto rendered = icon->icon().pixmap(48, 48).toImage();
                QVERIFY2(!rendered.isNull(), name.constData());
                bool visible = false;
                for (int y = 0; y < rendered.height() && !visible; ++y)
                    for (int x = 0; x < rendered.width() && !visible; ++x)
                        visible = qAlpha(rendered.pixel(x, y)) > 0;
                QVERIFY2(visible, name.constData());
            }
        }
    }

    void sharedIconClock()
    {
        QImage strip(32, 16, QImage::Format_RGB32);
        strip.fill(Qt::green);
        QBuffer encoded;
        QVERIFY(encoded.open(QIODevice::WriteOnly));
        QVERIFY(strip.save(&encoded, "PNG"));
        auto &clock = ITEAnimationScheduler::instance();
        const int baseline = clock.subscriptionCount();
        {
            PsiIcon first;
            first.setAnim(Anim(encoded.data()));
            QVERIFY(first.isAnimated());
            PsiIcon &second = first; // Two views reference the same pack entry.
            QCOMPARE(clock.subscriptionCount(), baseline);
            first.activated(false);
            second.activated(false);
            QCOMPARE(clock.subscriptionCount(), baseline + 1);
            QSignalSpy frames(&second, &PsiIcon::pixmapChanged);
            first.stop();
            QCOMPARE(clock.subscriptionCount(), baseline + 1);
            QTRY_VERIFY(!frames.isEmpty());
            QVERIFY(!first.anim()->paused());
            second.stop();
            QCOMPARE(clock.subscriptionCount(), baseline);
            QCOMPARE(first.frameNumber(), 0);
            Anim independent(encoded.data());
            independent.unpause();
            independent.restart();
            QCOMPARE(clock.subscriptionCount(), baseline + 1);
        }
        QCOMPARE(clock.subscriptionCount(), baseline);
    }

    void lazyStripFrames()
    {
        QImage strip(64, 16, QImage::Format_RGB32);
        const QColor colors[] = { Qt::red, Qt::blue, Qt::green, Qt::yellow };
        for (int y = 0; y < strip.height(); ++y)
            for (int x = 0; x < strip.width(); ++x)
                strip.setPixelColor(x, y, colors[x / 16]);
        QBuffer encoded;
        QVERIFY(encoded.open(QIODevice::WriteOnly));
        QVERIFY(strip.save(&encoded, "PNG"));
        Anim original(encoded.data());
        QCOMPARE(original.numFrames(), 4);
        QCOMPARE(original.frameImage().size(), QSize(16, 16));
        const auto &last = original.frame(3);
        QCOMPARE(original.frame(1).image().pixelColor(0, 0), colors[1]);
        QCOMPARE(last.image().pixelColor(0, 0), colors[3]);
        QCOMPARE(original.frameNumber(), 0);
        Anim copy(original);
        copy.stripFirstFrame();
        QCOMPARE(copy.numFrames(), 3);
        QCOMPARE(copy.frameImage().pixelColor(0, 0), colors[1]);
        QCOMPARE(original.numFrames(), 4);
        QCOMPARE(original.frameImage().pixelColor(0, 0), colors[0]);
        copy.unpause();
        QTRY_COMPARE(copy.frameNumber(), 1);
        copy.pause();
        QCOMPARE(copy.frameImage().pixelColor(0, 0), colors[2]);
        copy.unpause();
        QTRY_COMPARE(copy.frameNumber(), 2);
        QCOMPARE(copy.frameImage().pixelColor(0, 0), colors[3]);
        copy.restart();
        QCOMPARE(copy.frameNumber(), 0);
        copy.stripFirstFrame();
        copy.stripFirstFrame();
        QCOMPARE(copy.numFrames(), 1);
        QVERIFY(copy.paused());
        QCOMPARE(copy.frameImage().pixelColor(0, 0), colors[3]);
    }

    void lazyGifPlayback()
    {
        if (!QImageReader::supportedImageFormats().contains("gif"))
            QSKIP("GIF plugin unavailable");
        // Same two-frame fixture as Qite's scheduler regression.
        Anim gif(QByteArray::fromBase64(
            "R0lGODlhEAAQAIEAAP8AAAAAAAAAAAAAACH/C05FVFNDQVBFMi4wAwEAAAAh+QQAHgAAACwAAAAAEAAQAAAIHQABCBxIsKDBgwgTKlzIsKHDhxAjSpxIsaLFgQEBACH5BAEeAAEALAAAAAAQABAAgQCAAAAAAAAAAAAAAAgdAAEIHEiwoMGDCBMqXMiwocOHECNKnEixosWBAQEAOw=="));
        QCOMPARE(gif.numFrames(), 2);
        QCOMPARE(gif.frameImage().pixelColor(0, 0), QColor(Qt::red));
        gif.unpause();
        QTRY_COMPARE(gif.frameNumber(), 1);
        gif.pause();
        QVERIFY(gif.frameImage().pixelColor(0, 0).green() > 0);
        QCOMPARE(gif.frame(0).image().pixelColor(0, 0), QColor(Qt::red));
        gif.unpause();
        QTRY_COMPARE(gif.frameNumber(), 0);
        QTRY_COMPARE(gif.frameNumber(), 1);
        gif.pause();
        gif.restart();
        QCOMPARE(gif.frameImage().pixelColor(0, 0), QColor(Qt::red));
        gif.stripFirstFrame();
        QCOMPARE(gif.numFrames(), 1);
        QVERIFY(gif.frameImage().pixelColor(0, 0).green() > 0);
    }

    void rankingCoolsAndAgesAndRoundTrips()
    {
        PsiEmoji::ReactionUsageModel usage(16);
        usage.seedIfEmpty(PsiEmoji::defaultReactionSeedNames());
        QCOMPARE(usage.size(), 3);
        usage.recordUse(QStringLiteral("new"));
        QCOMPARE(usage.topNames(1), QStringList { QStringLiteral("new") });
        for (int i = 0; i < 260; ++i)
            usage.recordUse(QStringLiteral("habit"));
        for (const auto &entry : usage.ranking())
            QVERIFY(entry.count < PsiEmoji::ReactionUsageModel::CountAgingThreshold);
        QCOMPARE(usage.topNames(1), QStringList { QStringLiteral("habit") });
        for (int i = 0; i < 25; ++i)
            usage.recordUse(QString::number(i));
        QCOMPARE(usage.size(), 16);
        const auto serialized = PsiEmoji::serializeReactionUsage(usage.ranking());
        PsiEmoji::ReactionUsageModel restored(16);
        restored.restore(PsiEmoji::deserializeReactionUsage(serialized));
        QCOMPARE(restored.topNames(), usage.topNames());
        QCOMPARE(PsiEmoji::serializeReactionUsage(restored.ranking()), serialized);
    }

    void sharedPickerRoutesSelectionAndReplacesPack()
    {
        IconSelectPopup picker;
        const auto emoji = QString::fromUtf8("👍");
        const auto pack = [&emoji](const QColor &color) {
            QPixmap pixmap(24, 24);
            pixmap.fill(color);
            PsiIcon icon;
            icon.setName(QStringLiteral("thumb"));
            icon.setText({ PsiIcon::IconText(QString(), emoji) });
            icon.setImpix(Impix(pixmap));
            Iconset result;
            result.setIcon(icon.name(), icon);
            return result;
        };
        picker.setIconset(pack(Qt::red));
        picker.restoreRanking({}, { emoji });
        QCOMPARE(picker.rankedReactions(), QStringList { emoji });
        QCOMPARE(picker.reactionPixmap(emoji, QSize(16, 16)).toImage().pixelColor(0, 0), QColor(Qt::red));
        picker.setIconset(pack(Qt::blue));
        QCOMPARE(picker.reactionPixmap(emoji, QSize(16, 16)).toImage().pixelColor(0, 0), QColor(Qt::blue));
        QSignalSpy selected(&picker, &IconSelectPopup::emoticonSelected);
        QSignalSpy composer(&picker, &IconSelectPopup::textSelected);
        QObject target;
        QString reaction;
        picker.popupForReaction(QPoint(50, 50), &target, [&reaction](const QString &value) { reaction = value; });
        QTRY_VERIFY(picker.isVisible());
        auto *ranked = picker.findChild<QWidget *>(QStringLiteral("recentSelect"));
        QVERIFY(ranked);
        QVERIFY(ranked->findChildren<QAbstractButton *>().isEmpty());
        QTest::mouseClick(ranked, Qt::LeftButton, Qt::NoModifier, QPoint(5, 5));
        QCOMPARE(reaction, emoji);
        QCOMPARE(composer.size(), 0);
        QCOMPARE(selected.size(), 0);
        QVERIFY(!picker.isVisible());
        picker.popup(QPoint(50, 50));
        QTRY_VERIFY(picker.isVisible());
        QTest::keyClick(ranked, Qt::Key_Return);
        QCOMPARE(composer.size(), 1);
        QCOMPARE(selected.size(), 1);
        QCOMPARE(selected.first().at(0).toString(), emoji);
        QCOMPARE(selected.first().at(1).toString(), QStringLiteral("thumb"));
        QCOMPARE(composer.first().first().toString(), emoji);

        // Dismissal cannot leave a stale reaction destination on the next use.
        reaction.clear();
        picker.popupForReaction(QPoint(50, 50), &target, [&reaction](const QString &value) { reaction = value; });
        picker.close();
        picker.popup(QPoint(50, 50));
        QTRY_VERIFY(picker.isVisible());
        QTest::mouseClick(ranked, Qt::LeftButton, Qt::NoModifier, QPoint(5, 5));
        QCOMPARE(composer.size(), 2);
        QVERIFY(reaction.isEmpty());
    }

    void keyboardPickerStartsOnFirstIcon()
    {
        Iconset pack;
        QPixmap pixmap(24, 24);
        pixmap.fill(Qt::green);
        for (const auto &name : { QStringLiteral("first"), QStringLiteral("second") }) {
            PsiIcon icon;
            icon.setName(name);
            icon.setText({ PsiIcon::IconText(QString(), name) });
            icon.setImpix(Impix(pixmap));
            pack.setIcon(name, icon);
        }
        QTextEdit editor;
        editor.show();
        IconSelectPopup picker;
        picker.setEmojiSortingEnabled(false);
        picker.setIconset(pack);
        auto *search = picker.findChild<QLineEdit *>();
        QVERIFY(search);
        search->setText(QStringLiteral("missing"));
        QSignalSpy selected(&picker, &IconSelectPopup::emoticonSelected);
        QAction action(&editor);
        action.setMenu(&picker);
        action.setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+M")));
        editor.addAction(&action);
        connect(&action, &QAction::triggered, &picker, [&] { picker.popupForKeyboard(&editor); });
        QTRY_VERIFY(editor.isActiveWindow());
        QTest::keyClick(&editor, Qt::Key_M, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_VERIFY(picker.isVisible());
        QVERIFY(search->text().isEmpty());
        QTest::keyClick(search, Qt::Key_Right);
        QTest::keyClick(search, Qt::Key_Return);
        QCOMPARE(selected.size(), 1);
        QCOMPARE(selected.takeFirst().first().toString(), QStringLiteral("second"));
        picker.popupForKeyboard(&editor);
        QTest::keyClick(search, Qt::Key_Return);
        QCOMPARE(selected.size(), 1);
        QCOMPARE(selected.takeFirst().first().toString(), QStringLiteral("first"));
    }

    void paintedGridFiltersPackWithoutChildButtons()
    {
        Iconset pack;
        QPixmap pixmap(24, 24);
        pixmap.fill(Qt::green);
        for (int i = 0; i < 2000; ++i) {
            PsiIcon icon;
            icon.setName(QStringLiteral("test%1").arg(i));
            icon.setText({ PsiIcon::IconText(QString(), QStringLiteral(":face%1:").arg(i)) });
            icon.setImpix(Impix(pixmap));
            pack.setIcon(icon.name(), icon);
        }
        IconSelectPopup picker;
        picker.setIconset(pack);
        picker.popup(QPoint(50, 50));
        QTRY_VERIFY(picker.isVisible());
        auto *grid = picker.findChild<QWidget *>(QStringLiteral("emotsSelect"));
        auto *search = picker.findChild<QLineEdit *>();
        QVERIFY(grid && search);
        QVERIFY(grid->findChildren<QWidget *>().isEmpty());
        const int height = grid->sizeHint().height();
        QSignalSpy composer(&picker, &IconSelectPopup::textSelected);
        search->setText(QStringLiteral("missing"));
        QTest::mouseClick(grid, Qt::LeftButton, Qt::NoModifier, QPoint(5, 5));
        QCOMPARE(composer.size(), 0);
        search->setText(QStringLiteral("FACE1999:"));
        QVERIFY(grid->sizeHint().height() < height);
        QVERIFY(grid->findChildren<QWidget *>().isEmpty());
        QTest::keyClick(search, Qt::Key_Return);
        QCOMPARE(composer.size(), 1);
        QCOMPARE(composer.first().first().toString(), QStringLiteral(":face1999:"));
    }

    void messageEmojiSizes()
    {
        const auto icon = [](const QString &text) {
            return QStringLiteral(R"(<icon text="%1" type="smiley">)").arg(text);
        };
        const auto tree = QStringLiteral("🎄");
        const auto developer = QStringLiteral("👩🏽‍💻");
        const auto verify = [&](const QString &html, const QString &emoji, qreal scale) {
            QTextDocument doc;
            PsiRichText::setText(&doc, html);
            QFont font;
            for (int pixels : { 10, 20, 20 }) {
                font.setPixelSize(pixels);
                PsiRichText::applyBaseFont(&doc, font);
                const auto match = doc.find(emoji);
                QVERIFY(!match.isNull());
                QCOMPARE(match.charFormat().font().pixelSize(), qRound(pixels * scale));
            }
        };
        verify(icon(tree), tree, 3);
        verify(icon(developer), developer, 3);
        verify(icon(QStringLiteral("🇧🇾")), QStringLiteral("🇧🇾"), 3);
        verify(icon(tree + tree), tree, 2);
        verify(icon(tree) + QStringLiteral(" &nbsp;<br>") + icon(developer), developer, 2);
        verify(icon(tree + tree + tree), tree, 2);
        verify(icon(tree + tree) + QStringLiteral("!"), tree, 1.3);
        verify(QStringLiteral("hello ") + icon(tree), tree, 1.3);
    }

    void tooltipEmoji()
    {
        const QFontMetrics metrics(QFont(EmojiSupport::platformFamily()));
        for (const auto &kind : { QStringLiteral("moods"), QStringLiteral("activities"),
                                  QStringLiteral("affiliations") }) {
            Iconset pack;
            QVERIFY(pack.load(QStringLiteral(":/iconsets/%1/default").arg(kind)));
            pack.addToFactory();
            QVERIFY(pack.count() > 0);
            for (const auto *icon : pack) {
                const auto emoji = icon->defaultText();
                QVERIFY2(EmojiRegistry::instance().isEmoji(emoji), qPrintable(icon->name()));
                QVERIFY(!icon->impix().isNull());
                QTextDocument doc;
                PsiRichText::install(&doc);
                PsiRichText::setText(&doc, TooltipIcon::tag(icon->name()));
                if (metrics.inFontUcs4(emoji.toUcs4().first()))
                    QCOMPARE(doc.toPlainText(), emoji);
                else
                    QCOMPARE(doc.toPlainText(), QString(QChar::ObjectReplacementCharacter));
            }
            pack.removeFromFactory();
        }
    }

    void inlineIconsFollowDocumentFont()
    {
        Iconset pack;
        QVERIFY(DefaultIconset::loadSystem(pack, QStringLiteral("psi")));
        PsiIcon wide;
        wide.setName(QStringLiteral("test/wide-svg"));
        const QByteArray svg = "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 240 120'>"
                               "<rect width='240' height='120'/></svg>";
        QVERIFY(wide.loadFromData(QStringLiteral("image/svg+xml"), svg, false, true));
        wide.setText({ PsiIcon::IconText(QString(), QString::fromUtf8("\xf0\x9f\x98\xb4")) });
        pack.setIcon(wide.name(), wide);
        QPixmap avatar(96, 96);
        avatar.fill(Qt::red);
        PsiIcon photo;
        photo.setName(QStringLiteral("avatars/test"));
        photo.setImpix(Impix(avatar));
        pack.setIcon(photo.name(), photo);
        PsiIcon small;
        small.setName(QStringLiteral("test/tooltip-png"));
        small.setImpix(Impix(avatar.scaled(8, 8)));
        small.setText({ PsiIcon::IconText(QString(), QStringLiteral("ordinary alias")) });
        pack.setIcon(small.name(), small);
        pack.addToFactory();

        QCOMPARE(TooltipIcon::tag(wide.name()), QStringLiteral(R"(<icon name="test/wide-svg">)"));
        QCOMPARE(TooltipIcon::tag(small.name()), QStringLiteral(R"(<icon name="test/tooltip-png">)"));

        const auto check = [](const QString &tag, int pixels, const QSizeF &expected,
                              QTextCharFormat::VerticalAlignment alignment = QTextCharFormat::AlignBottom) {
            QTextDocument doc;
            QFont font;
            font.setPixelSize(pixels);
            doc.setDefaultFont(font);
            PsiRichText::install(&doc);
            const auto html = QStringLiteral(R"(<qt><table><tr><td><icon %1> Last Status</td></tr></table></qt>)");
            PsiRichText::setText(&doc, html.arg(tag));
            const auto format = doc.find(QString(QChar::ObjectReplacementCharacter)).charFormat();
            auto *handler = doc.documentLayout()->handlerForObject(format.objectType());
            QVERIFY(handler);
            QCOMPARE(handler->intrinsicSize(&doc, 0, format), expected);
            QCOMPARE(format.verticalAlignment(), alignment);
        };
        // The same tooltip markup must work for every icon pack and font size.
        const auto *info = pack.icon(QStringLiteral("psi/info"));
        QVERIFY(info);
        const QSizeF infoSize = info->size();
        for (int pixels : { 12, 13, 24 }) {
            const int side = qRound(pixels * EmojiSupport::InlineScale);
            check(QStringLiteral(R"(name="psi/info")"), pixels, infoSize.scaled(side, side, Qt::KeepAspectRatio));
            check(QStringLiteral(R"(name="psi/xmpp")"), pixels, QSizeF(side, side));
            check(QStringLiteral(R"(name="test/wide-svg")"), pixels, QSizeF(side, side / 2.0));
            check(QStringLiteral(R"(name="test/tooltip-png")"), pixels, QSizeF(8, 8));
        }
        check(QStringLiteral(R"(name="psi/xmpp" valign="middle")"), 13, QSizeF(17, 17), QTextCharFormat::AlignMiddle);
        check(QStringLiteral(R"(name="test/wide-svg" height="32")"), 12, QSizeF(64, 32), QTextCharFormat::AlignNormal);
        check(QStringLiteral(R"(name="avatars/test" max-width="64")"), 12, QSizeF(64, 64), QTextCharFormat::AlignNormal);
        pack.removeFromFactory();
    }

    void tooltipIconColumn()
    {
        // Exercise the graphic fallback even on hosts with an emoji font.
        Iconset pack;
        PsiIcon badge;
        badge.setName(QStringLiteral("test/affiliation"));
        QPixmap pixmap(16, 16);
        pixmap.fill(Qt::green);
        badge.setImpix(Impix(pixmap));
        pack.setIcon(badge.name(), badge);
        pack.addToFactory();

        QTextDocument doc;
        QFont font;
        font.setPixelSize(12);
        doc.setDefaultFont(font);
        doc.setDocumentMargin(0);
        PsiRichText::install(&doc);
        const auto details = QStringLiteral("<div style='white-space:pre'>Role: participant</div>"
                                            "<div style='white-space:pre'>Affiliation: registered member of a room "
                                            "with a long localized name</div>");
        const auto html = QStringLiteral("<qt><table cellspacing='3'><tr><td><div>Client</div>"
                                         "<div style='white-space:normal'>%1</div></td></tr></table></qt>");
        PsiRichText::setText(&doc, html.arg(TooltipIcon::detailTable(badge.name(), details)));
        doc.adjustSize();
        PsiRichText::ensureTextLayouted(&doc, int(doc.idealWidth()) + 2);
        const auto icon = doc.find(QString(QChar::ObjectReplacementCharacter));
        const auto role = doc.find(QStringLiteral("Role:"));
        QVERIFY(!icon.isNull() && !role.isNull());
        const auto iconRect = doc.documentLayout()->blockBoundingRect(icon.block());
        const auto roleRect = doc.documentLayout()->blockBoundingRect(role.block());
        QVERIFY(roleRect.left() >= iconRect.left() + pixmap.width());
        pack.removeFromFactory();
    }

    void tooltipStatusOverride()
    {
        Iconset roster;
        QVERIFY(roster.load(QStringLiteral(":/iconsets/roster/default")));
        roster.addToFactory();
        const auto *online = roster.icon(QStringLiteral("status/online"));
        QVERIFY(online);
        QFont font;
        font.setPixelSize(13);
        QCOMPARE(TooltipIcon::statusTag(*online, font), QStringLiteral(R"(<icon name="status/online">)"));

        PsiIcon custom;
        custom.setName(online->name());
        QPixmap frame(64, 64);
        frame.fill(Qt::red);
        custom.setImpix(Impix(frame));
        QTextDocument doc;
        doc.setDefaultFont(font);
        PsiRichText::install(&doc);
        PsiRichText::setText(&doc, TooltipIcon::statusTag(custom, font) + QStringLiteral(" Desktop"));
        const auto format = doc.find(QString(QChar::ObjectReplacementCharacter)).charFormat().toImageFormat();
        QVERIFY(format.isValid());
        QCOMPARE(format.verticalAlignment(), QTextCharFormat::AlignBottom);
        const auto image = doc.resource(QTextDocument::ImageResource, QUrl(format.name())).value<QImage>();
        QCOMPARE(image.size(), QSize(17, 17));
        QCOMPARE(image.pixelColor(0, 0), QColor(Qt::red));
        roster.removeFromFactory();
    }

    void messageGraphicsRespectSourceResolution()
    {
        Iconset pack;
        const auto addRaster = [&](const QString &name, QSize size, bool scalable) {
            QImage image(size, QImage::Format_RGB32);
            image.fill(Qt::red);
            QBuffer buffer;
            QVERIFY(buffer.open(QIODevice::WriteOnly));
            QVERIFY(image.save(&buffer, "PNG"));
            PsiIcon icon;
            icon.setName(name);
            QVERIFY(icon.loadFromData(QStringLiteral("image/png"), buffer.data(), false, scalable));
            QVERIFY(!icon.isVector());
            pack.setIcon(name, icon);
        };
        addRaster(QStringLiteral("test/small"), QSize(16, 16), false);
        addRaster(QStringLiteral("test/wide"), QSize(128, 64), false);
        addRaster(QStringLiteral("test/scalable-png"), QSize(24, 24), true);
        PsiIcon svg;
        svg.setName(QStringLiteral("test/vector"));
        QVERIFY(svg.loadFromData(QStringLiteral("image/svg+xml"),
                                 R"(<svg xmlns="http://www.w3.org/2000/svg" width="16" height="16"><rect width="16" height="16"/></svg>)",
                                 false, true));
        QVERIFY(svg.isVector());
        pack.setIcon(svg.name(), svg);
        pack.addToFactory();

        const auto check = [](const QString &name, qreal dpr, const QSizeF &expected, const QString &suffix = {}) {
            QImage target(256, 256, QImage::Format_ARGB32_Premultiplied);
            target.setDevicePixelRatio(dpr);
            target.fill(Qt::transparent);
            QTextDocument doc;
            doc.documentLayout()->setPaintDevice(&target);
            PsiRichText::install(&doc);
            PsiRichText::setText(&doc, QStringLiteral(R"(<icon name="test/%1" text=":x:" type="smiley">)").arg(name)
                                     + suffix);
            QFont font;
            font.setPixelSize(16);
            PsiRichText::applyBaseFont(&doc, font);
            const auto format = doc.find(QString(QChar::ObjectReplacementCharacter)).charFormat();
            auto *handler = doc.documentLayout()->handlerForObject(format.objectType());
            QVERIFY(handler);
            const auto size = handler->intrinsicSize(&doc, 0, format);
            QCOMPARE(size, expected);
            QPainter painter(&target);
            handler->drawObject(&painter, QRectF(QPointF(), size), &doc, 0, format);
            painter.end();
            QVERIFY(target.pixelColor(qRound(size.width() * dpr) - 1, qRound(size.height() * dpr) - 1).alpha());
            QCOMPARE(target.pixelColor(qRound(size.width() * dpr), 0).alpha(), 0);
        };
        check(QStringLiteral("small"), 1, { 16, 16 });
        check(QStringLiteral("small"), 2, { 8, 8 });
        check(QStringLiteral("scalable-png"), 1.5, { 16, 16 });
        check(QStringLiteral("wide"), 1, { 96, 48 });
        check(QStringLiteral("wide"), 2, { 64, 32 });
        check(QStringLiteral("vector"), 2, { 48, 48 });
        check(QStringLiteral("vector"), 1, { 32, 32 }, QStringLiteral(R"(<icon text="🎄" type="smiley">)"));
        check(QStringLiteral("vector"), 1, { 21, 21 }, QStringLiteral(" hi"));
    }

    void inlineSmileysPreserveTextAndSharePlayback()
    {
        QImage strip(40, 20, QImage::Format_RGB32);
        strip.fill(Qt::red);
        for (int y = 0; y < 20; ++y)
            for (int x = 20; x < 40; ++x)
                strip.setPixelColor(x, y, Qt::blue);
        QBuffer buffer;
        QVERIFY(buffer.open(QIODevice::WriteOnly));
        QVERIFY(strip.save(&buffer, "PNG"));
        PsiIcon icon;
        icon.setName(QStringLiteral("test/wave"));
        icon.setAnim(Anim(buffer.data()));
        Iconset pack;
        pack.setIcon(icon.name(), icon);
        pack.addToFactory();
        const auto *shared = IconsetFactory::iconPtr(icon.name());
        QVERIFY(shared && shared->anim());
        QTextEdit message, composer;
        PsiRichText::installAnimatedIcons(&message);
        PsiRichText::installAnimatedIcons(&composer);
        const auto wave = QStringLiteral(R"(<icon name="test/wave" text=":wave:" min-height="1.25em" max-height="1.7em" type="smiley">)");
        const auto checkSize = [&](const QString &html, int pixels, int height) {
            auto *doc = message.document();
            PsiRichText::setText(doc, html);
            QFont font;
            font.setPixelSize(pixels);
            PsiRichText::applyBaseFont(doc, font);
            const auto format = doc->find(QString(QChar::ObjectReplacementCharacter)).charFormat();
            auto *handler = doc->documentLayout()->handlerForObject(format.objectType());
            QVERIFY(handler);
            QCOMPARE(handler->intrinsicSize(doc, 0, format).height(), qMin(qreal(height), 20 / message.devicePixelRatioF()));
        };
        checkSize(wave + QStringLiteral(" hi"), 10, 13);
        checkSize(wave + QStringLiteral(R"(<icon text="🎄" type="smiley">)"), 20, 40);
        checkSize(wave, 20, 60);
        QCOMPARE(PsiRichText::convertToPlainText(message.document()), QStringLiteral(":wave:"));
        composer.setAcceptRichText(false);
        composer.setPlainText(QStringLiteral("hi"));
        composer.moveCursor(QTextCursor::End);
        PsiRichText::addEmoticon(&composer, QStringLiteral(":wave:"), icon.name());
        QCOMPARE(composer.toPlainText().count(QChar::ObjectReplacementCharacter), 1);
        QCOMPARE(PsiRichText::convertToPlainText(composer.document()), QStringLiteral("hi :wave: "));
        QScopedPointer<QTextDocument> copy(composer.document()->clone());
        PsiRichText::restoreIconText(copy.data());
        QCOMPARE(copy->toPlainText(), QStringLiteral("hi :wave: "));
        QVERIFY(copy->toHtml().contains(QStringLiteral(":wave:")));
        composer.undo();
        QCOMPARE(composer.toPlainText(), QStringLiteral("hi"));
        composer.redo();
        QVERIFY(shared->anim()->paused());
        message.show();
        composer.show();
        QTRY_VERIFY(!shared->anim()->paused());
        auto hasBlue = [](QTextEdit &view) {
            const auto image = view.viewport()->grab().toImage();
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x)
                    if (image.pixelColor(x, y) == QColor(Qt::blue))
                        return true;
            return false;
        };
        QTRY_VERIFY(hasBlue(message) && hasBlue(composer));
        message.hide();
        QVERIFY(!shared->anim()->paused());
        composer.clear();
        QTRY_VERIFY(shared->anim()->paused());
        // Moving an icon outside a still-visible editor must also release it.
        composer.resize(180, 80);
        PsiRichText::addEmoticon(&composer, QStringLiteral(":wave:"), icon.name());
        composer.insertPlainText(QString(40, QLatin1Char('\n')));
        composer.moveCursor(QTextCursor::Start);
        QTRY_VERIFY(!shared->anim()->paused());
        composer.moveCursor(QTextCursor::End);
        QTRY_VERIFY(shared->anim()->paused());
        composer.moveCursor(QTextCursor::Start);
        QTRY_VERIFY(!shared->anim()->paused());
        composer.hide();
        QVERIFY(shared->anim()->paused());
        composer.clear();
        PsiRichText::addEmoticon(&composer, QString::fromUtf8("👍"));
        QCOMPARE(composer.toPlainText(), QString::fromUtf8("👍 "));
        pack.removeFromFactory();
    }

    void visibleCopiesAnimateTogetherWithoutHover()
    {
        // Anim accepts a horizontal strip of square frames.
        QImage strip(48, 24, QImage::Format_RGB32);
        strip.fill(Qt::red);
        for (int y = 0; y < 24; ++y)
            for (int x = 24; x < 48; ++x)
                strip.setPixelColor(x, y, Qt::blue);
        QBuffer buffer;
        QVERIFY(buffer.open(QIODevice::WriteOnly));
        QVERIFY(strip.save(&buffer, "PNG"));
        PsiIcon icon;
        const auto code = QString::fromUtf8("👍");
        icon.setName(QStringLiteral("thumb"));
        icon.setText({ PsiIcon::IconText(QString(), code) });
        icon.setAnim(Anim(buffer.data()));
        QVERIFY(icon.isAnimated());
        Iconset pack;
        pack.setIcon(icon.name(), icon);
        const auto *shared = pack.icon(icon.name());
        QVERIFY(shared && shared->anim());
        IconSelectPopup picker;
        picker.setIconset(pack);
        picker.restoreRanking({}, { code });
        picker.popup(QPoint(50, 50));
        QTRY_VERIFY(picker.isVisible());
        auto *grid = picker.findChild<QWidget *>(QStringLiteral("emotsSelect"));
        auto *recent = picker.findChild<QWidget *>(QStringLiteral("recentSelect"));
        auto *search = picker.findChild<QLineEdit *>();
        QVERIFY(grid && recent && search);
        QVERIFY(!shared->anim()->paused());
        QTRY_COMPARE(shared->frameNumber(), 1);
        QCOMPARE(grid->grab().toImage().pixelColor(8, 8), QColor(Qt::blue));
        QCOMPARE(recent->grab().toImage().pixelColor(8, 8), QColor(Qt::blue));
        search->setText(QStringLiteral("absent"));
        // The same icon remains visible in the ranked section.
        QVERIFY(!shared->anim()->paused());
        picker.close();
        QVERIFY(shared->anim()->paused());
        QCOMPARE(shared->frameNumber(), 0);
    }

    void animateVisibleRowsAndKeepGridOutOfFramePaints()
    {
        QImage strip(48, 24, QImage::Format_RGB32);
        strip.fill(Qt::cyan);
        QBuffer buffer;
        QVERIFY(buffer.open(QIODevice::WriteOnly));
        QVERIFY(strip.save(&buffer, "PNG"));
        Iconset pack;
        for (int i = 0; i < 256; ++i) {
            PsiIcon icon;
            icon.setName(QStringLiteral("animated%1").arg(i));
            icon.setAnim(Anim(buffer.data()));
            pack.setIcon(icon.name(), icon);
        }
        IconSelectPopup picker;
        picker.setIconset(pack);
        picker.popup(QPoint(50, 50));
        QTRY_VERIFY(picker.isVisible());
        auto *grid = picker.findChild<QWidget *>(QStringLiteral("emotsSelect"));
        QVERIFY(grid);
        auto *layer = grid->findChild<QWidget *>(QStringLiteral("emojiAnimationLayer"));
        QVERIFY(layer && layer->isVisible());
        QVERIFY(layer->testAttribute(Qt::WA_OpaquePaintEvent));
        QVERIFY(layer->testAttribute(Qt::WA_TransparentForMouseEvents));
        QCOMPARE(grid->findChildren<QWidget *>().size(), 1);
        const auto running = [&] {
            QSet<const PsiIcon *> result;
            for (const auto *icon : picker.iconset())
                if (icon->anim() && !icon->anim()->paused())
                    result.insert(icon);
            return result;
        };
        auto *area = picker.findChild<QScrollArea *>();
        auto *search = picker.findChild<QLineEdit *>();
        QVERIFY(area && search);
        auto *bar = area->verticalScrollBar();
        QTRY_VERIFY(bar->maximum() > 0);
        const auto initial = running();
        QVERIFY(initial.size() > 1 && initial.size() < pack.count());
        struct Counter final : QObject {
            int paints = 0;
            bool eventFilter(QObject *, QEvent *e) override
            {
                if (e->type() == QEvent::Paint)
                    ++paints;
                return false;
            }
        } gridCounter, layerCounter;
        grid->installEventFilter(&gridCounter);
        layer->installEventFilter(&layerCounter);
        QTRY_VERIFY(layerCounter.paints >= 2);
        gridCounter.paints = layerCounter.paints = 0;
        QTRY_VERIFY(layerCounter.paints >= 3);
        QCOMPARE(gridCounter.paints, 0);
        QTest::keyClick(grid, Qt::Key_Right);
        QVERIFY(running() == initial);
        bar->setValue(bar->maximum());
        const auto bottom = running();
        QVERIFY(bottom.size() > 1 && bottom.size() < pack.count());
        QVERIFY(!(initial - bottom).isEmpty());
        QVERIFY(!(bottom - initial).isEmpty());
        bar->setValue(0);
        QVERIFY(running() == initial);
        search->setText(QStringLiteral("animated255"));
        QCOMPARE(running().size(), 1);
        search->setText(QStringLiteral("not-in-pack"));
        QVERIFY(running().isEmpty());
        search->clear();
        QTRY_VERIFY(running() == initial);
        QCOMPARE(grid->findChildren<QWidget *>().size(), 1);
        picker.close();
        QVERIFY(running().isEmpty());
    }

    void iconMatchesRespectGraphemeBoundaries()
    {
        const QString handshake = QStringLiteral("🫱🏾‍🫲🏿");
        const QString text      = handshake + QStringLiteral(" 🫱 :)");
        QTextBoundaryFinder graphemes(QTextBoundaryFinder::Grapheme, text);
        auto find = [&](const QString &alias) {
            return EmojiSupport::nextIconMatch(QRegularExpression(QRegularExpression::escape(alias)), graphemes, 0);
        };
        QCOMPARE(find(handshake).capturedStart(), 0);
        QCOMPARE(find(QStringLiteral("🫱")).capturedStart(), handshake.size() + 1);
        QVERIFY(!find(QStringLiteral("🫲🏿")).hasMatch());
        QVERIFY(!find(QStringLiteral("🏾")).hasMatch());
        QCOMPARE(find(QStringLiteral(":)")).capturedStart(), text.size() - 2);
        QVERIFY(!find(QString()).hasMatch());
        QCOMPARE(EmojiRegistry::instance().findEmoji(text).first.toString(), handshake);
    }

    void classicSmileysConvertOnlyCompleteTokens()
    {
        const auto smile = EmojiSupport::completedClassicSmiley(QStringView(QStringLiteral("hello :-)")));
        QCOMPARE(smile.first, 3);
        QCOMPARE(smile.second, QString::fromUtf8("🙂"));

        const auto heart = EmojiSupport::completedClassicSmiley(QStringView(QStringLiteral("<3")));
        QCOMPARE(heart.first, 2);
        QCOMPARE(heart.second, QString::fromUtf8("❤️"));

        const auto wink = EmojiSupport::completedClassicSmiley(QStringView(QStringLiteral("ok\t;-)")));
        QCOMPARE(wink.first, 3);
        QCOMPARE(wink.second, QString::fromUtf8("😉"));

        for (const auto &input : { QStringLiteral("http://example.org/:)"),
                                   QStringLiteral("prefix:-)"), QStringLiteral("a:("),
                                   QStringLiteral("just text"), QStringLiteral(":-"),
                                   QStringLiteral(":-)suffix") }) {
            const auto result = EmojiSupport::completedClassicSmiley(QStringView(input));
            QCOMPARE(result.first, 0);
            QVERIFY(result.second.isEmpty());
        }
    }

    void disablingSmileysKeepsAliasesAndClearsUndo()
    {
        TestEmojiComposer editor;
        editor.setEnabledSmileys(false);
        QTest::keyClicks(&editor, ":) :-)");
        QCOMPARE(editor.toPlainText(), QStringLiteral(":) :-)"));
        editor.setEnabledSmileys(true);
        QTest::keyClicks(&editor, " :)");
        QCOMPARE(editor.toPlainText(), QString::fromUtf8(":) :-) 🙂"));
        editor.setEnabledSmileys(false);
        QTest::keyClick(&editor, Qt::Key_Backspace);
        QCOMPARE(editor.toPlainText(), QStringLiteral(":) :-) "));
    }

    void convertsImmediatelyBeforeEnterOrPunctuation()
    {
        TestEmojiComposer editor;
        editor.show();
        editor.setFocus();
        QTest::keyClicks(&editor, "Hi :-)");
        QCOMPARE(editor.toPlainText(), QString::fromUtf8("Hi 🙂"));
        QTest::keyClick(&editor, Qt::Key_Return);
        QVERIFY(editor.sent);
        QCOMPARE(editor.toPlainText(), QString::fromUtf8("Hi 🙂"));

        editor.clear();
        QTest::keyClicks(&editor, "Sentence ;-).");
        QCOMPARE(editor.toPlainText(), QString::fromUtf8("Sentence 😉."));

        editor.clear();
        QTest::keyClicks(&editor, "<3!");
        QCOMPARE(editor.toPlainText(), QString::fromUtf8("❤️!"));
    }

    void backspaceRestoresTheAliasWithoutReconversion()
    {
        TestEmojiComposer editor;
        editor.show();
        editor.setFocus();
        QTest::keyClicks(&editor, ":-)");
        QCOMPARE(editor.toPlainText(), QString::fromUtf8("🙂"));
        QTest::keyClick(&editor, Qt::Key_Backspace);
        QCOMPARE(editor.toPlainText(), QStringLiteral(":-)"));
        QTest::keyClicks(&editor, ".");
        QCOMPARE(editor.toPlainText(), QStringLiteral(":-)."));
        QTest::keyClick(&editor, Qt::Key_Backspace);
        QCOMPARE(editor.toPlainText(), QStringLiteral(":-)"));
        QTest::keyClick(&editor, Qt::Key_Backspace);
        QCOMPARE(editor.toPlainText(), QStringLiteral(":-"));

        editor.clear();
        QTest::keyClicks(&editor, ":-)");
        QTest::keyClicks(&editor, "!");
        QTest::keyClick(&editor, Qt::Key_Backspace);
        QCOMPARE(editor.toPlainText(), QString::fromUtf8("🙂"));
        QTest::keyClick(&editor, Qt::Key_Backspace);
        QVERIFY(editor.toPlainText().isEmpty());
    }

    void convertsOnlyUserTypedCompleteTokens()
    {
        TestEmojiComposer editor;
        editor.show();
        editor.setFocus();
        QTest::keyClicks(&editor, "prefix:-)");
        QCOMPARE(editor.toPlainText(), QStringLiteral("prefix:-)"));
        editor.clear();
        editor.insertPlainText(QStringLiteral(":-)"));
        QCOMPARE(editor.toPlainText(), QStringLiteral(":-)"));
        QTest::keyClicks(&editor, " rest");
        QCOMPARE(editor.toPlainText(), QStringLiteral(":-) rest"));

        editor.clear();
        QTest::keyClicks(&editor, ":)");
        QCOMPARE(editor.toPlainText(), QString::fromUtf8("🙂"));
#ifdef Q_OS_MACOS
        QTest::keyClick(&editor, Qt::Key_Z, Qt::MetaModifier);
#else
        QTest::keyClick(&editor, Qt::Key_Z, Qt::ControlModifier);
#endif
        QCOMPARE(editor.toPlainText(), QStringLiteral(":)"));
    }

    void descriptionsUseUnicodeNames()
    {
        QCOMPARE(EmojiSupport::description(QString::fromUtf8("👍")), QStringLiteral("thumbs up"));
        QCOMPARE(EmojiSupport::description(QString::fromUtf8("🔥")), QStringLiteral("fire"));
        QCOMPARE(EmojiSupport::description(QString::fromUtf8("❤️")), QStringLiteral("red heart"));
        QCOMPARE(EmojiSupport::description(QStringLiteral("¤")), QStringLiteral("U+A4"));
    }

    void composerEmojiSizeIsOnePointThreeTimesBase()
    {
        QFont points(QStringLiteral("Sans Serif"));
        points.setPointSizeF(10.0);
        const auto fmt = EmojiSupport::editorFormat(points);
        QCOMPARE(fmt.fontPointSize(), qreal(13.0));
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
        QVERIFY(fmt.fontFamilies().toStringList().isEmpty());
#endif
        QFont pixels(QStringLiteral("Sans Serif"));
        pixels.setPixelSize(20);
        const auto px = EmojiSupport::editorFormat(pixels);
        QCOMPARE(px.intProperty(QTextFormat::FontPixelSize), 26);
    }

    void familyOverridesAreLimitedToOldQt()
    {
        QFont font(QStringLiteral("Sans Serif"), 11);
        EmojiSupport::applyLegacyFamily(font);
        QTextCharFormat format;
        EmojiSupport::applyLegacyFamily(format);
#if QT_VERSION < QT_VERSION_CHECK(6, 9, 0)
        QCOMPARE(font.family(), EmojiSupport::platformFamily());
        QCOMPARE(format.fontFamilies().toStringList(), QStringList { EmojiSupport::platformFamily() });
#else
        QCOMPARE(font.family(), QStringLiteral("Sans Serif"));
        QVERIFY(format.fontFamilies().toStringList().isEmpty());
#endif
    }
};

QTEST_MAIN(EmojiSupportTest)
#include "EmojiSupportTest.moc"
