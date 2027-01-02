/*
 * bookmarkmanagedlg.h - manage groupchat room bookmarks
 * Copyright (C) 2008  Michail Pishchagin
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

#ifndef BOOKMARKMANAGEDLG_H
#define BOOKMARKMANAGEDLG_H

#include "iris/xmpp_jid.h"
#include "conferencebookmark.h"
#include "ui_bookmarkmanage.h"

#include <QDialog>
#include <QList>

class ConferenceBookmark;
class PsiAccount;
class QPushButton;
class QStandardItem;
class QStandardItemModel;

class BookmarkManageDlg : public QDialog {
    Q_OBJECT
public:
    BookmarkManageDlg(PsiAccount *account);
    ~BookmarkManageDlg();

public slots:
    // reimplemented
    void reject();
    void accept();

private:
    enum Role {
        // DisplayRole / EditRole
        MucNameRole  = Qt::UserRole + 0,
        JidRole      = Qt::UserRole + 2,
        AutoJoinRole = Qt::UserRole + 3,
        NickRole     = Qt::UserRole + 4,
        PasswordRole = Qt::UserRole + 5,
        StoreHistoryRole = Qt::UserRole + 6,
        SortNameRole     = Qt::UserRole + 7,
        KeepOnlineRole   = Qt::UserRole + 8
    };

    void loadBookmarks();
    bool saveBookmarks();

    void        appendItem(QStandardItem *item);
    XMPP::Jid   jid() const;
    QModelIndex currentIndex() const;

private slots:
    void addBookmark();
    void removeBookmark();
    void updateCurrentItem();
    void updateJoinButton();
    void showCurrentBookmark();
    void joinCurrentRoom();
    void closeEditor(QWidget *editor, QAbstractItemDelegate::EndEditHint hint);
    void selectionChanged(const QItemSelection &selected, const QItemSelection &deselected);
    void importBookmarks();
    void exportBookmarks();

private:
    Ui::BookmarkManage  ui_;
    PsiAccount         *account_;
    QStandardItemModel *model_;
    QPushButton        *editButton_;
    QPushButton        *removeButton_;
    QPushButton        *joinButton_;
    QPushButton        *archiveButton_;
    QList<ConferenceBookmark> baseline_; // Original editor snapshot, not the live server cache.

    ConferenceBookmark bookmarkFor(const QModelIndex &index) const;
};

#endif // BOOKMARKMANAGEDLG_H
