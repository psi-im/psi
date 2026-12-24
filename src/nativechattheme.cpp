/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "nativechattheme.h"
#include "chattimestamp.h"
#include "coloropt.h"
#include "psiaccount.h"
#include "psicon.h"
#include "psioptions.h"
#include "theme_p.h"
#include "widgets/MamChatWidget.h"
#include "widgets/OverlayScrollBarManager.h"
#include "widgets/emojiregistry.h"
#include "widgets/iconselect.h"
#include <QApplication>
#include <QSignalBlocker>

namespace {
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
    return groupChat_ ? QStringLiteral("options.ui.muc.native-theme") : QStringLiteral("options.ui.chat.native-theme");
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
QString NativeChatViewThemeProvider::optionsName() const
{
    return groupChat_ ? tr("Groupchat Message Style") : tr("Chat Message Style");
}
QString NativeChatViewThemeProvider::optionsDescription() const { return tr("Choose the native message layout"); }

void configureNativeChat(MamChatWidget *view, PsiAccount *account, bool groupChat)
{
    view->setMediaOpener(account->fileSharingDeviceOpener());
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
    auto themeOption = [view, groupChat] {
        const bool room = view->isHistoryBrowserMode() ? view->isGroupChat() : groupChat;
        return room ? QStringLiteral("options.ui.muc.native-theme") : QStringLiteral("options.ui.chat.native-theme");
    };
    auto apply = [view, themeOption] {
        const auto *themes = NativeChatThemes::instance();
        const auto theme = themes->theme(PsiOptions::instance()->getOption(themeOption()).toString());
        view->setTheme(theme);
    };
    apply();
    QObject::connect(view, &MamChatWidget::groupChatChanged, view, apply);
    QObject::connect(PsiOptions::instance(), &PsiOptions::optionChanged, view, [apply, themeOption](const QString &name) {
        if (name == themeOption())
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
