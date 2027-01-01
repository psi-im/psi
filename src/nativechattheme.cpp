/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "nativechattheme.h"
#include "chattimestamp.h"
#include "coloropt.h"
#include "options/optionstab.h"
#include "widgets/nativechat/themes/BuiltinThemes.h"
#include "psiaccount.h"
#include "psicon.h"
#include "psioptions.h"
#include "theme_p.h"
#include "widgets/ChatInteraction.h"
#include "widgets/MamChatWidget.h"
#include "widgets/OverlayScrollBarManager.h"
#include "widgets/emojiregistry.h"
#include "widgets/iconselect.h"
#include <QApplication>
#include <QCheckBox>
#include <QFormLayout>
#include <QSignalBlocker>
#include <QSpinBox>

namespace {
using NativeChatBuiltins::BubbleOptions;

QString chatPrefix(bool groupChat)
{
    return groupChat ? QStringLiteral("options.ui.muc.") : QStringLiteral("options.ui.chat.");
}

const QString plainQuotesKey = QStringLiteral("classic.plain-quotes");
// Keep the original key for existing profiles. Only drag selection is theme-specific.
const QString classicSelectionKey = QStringLiteral("classic.compact-copy");
const QString classicGapKey = QStringLiteral("classic.message-gap");

int classicGap(const QString &prefix)
{
    return PsiOptions::instance()->getOption(prefix + classicGapKey, NativeChatBuiltins::ClassicDefaultGap).toInt();
}

class ClassicOptionsPage final : public OptionsTab {
public:
    ClassicOptionsPage(QObject *parent, bool groupChat) : OptionsTab(parent), prefix_(chatPrefix(groupChat)) { }

    QWidget *widget() override
    {
        auto *panel = new QWidget;
        auto *form = new QFormLayout(panel);
        form->setContentsMargins(0, 0, 0, 0);
        gap_ = new QSpinBox(panel);
        gap_->setRange(0, NativeChatBuiltins::ClassicMaxGap);
        gap_->setSuffix(NativeChatViewThemeProvider::tr(" px"));
        form->addRow(NativeChatViewThemeProvider::tr("Space between messages:"), gap_);
        connect(gap_, qOverload<int>(&QSpinBox::valueChanged), this, &OptionsTab::dataChanged);
        plainQuotes_ = new QCheckBox(NativeChatViewThemeProvider::tr("Show quotes with > in messages and replies"), panel);
        classicSelection_ = new QCheckBox(
            NativeChatViewThemeProvider::tr("Use Classic text selection"), panel);
        classicSelection_->setToolTip(NativeChatViewThemeProvider::tr(
            "Drag between messages to select parts of the first and last lines."));
        for (auto *box : { plainQuotes_, classicSelection_ }) {
            form->addRow(box);
            connect(box, &QCheckBox::toggled, this, &OptionsTab::dataChanged);
        }
        return panel;
    }

    void restoreOptions() override
    {
        const QSignalBlocker blocker(gap_), quotes(plainQuotes_), selection(classicSelection_);
        plainQuotes_->setChecked(PsiOptions::instance()->getOption(prefix_ + plainQuotesKey).toBool());
        classicSelection_->setChecked(PsiOptions::instance()->getOption(prefix_ + classicSelectionKey).toBool());
        gap_->setValue(classicGap(prefix_));
    }

    void applyOptions() override
    {
        auto *options = PsiOptions::instance();
        options->setOption(prefix_ + classicGapKey, gap_->value());
        options->setOption(prefix_ + plainQuotesKey, plainQuotes_->isChecked());
        options->setOption(prefix_ + classicSelectionKey, classicSelection_->isChecked());
    }

private:
    const QString prefix_;
    QSpinBox  *gap_ = nullptr;
    QCheckBox *plainQuotes_ = nullptr;
    QCheckBox *classicSelection_ = nullptr;
};

BubbleOptions bubbleOptions(const QString &prefix)
{
    auto *options = PsiOptions::instance();
    return { options->getOption(prefix + QStringLiteral("bubble.columns")).toInt(),
             options->getOption(prefix + QStringLiteral("bubble.allow-trailing")).toBool() };
}

class BubbleOptionsPage final : public OptionsTab {
public:
    BubbleOptionsPage(QObject *parent, bool groupChat) : OptionsTab(parent), prefix_(chatPrefix(groupChat)) { }

