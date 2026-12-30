/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include <QApplication>
#include <QClipboard>
#include <QLabel>
#include <QMouseEvent>
#include "ChatInteraction.h"

namespace ChatSelectionCopy {
inline bool enabled(const QWidget *widget)
{
    return ChatInteraction::enabled(widget, "autoCopyTextSelection", false);
}

// Keep QLabel selection behavior identical for authors, preview headings
// and file status text. Copy only after QLabel has handled the release.
class Label : public QLabel {
public:
    using QLabel::QLabel;

protected:
    void mouseReleaseEvent(QMouseEvent *event) override
    {
        QLabel::mouseReleaseEvent(event);
        if (event->button() == Qt::LeftButton && hasSelectedText() && enabled(this))
            QApplication::clipboard()->setText(selectedText());
    }
};
}
