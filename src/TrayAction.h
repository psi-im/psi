#ifndef PSI_TRAYACTION_H
#define PSI_TRAYACTION_H

#include <QAction>
#include <QMenu>

namespace TrayAction {
// Keep a raster icon for tray implementations affected by QTBUG-63187.
// Account submenus can appear or disappear after the tray has been built.
inline QAction *addWithPixmap(QMenu *tray, QAction *source, int iconSize)
{
    auto *copy = new QAction(QIcon(source->icon().pixmap(iconSize, iconSize)), source->text(), tray);
    auto sync = [source, copy] {
        copy->setVisible(source->isVisible());
        copy->setEnabled(source->isEnabled());
        copy->setCheckable(source->isCheckable());
        copy->setChecked(source->isChecked());
        if (copy->menu() != source->menu())
            copy->setMenu(source->menu());
    };
    sync();
    QObject::connect(source, &QAction::changed, copy, sync);
    QObject::connect(copy, &QAction::triggered, source, &QAction::trigger);
    tray->addAction(copy);
    return copy;
}
} // namespace TrayAction

#endif