    QWidget *widget() override
    {
        auto *panel = new QWidget;
        auto *form = new QFormLayout(panel);
        form->setContentsMargins(0, 0, 0, 0);
        columns_ = new QSpinBox(panel);
        // Reserve one step below the numeric range for the stored value 0.
        columns_->setRange(BubbleOptions::MinColumns - 1, BubbleOptions::MaxColumns);
        columns_->setSpecialValueText(NativeChatViewThemeProvider::tr("No limit"));
        columns_->setSuffix(NativeChatViewThemeProvider::tr(" characters"));
        form->addRow(NativeChatViewThemeProvider::tr("Maximum bubble width:"), columns_);
        trailing_ = new QCheckBox(NativeChatViewThemeProvider::tr("Show my messages on the opposite side"), panel);
        trailing_->setToolTip(NativeChatViewThemeProvider::tr(
            "When the chat is wider than two maximum-width bubbles, all messages stay on the same side."));
        form->addRow(trailing_);
        return panel;
    }

    void restoreOptions() override
    {
        const auto options = bubbleOptions(prefix_);
        const QSignalBlocker blockColumns(columns_);
        const QSignalBlocker blockTrailing(trailing_);
        columns_->setValue(options.columns == 0 ? columns_->minimum() : qMax(BubbleOptions::MinColumns, options.columns));
        trailing_->setChecked(options.allowTrailing);
    }

    void applyOptions() override
    {
        auto *options = PsiOptions::instance();
        const int columns = columns_->value();
        options->setOption(prefix_ + QStringLiteral("bubble.columns"), columns == columns_->minimum() ? 0 : columns);
        options->setOption(prefix_ + QStringLiteral("bubble.allow-trailing"), trailing_->isChecked());
    }

private:
    QString    prefix_;
    QSpinBox  *columns_ = nullptr;
    QCheckBox *trailing_ = nullptr;
};

class NativeThemePrivate : public ThemePrivate {
public:
    NativeThemePrivate(PsiThemeProvider *provider, const NativeChatTheme &theme) : ThemePrivate(provider)
    {
        id          = theme.id;
        name        = theme.name;
        description = theme.description.isEmpty() ? QObject::tr("Native message layout") : theme.description;
    }
    bool exists() override { return true; }
    bool load(const QString &) override
    {
        state = Theme::State::Loaded;
        return true;
    }
    bool load(const QString &style, std::function<void(bool)> callback) override
    {
        callback(load(style));
        return true;
    }
};
}
NativeChatViewThemeProvider::NativeChatViewThemeProvider(PsiCon *psi, bool groupChat) :
    PsiThemeProvider(psi), groupChat_(groupChat)
{
    connect(NativeChatThemes::instance(), &NativeChatThemes::changed, this, [this] {
        emit themeListChanged();
        emit themeChanged();
    });
}
const char *NativeChatViewThemeProvider::type() const { return groupChat_ ? "groupchatview" : "chatview"; }
QString     NativeChatViewThemeProvider::option() const
{
    return chatPrefix(groupChat_) + QStringLiteral("native-theme");
}
const QStringList NativeChatViewThemeProvider::themeIds() const
{
    QStringList ids;
    for (const auto &theme : NativeChatThemes::instance()->themes())
        ids.append(theme.id);
    return ids;
}
Theme NativeChatViewThemeProvider::theme(const QString &id)
{
    return Theme(new NativeThemePrivate(this, NativeChatThemes::instance()->theme(id)));
}
PsiThemeProvider::LoadRestult NativeChatViewThemeProvider::loadCurrent() { return LoadSuccess; }
Theme                         NativeChatViewThemeProvider::current() const
{
    return const_cast<NativeChatViewThemeProvider *>(this)->theme(
        PsiOptions::instance()->getOption(option()).toString());
}
void NativeChatViewThemeProvider::setCurrentTheme(const QString &id, const QString &)
{
    PsiOptions::instance()->setOption(option(), id);
    emit themeChanged();
}
OptionsTab *NativeChatViewThemeProvider::themeOptions(const QString &id, QObject *parent) const
{
    if (id == QLatin1String("classic"))
        return new ClassicOptionsPage(parent, groupChat_);
    return id == QLatin1String("bubble") ? new BubbleOptionsPage(parent, groupChat_) : nullptr;
}
QString NativeChatViewThemeProvider::optionsName() const
{
    return groupChat_ ? tr("Groupchat Message Style") : tr("Chat Message Style");
}
QString NativeChatViewThemeProvider::optionsDescription() const { return tr("Choose the native message layout"); }

