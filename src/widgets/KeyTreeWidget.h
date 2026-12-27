/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef KEYTREEWIDGET_H
#define KEYTREEWIDGET_H

#include <QHeaderView>
#include <QLayout>
#include <QScreen>
#include <QScrollBar>
#include <QTreeWidget>

// Key lists can contain long fingerprints, JIDs and device names. Fit the
// first populated snapshot, then leave column widths under user control.
class KeyTreeWidget : public QTreeWidget {
public:
    explicit KeyTreeWidget(QWidget *parent = nullptr) : QTreeWidget(parent)
    {
        header()->setStretchLastSection(false);
        header()->setSectionResizeMode(QHeaderView::Interactive);
        setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    }

    void fitInitialColumns()
    {
        if (columnsFitted_ || !topLevelItemCount())
            return;
        columnsFitted_ = true;
        for (int column = 0; column < columnCount(); ++column)
            resizeColumnToContents(column);
    }

    // A standalone key list can use more space than an embedded page.
    // Measure the actual headers and rows before centering on the chat.
    void fitDialog(QWidget *anchor)
    {
        fitInitialColumns();
        auto *dialog = window();
        const auto area = (anchor ? anchor : dialog)->screen()->availableGeometry();
        const auto margins = dialog->layout()->contentsMargins();
        const int padding = margins.left() + margins.right();
        const int width = header()->length() + 2 * frameWidth() + verticalScrollBar()->sizeHint().width() + padding;
        dialog->resize(qMin(width, area.width() - padding), qMin(dialog->sizeHint().height(), area.height()));
        if (anchor) {
            const auto center = anchor->window()->frameGeometry().center();
            auto pos = center - dialog->rect().center();
            pos.setX(qBound(area.left(), pos.x(), qMax(area.left(), area.right() - dialog->width() + 1)));
            pos.setY(qBound(area.top(), pos.y(), qMax(area.top(), area.bottom() - dialog->height() + 1)));
            dialog->move(pos);
        }
    }

private:
    bool columnsFitted_ = false;
};

// Keep device identifiers ungrouped even in locales with digit separators.
class DeviceKeyItem final : public QTreeWidgetItem {
public:
    DeviceKeyItem(QTreeWidget *tree, quint32 id) : QTreeWidgetItem(tree)
    {
        setText(1, QString::number(id));
    }

    bool operator<(const QTreeWidgetItem &other) const override
    {
        if (treeWidget() && treeWidget()->sortColumn() == 1)
            return text(1).toUInt() < other.text(1).toUInt();
        return QTreeWidgetItem::operator<(other);
    }
};

#endif // KEYTREEWIDGET_H
