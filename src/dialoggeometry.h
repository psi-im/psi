/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include <QScreen>
#include <QTimer>
#include <QWidget>
#include <QWindow>

namespace DialogGeometry {
// The platform supplies frame margins after the native window is shown.
// Use the actual monitor, including its work-area origin and reserved panels.
inline void fitAfterShow(QWidget *dialog)
{
    QTimer::singleShot(0, dialog, [dialog] {
        if (!dialog->isWindow() || !dialog->isVisible() || dialog->isMaximized()
            || dialog->isMinimized() || dialog->isFullScreen()
            || !dialog->windowHandle() || !dialog->windowHandle()->screen())
            return;
        const QRect area = dialog->windowHandle()->screen()->availableGeometry();
        if (!area.isValid() || area.contains(dialog->frameGeometry()))
            return;
        const QSize decoration = dialog->frameGeometry().size() - dialog->size();
        dialog->resize(dialog->size().boundedTo(area.size() - decoration));
        const QRect frame = dialog->frameGeometry();
        const int x = qBound(area.x(), frame.x(), qMax(area.x(), area.x() + area.width() - frame.width()));
        const int y = qBound(area.y(), frame.y(), qMax(area.y(), area.y() + area.height() - frame.height()));
        if (frame.topLeft() != QPoint(x, y))
            dialog->move(x, y);
    });
}
} // namespace DialogGeometry