void configureNativeChat(MamChatWidget *view, PsiAccount *account, bool groupChat)
{
    view->setMediaOpener(account->fileSharingDeviceOpener());
    const auto applyBehavior = [view](const QString &key) {
        if (key.isEmpty() || key == QLatin1String("options.ui.chat.open-links-on-click"))
            view->setProperty(ChatInteraction::OpenLinksOnClick,
                              PsiOptions::instance()->getOption("options.ui.chat.open-links-on-click").toBool());
        if (key.isEmpty() || key == QLatin1String("options.ui.chat.auto-scroll-to-bottom"))
            view->setScrollOnSend(PsiOptions::instance()->getOption("options.ui.chat.auto-scroll-to-bottom").toBool());
        if (key.isEmpty() || key == QLatin1String("options.ui.chat.smooth-scrolling"))
            view->setSmoothScrollingEnabled(PsiOptions::instance()->getOption("options.ui.chat.smooth-scrolling").toBool());
        if (key.isEmpty() || key == QLatin1String("options.ui.chat.show-reactions"))
            view->setReactionsEnabled(PsiOptions::instance()->getOption("options.ui.chat.show-reactions").toBool());
    };
    applyBehavior({});
    QObject::connect(PsiOptions::instance(), &PsiOptions::optionChanged, view, applyBehavior);
#ifndef Q_OS_LINUX
    // Linux already has its native primary selection; leave that behavior alone.
    const QString autoCopy = QStringLiteral("options.ui.automatically-copy-selected-text");
    view->setAutoCopySelectedText(PsiOptions::instance()->getOption(autoCopy).toBool());
    QObject::connect(PsiOptions::instance(), &PsiOptions::optionChanged, view, [view, autoCopy](const QString &name) {
        if (name == autoCopy)
            view->setAutoCopySelectedText(PsiOptions::instance()->getOption(autoCopy).toBool());
    });
#endif
    const auto applyTimestampMode = [view] {
        view->setTimestampMode(ChatTimestamp::fromOption(
            PsiOptions::instance()->getOption(QString::fromLatin1(ChatTimestamp::OptionKey)).toString()));
    };
    applyTimestampMode();
    QObject::connect(PsiOptions::instance(), &PsiOptions::optionChanged, view,
                     [applyTimestampMode](const QString &name) {
        if (name == QLatin1String(ChatTimestamp::OptionKey))
            applyTimestampMode();
    });
    if (!view->isHistoryBrowserMode()) {
        auto *picker = account->psi()->iconSelectPopup();
        view->setReactionRanking(
            [picker] { return picker->rankedReactions(); },
            [picker](const QString &emoji) { return picker->reactionPixmap(emoji, QSize(18, 18)); },
            [picker](const QString &emoji) { picker->recordUse(emoji); });
        QObject::connect(view, &MamChatWidget::emojiChooserRequested, picker,
                         [picker, view](const QString &target, const QPoint &where) {
            picker->popupForReaction(where, view, [view, target](const QString &emoji) {
                view->toggleReaction(target, emoji);
            });
        });
    }
    const auto prefix = [view, groupChat] {
        return chatPrefix(view->isHistoryBrowserMode() ? view->isGroupChat() : groupChat);
    };
    const auto themeId = [prefix] {
        return PsiOptions::instance()->getOption(prefix() + QStringLiteral("native-theme")).toString();
    };
    const auto apply = [view, themeId, prefix] {
        const auto id = themeId();
        if (id == QLatin1String("classic"))
            view->setTheme(NativeChatBuiltins::classic(classicGap(prefix())),
                           PsiOptions::instance()->getOption(prefix() + plainQuotesKey).toBool(),
                           PsiOptions::instance()->getOption(prefix() + classicSelectionKey).toBool());
        else if (id == QLatin1String("bubble"))
            view->setTheme(NativeChatBuiltins::bubble(bubbleOptions(prefix())));
        else
            view->setTheme(NativeChatThemes::instance()->theme(id));
    };
    apply();
    QObject::connect(view, &MamChatWidget::groupChatChanged, view, apply);
    QObject::connect(PsiOptions::instance(), &PsiOptions::optionChanged, view,
                     [apply, themeId, prefix](const QString &name) {
        const auto base = prefix();
        if (name == base + QStringLiteral("native-theme")
            || (name.startsWith(base + QStringLiteral("classic.")) && themeId() == QLatin1String("classic"))
            || (name.startsWith(base + QStringLiteral("bubble.")) && themeId() == QLatin1String("bubble")))
            apply();
    });
    auto applyFont = [view] {
        QFont font;
        font.fromString(PsiOptions::instance()->getOption(QStringLiteral("options.ui.look.font.chat")).toString());
        view->setFont(font);
    };
    applyFont();
    QObject::connect(PsiOptions::instance(), &PsiOptions::optionChanged, view, [applyFont](const QString &name) {
        if (name == QLatin1String("options.ui.look.font.chat"))
            applyFont();
    });
    QObject::connect(NativeChatThemes::instance(), &NativeChatThemes::changed, view, apply);
    // The classic text log's message icons, as in the legacy chat view.
    const QString icons = QStringLiteral("options.ui.chat.use-message-icons");
    view->setMessageIconsEnabled(PsiOptions::instance()->getOption(icons).toBool());
    QObject::connect(PsiOptions::instance(), &PsiOptions::optionChanged, view, [view, icons](const QString &name) {
        if (name == icons)
            view->setMessageIconsEnabled(PsiOptions::instance()->getOption(icons).toBool());
    });
    auto applyColors = [view] {
        QPalette palette = QApplication::palette();
        palette.setColor(QPalette::Base,
                         ColorOpt::instance()->color(QStringLiteral("options.ui.look.colors.chat.background")));
        palette.setColor(QPalette::Window, palette.color(QPalette::Base));
        palette.setColor(QPalette::Text,
                         ColorOpt::instance()->color(QStringLiteral("options.ui.look.colors.chat.text")));
        palette.setColor(QPalette::Link,
                         ColorOpt::instance()->color(QStringLiteral("options.ui.look.colors.messages.link")));
        palette.setColor(QPalette::LinkVisited,
                         ColorOpt::instance()->color(QStringLiteral("options.ui.look.colors.messages.link-visited")));
        {
            const QSignalBlocker blocker(view);
            view->setPalette(palette);
            view->viewport()->setPalette(view->palette());
        }
        view->setInformationalColor(ColorOpt::ensureContrast(
            ColorOpt::instance()->color(QStringLiteral("options.ui.look.colors.messages.informational")),
            view->palette().color(QPalette::Base), view->palette().color(QPalette::Text)));
        view->setBubbleColors(ColorOpt::instance()->color(QStringLiteral("options.ui.look.colors.chat.bubble-incoming")),
                              ColorOpt::instance()->color(QStringLiteral("options.ui.look.colors.chat.bubble-outgoing")));
        view->setQuoteColor(ColorOpt::instance()->color(QStringLiteral("options.ui.look.colors.messages.quote")));
        view->setDirectionColors(ColorOpt::instance()->color(QStringLiteral("options.ui.look.colors.messages.sent")),
                                 ColorOpt::instance()->color(QStringLiteral("options.ui.look.colors.messages.received")));
    };
    applyColors();
    QObject::connect(ColorOpt::instance(), &ColorOpt::changed, view, [applyColors](const QString &name) {
        if (name == QLatin1String("options.ui.look.colors.messages.informational")
            || name == QLatin1String("options.ui.look.colors.messages.quote")
            || name == QLatin1String("options.ui.look.colors.messages.sent")
            || name == QLatin1String("options.ui.look.colors.messages.received")
            || name.startsWith(QLatin1String("options.ui.look.colors.chat."))
            || name.startsWith(QLatin1String("options.ui.look.colors.messages.link")))
            applyColors();
    });
    QObject::connect(view, &MamChatWidget::paletteChanged, view, applyColors);
    Mattermost::OverlayScrollBarManager::setScrollToStartButtonEnabled(*view, false);
    Mattermost::OverlayScrollBarManager::attach(*view);
}
