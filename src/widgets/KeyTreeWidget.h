/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef KEYTREEWIDGET_H
#define KEYTREEWIDGET_H

#include <QHeaderView>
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

private:
    bool columnsFitted_ = false;
};

#endif // KEYTREEWIDGET_H
