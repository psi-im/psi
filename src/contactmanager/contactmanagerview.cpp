/*
 * contactmanagerview.cpp
 * Copyright (C) 2010  Sergey Ilinykh
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 */

#include "contactmanagerview.h"

#include "contactmanagermodel.h"

#include <QHeaderView>
#include <QKeyEvent>
#include <QMouseEvent>

ContactManagerView::ContactManagerView(QWidget *parent) : QTableView(parent) { }

void ContactManagerView::init()
{
    setSelectionBehavior(SelectRows);
    setSelectionMode(ExtendedSelection);
    setEditTriggers(NoEditTriggers);
    setAlternatingRowColors(true);
    setShowGrid(false);
    setWordWrap(false);
    verticalHeader()->hide();
    horizontalHeader()->setStretchLastSection(true);
    horizontalHeader()->setDefaultSectionSize(fontMetrics().horizontalAdvance(QLatin1Char('M')) * 12);
    sortByColumn(ContactManagerModel::Nick, Qt::AscendingOrder);
    setSortingEnabled(true);
    for (auto signal : { &QAbstractItemModel::rowsInserted, &QAbstractItemModel::rowsRemoved })
        connect(model(), signal, this, &ContactManagerView::refresh);
    connect(model(), &QAbstractItemModel::modelReset, this, &ContactManagerView::refresh);
    connect(model(), &QAbstractItemModel::layoutChanged, this, &ContactManagerView::refresh);
    connect(model(), &QAbstractItemModel::dataChanged, this, [this](const QModelIndex &first, const QModelIndex &last) {
        if (!exact_ && query_.isEmpty())
            return;
        for (int row = first.row(); row <= last.row(); ++row) {
            const bool visible = matches(row);
            if (visible == isRowHidden(row)) {
                setRowHidden(row, !visible);
                visible_ += visible ? 1 : -1;
            }
        }
        emit filterChanged();
    });
    refresh();
}

void ContactManagerView::setFilter(const QString &text, int column, bool exact)
{
    query_  = text;
    column_ = column;
    exact_  = exact;
    refresh();
}

bool ContactManagerView::matches(int row) const
{
    if (!exact_ && query_.isEmpty())
        return true;
    auto match = [this](const QString &value) {
        return exact_ ? value.compare(query_, Qt::CaseInsensitive) == 0 : value.contains(query_, Qt::CaseInsensitive);
    };
    if (column_ < 0 && match(model()->index(row, 0).data(ContactManagerModel::JidRole).toString()))
        return true;
    for (int col = 0; col < model()->columnCount(); ++col) {
        if (column_ >= 0 && col != column_)
            continue;
        const auto index = model()->index(row, col);
        if (col == ContactManagerModel::Group) {
            const auto groups = index.data(ContactManagerModel::GroupsRole).toStringList();
            if (groups.isEmpty() && match(QString()))
                return true;
            for (const auto &group : groups)
                if (match(group))
                    return true;
        } else if (match(index.data().toString())) {
            return true;
        }
    }
    return false;
}

void ContactManagerView::refresh()
{
    // Keep selection indexes alive across filters, including rows outside the current search.
    visible_ = 0;
    for (int row = 0; row < model()->rowCount(); ++row) {
        const bool visible = matches(row);
        if (visible == isRowHidden(row))
            setRowHidden(row, !visible);
        visible_ += visible;
    }
    emit filterChanged();
}

void ContactManagerView::selectAll()
{
    QItemSelection ranges;
    for (int row = 0; row < model()->rowCount();) {
        if (isRowHidden(row)) {
            ++row;
            continue;
        }
        const int start = row++;
        while (row < model()->rowCount() && !isRowHidden(row))
            ++row;
        ranges.select(model()->index(start, 0), model()->index(row - 1, model()->columnCount() - 1));
    }
    selectionModel()->select(ranges, QItemSelectionModel::Select);
}

int ContactManagerView::hiddenSelectionCount() const
{
    int        hidden = 0;
    const auto rows   = selectionModel()->selectedRows();
    for (const auto &index : rows)
        hidden += isRowHidden(index.row());
    return hidden;
}

void ContactManagerView::mouseDoubleClickEvent(QMouseEvent *event)
{
    const auto index = indexAt(event->pos());
    if (index.isValid() && event->button() == Qt::LeftButton && event->modifiers().testFlag(Qt::ControlModifier)) {
        // The first Ctrl+click may have toggled the clicked row off.
        selectionModel()->select(index, QItemSelectionModel::Select | QItemSelectionModel::Rows);
        emit editSelectionRequested();
        event->accept();
        return;
    }
    QTableView::mouseDoubleClickEvent(event);
}

void ContactManagerView::keyPressEvent(QKeyEvent *event)
{
    if (event->matches(QKeySequence::Find)) {
        emit searchRequested({});
        return;
    }
    if (!(event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) && !event->text().isEmpty()
        && event->text().at(0).isPrint() && event->key() != Qt::Key_Space) {
        emit searchRequested(event->text());
        return;
    }
    QTableView::keyPressEvent(event);
}
