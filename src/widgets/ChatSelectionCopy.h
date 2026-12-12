/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once

#include <QApplication>
#include <QClipboard>
#include <QLabel>
#include <QMouseEvent>
#include <QVariant>

namespace ChatSelectionCopy {
// Resolve the enclosing timeline's current policy only on a mouse release.
// Standalone previews and code viewers have no timeline policy.
inline bool enabled(const QWidget *widget)
{
    for (auto *parent = widget->parentWidget(); parent; parent = parent->parentWidget()) {
        const auto policy = parent->property("autoCopyTextSelection");
        if (policy.isValid())
            return policy.toBool();
        if (parent->isWindow())
            break;
    }
    return false;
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
