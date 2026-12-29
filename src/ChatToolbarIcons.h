#pragma once

#include <QAction>
#include <QToolBar>
#include <QToolButton>
#include <QWidgetAction>

namespace ChatToolbarIcons {
inline constexpr auto OptionKey = "options.ui.chat.toolbar-icon-size";

// QIcon does not enlarge small pixmaps. Keep native variants and scalable engines intact.
inline QIcon enlarged(QIcon icon, int size)
{
    for (auto state : { QIcon::Off, QIcon::On }) {
        if (icon.availableSizes(QIcon::Normal, state).isEmpty())
            continue;
        const auto source = icon.pixmap(size, size, QIcon::Normal, state);
        if (source.isNull() || qMax(source.width(), source.height()) >= size)
            continue;
        auto pixmap = source.scaled(size, size, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        pixmap.setDevicePixelRatio(1);
        icon.addPixmap(pixmap, QIcon::Normal, state);
    }
    return icon;
}

// Called after rebuilding the toolbar. The generated buttons own their connections.
inline void apply(QToolBar *bar, int requested, int automatic)
{
    const int size = requested >= 16 && requested <= 64 ? requested : automatic;
    bar->setIconSize(QSize(size, size));
    if (requested != size)
        return;

    for (auto *action : bar->actions()) {
        if (qobject_cast<QWidgetAction *>(action))
            continue;
        auto *button = qobject_cast<QToolButton *>(bar->widgetForAction(action));
        if (!button || button->defaultAction() != action)
            continue;
        // Actions are shared with menus and can change when encryption is toggled.
        auto sync = [button, action, size] { button->setIcon(enlarged(action->icon(), size)); };
        QObject::connect(action, &QAction::changed, button, sync);
        sync();
    }
}
} // namespace ChatToolbarIcons
