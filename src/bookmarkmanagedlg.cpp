/*
 * bookmarkmanagedlg.cpp - manage groupchat room bookmarks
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

#include "bookmarkmanagedlg.h"

#include "bookmarkmanager.h"
#include "fileutil.h"
#include "historydlg.h"
#include "iconset.h"
#include "psiaccount.h"

#include <QAction>
#include <QFile>
#include <QItemSelectionModel>
#include <QMessageBox>
#include <QPushButton>
#include <QStandardItemModel>

BookmarkManageDlg::BookmarkManageDlg(PsiAccount *account) : QDialog(), account_(account), model_(nullptr)
{
    setAttribute(Qt::WA_DeleteOnClose, true);
    setWindowFlags(Qt::Dialog | Qt::WindowTitleHint | Qt::WindowMinMaxButtonsHint | Qt::WindowCloseButtonHint
                   | Qt::CustomizeWindowHint);
    ui_.setupUi(this);
    setWindowIcon(IconsetFactory::icon("psi/bookmarks").icon());

    account_->dialogRegister(this);

    QAction *removeBookmarkAction = new QAction(this);
    connect(removeBookmarkAction, SIGNAL(triggered()), SLOT(removeBookmark()));
    removeBookmarkAction->setShortcuts(QKeySequence::Delete);
    ui_.listView->addAction(removeBookmarkAction);

    ui_.autoJoin->addItems(ConferenceBookmark::joinTypeNames());

    ui_.pb_import->setIcon(IconsetFactory::icon("psi/import").icon());
    ui_.pb_export->setIcon(IconsetFactory::icon("psi/export").icon());
    connect(ui_.pb_import, SIGNAL(clicked()), SLOT(importBookmarks()));
    connect(ui_.pb_export, SIGNAL(clicked()), SLOT(exportBookmarks()));

    auto *addButton  = new QPushButton(tr("&Add"), this);
    editButton_      = new QPushButton(tr("E&dit"), this);
    removeButton_    = new QPushButton(tr("&Remove"), this);
    auto *sortButton = new QPushButton(tr("A–Z"), this);
    archiveButton_   = new QPushButton(tr("Read &archive"), this);
    archiveButton_->setObjectName(QStringLiteral("readRoomArchive"));
    archiveButton_->setToolTip(tr("Read the server archive without joining or requesting the participant list."));
    connect(archiveButton_, &QPushButton::clicked, this, [this] { HistoryDlg::openRoomArchive(account_, jid()); });
    joinButton_      = new QPushButton(tr("&Join"), this);
    ui_.bookmarkActions->addWidget(addButton);
    ui_.bookmarkActions->addWidget(editButton_);
    ui_.bookmarkActions->addWidget(removeButton_);
    ui_.bookmarkActions->addWidget(sortButton);
    ui_.bookmarkActions->addStretch();
    ui_.bookmarkActions->addWidget(archiveButton_);
    ui_.bookmarkActions->addWidget(joinButton_);

    connect(addButton, &QPushButton::clicked, this, &BookmarkManageDlg::addBookmark);
    connect(editButton_, &QPushButton::clicked, this, [this]() {
        ui_.mucName->setFocus();
        ui_.mucName->selectAll();
    });
    connect(removeButton_, SIGNAL(clicked()), SLOT(removeBookmark()));
    connect(joinButton_, SIGNAL(clicked()), SLOT(joinCurrentRoom()));

    model_ = new QStandardItemModel(this);
    ui_.listView->setModel(model_);
    // Sort only on request, since the list also supports manual ordering.
    sortButton->setToolTip(tr("Sort bookmarks by name"));
    connect(sortButton, &QPushButton::clicked, this, [this]() {
        for (int row = 0; row < model_->rowCount(); ++row) {
            auto *item = model_->item(row);
            item->setData(item->text().toCaseFolded(), SortNameRole);
        }
        model_->setSortRole(SortNameRole);
        model_->sort(0);
    });
    connect(ui_.listView->itemDelegate(), SIGNAL(closeEditor(QWidget *, QAbstractItemDelegate::EndEditHint)),
            SLOT(closeEditor(QWidget *, QAbstractItemDelegate::EndEditHint)));
    connect(ui_.listView->selectionModel(), SIGNAL(selectionChanged(const QItemSelection &, const QItemSelection &)),
            SLOT(selectionChanged(const QItemSelection &, const QItemSelection &)));

    connect(ui_.mucName, SIGNAL(textEdited(const QString &)), SLOT(updateCurrentItem()));
    connect(ui_.host, SIGNAL(textEdited(const QString &)), SLOT(updateCurrentItem()));
    connect(ui_.room, SIGNAL(textEdited(const QString &)), SLOT(updateCurrentItem()));
    connect(ui_.nickname, SIGNAL(textEdited(const QString &)), SLOT(updateCurrentItem()));
    connect(ui_.password, SIGNAL(textEdited(const QString &)), SLOT(updateCurrentItem()));
    connect(ui_.autoJoin, SIGNAL(activated(int)), SLOT(updateCurrentItem()));
    connect(ui_.keepOnline, &QCheckBox::clicked, this, &BookmarkManageDlg::updateCurrentItem);
    connect(ui_.storeHistory, &QCheckBox::clicked, this, &BookmarkManageDlg::updateCurrentItem);

    loadBookmarks();

    QItemSelection dummy;
    selectionChanged(dummy, dummy);
}

BookmarkManageDlg::~BookmarkManageDlg() { account_->dialogUnregister(this); }

void BookmarkManageDlg::reject() { QDialog::reject(); }

void BookmarkManageDlg::accept()
{
    QStandardItem *item = model_->item(ui_.listView->currentIndex().row());
    if (item)
        if (item->data(Qt::DisplayRole).toString().isEmpty())
            item->setData(QVariant(item->data(JidRole)), Qt::DisplayRole);

    if (account_->checkConnected(this)) {
        if (saveBookmarks())
            QDialog::accept();
    }
}

void BookmarkManageDlg::loadBookmarks()
{
    model_->clear();
    baseline_ = account_->bookmarkManager()->conferences();

    for (const ConferenceBookmark &c : baseline_) {
        QStandardItem *item = new QStandardItem(c.name().isEmpty() ? c.jid().bare() : c.name());
        item->setData(QVariant(c.name()), MucNameRole);
        item->setData(QVariant(c.jid().full()), JidRole);
        item->setData(QVariant(c.autoJoin()), AutoJoinRole);
        item->setData(QVariant(c.nick()), NickRole);
        item->setData(QVariant(c.password()), PasswordRole);
        item->setData(c.keepOnline(), KeepOnlineRole);
        item->setData(c.storeHistory(), StoreHistoryRole);
        appendItem(item);
    }
}

ConferenceBookmark BookmarkManageDlg::bookmarkFor(const QModelIndex &index) const
{
    ConferenceBookmark bookmark(index.data(MucNameRole).toString(), index.data(JidRole).toString(),
                                ConferenceBookmark::JoinType(index.data(AutoJoinRole).toInt()),
                                index.data(NickRole).toString(), index.data(PasswordRole).toString());
    bookmark.setKeepOnline(index.data(KeepOnlineRole).toBool());
    bookmark.setStoreHistory(index.data(StoreHistoryRole).toBool());
    return bookmark;
}

bool BookmarkManageDlg::saveBookmarks()
{
    QList<ConferenceBookmark> conferences;
    for (int row = 0; row < model_->rowCount(); ++row) {
        QModelIndex index = model_->index(row, 0, QModelIndex());
        conferences += bookmarkFor(index);
    }

    QString error;
    auto *manager = account_->bookmarkManager();
    const auto errorConnection = connect(manager, &BookmarkManager::syncError,
                                         this, [&error](const QString &message) { error = message; });
    const bool accepted = manager->applyConferenceEdits(baseline_, conferences);
    disconnect(errorConnection);
    if (!accepted) {
        QMessageBox::warning(this, tr("Bookmark error"),
                             error.isEmpty() ? tr("The bookmark changes could not be submitted.") : error);
        return false;
    }
    return true;
}

void BookmarkManageDlg::addBookmark()
{
    QStandardItem *item = new QStandardItem(tr("Unnamed"));
    appendItem(item);
    ui_.listView->reset(); // ensure that open editors won't get in our way
    ui_.listView->setCurrentIndex(item->index());
    ui_.listView->edit(item->index());
}

void BookmarkManageDlg::removeBookmark()
{
    const QModelIndex index = currentIndex();
    if (!index.isValid())
        return;
    const int row = index.row();
    if (!model_->removeRow(row))
        return;

    // Removing a row can shift the selection without emitting selectionChanged.
    // Keep the next bookmark selected (or the previous one when removing the last).
    if (model_->rowCount() > 0) {
        const QModelIndex next = model_->index(qMin(row, model_->rowCount() - 1), 0);
        ui_.listView->selectionModel()->setCurrentIndex(next, QItemSelectionModel::ClearAndSelect);
    } else {
        ui_.listView->selectionModel()->clear();
    }
    showCurrentBookmark();
}

void BookmarkManageDlg::closeEditor(QWidget *editor, QAbstractItemDelegate::EndEditHint hint)
{
    Q_UNUSED(editor);

    if (hint == QAbstractItemDelegate::SubmitModelCache) {
        QList<QLineEdit *> lineEdits;
        lineEdits << ui_.host << ui_.room << ui_.nickname;
        for (QLineEdit *lineEdit : std::as_const(lineEdits)) {
            if (lineEdit->text().isEmpty()) {
                lineEdit->setFocus();
                break;
            }
        }
    }
}

void BookmarkManageDlg::selectionChanged(const QItemSelection &selected, const QItemSelection &deselected)
{
    Q_UNUSED(selected);

    if (!deselected.isEmpty()) {
        QStandardItem *item = model_->itemFromIndex(deselected.indexes().first());
        if (item && item->data(Qt::DisplayRole).toString().isEmpty())
            item->setData(QVariant(item->data(JidRole)), Qt::DisplayRole);
    }

    showCurrentBookmark();
}

void BookmarkManageDlg::showCurrentBookmark()
{
    const QModelIndex current = currentIndex();
    XMPP::Jid jid = XMPP::Jid(current.data(JidRole).toString());
    ui_.mucName->setText(current.data(MucNameRole).toString());
    ui_.mucName->setCursorPosition(0);
    ui_.host->setText(jid.domain());
    ui_.host->setCursorPosition(0);
    ui_.room->setText(jid.node());
    ui_.room->setCursorPosition(0);
    ui_.nickname->setText(current.data(NickRole).toString());
    ui_.nickname->setCursorPosition(0);
    ui_.password->setText(current.data(PasswordRole).toString());
    ui_.password->setCursorPosition(0);
    ui_.autoJoin->setCurrentIndex(current.data(AutoJoinRole).toInt());
    ui_.keepOnline->setChecked(current.data(KeepOnlineRole).toBool());
    ui_.storeHistory->setChecked(current.data(StoreHistoryRole).toBool());
    QList<QWidget *> editors;
    editors << ui_.mucName << ui_.host << ui_.room << ui_.nickname << ui_.password << ui_.autoJoin << ui_.storeHistory
            << ui_.keepOnline;
    for (QWidget *w : std::as_const(editors)) {
        w->setEnabled(current.isValid());
    }

    editButton_->setEnabled(current.isValid());
    removeButton_->setEnabled(current.isValid());
    updateJoinButton();
}

XMPP::Jid BookmarkManageDlg::jid() const { return XMPP::Jid(ui_.room->text(), ui_.host->text()); }

void BookmarkManageDlg::updateJoinButton()
{
    archiveButton_->setEnabled(currentIndex().isValid() && account_->bookmarkManager()->isBookmarked(jid()));
    joinButton_->setEnabled(currentIndex().isValid() && !jid().domain().isEmpty()
                            && !jid().node().isEmpty() && !ui_.nickname->text().isEmpty());
}

void BookmarkManageDlg::updateCurrentItem()
{
    updateJoinButton();

    QStandardItem *item = model_->itemFromIndex(currentIndex());
    if (item) {
        item->setData(ui_.mucName->text().isEmpty() ? jid().full() : ui_.mucName->text(), Qt::DisplayRole);
        item->setData(ui_.mucName->text(), MucNameRole);
        item->setData(QVariant(jid().full()), JidRole);
        item->setData(QVariant(ui_.autoJoin->currentIndex()), AutoJoinRole);
        item->setData(QVariant(ui_.nickname->text()), NickRole);
        item->setData(QVariant(ui_.password->text()), PasswordRole);
        item->setData(ui_.keepOnline->isChecked(), KeepOnlineRole);
        item->setData(ui_.storeHistory->isChecked(), StoreHistoryRole);
    }
}

QModelIndex BookmarkManageDlg::currentIndex() const
{
    if (!ui_.listView->selectionModel()->selectedIndexes().isEmpty())
        return ui_.listView->selectionModel()->selectedIndexes().first();
    return QModelIndex();
}

void BookmarkManageDlg::joinCurrentRoom() { account_->actionJoin(bookmarkFor(currentIndex()), true); }

void BookmarkManageDlg::appendItem(QStandardItem *item)
{
    item->setDragEnabled(true);
    item->setDropEnabled(false);
    model_->invisibleRootItem()->appendRow(item);
}

void BookmarkManageDlg::importBookmarks()
{
    QString fileName = FileUtil::getOpenFileName(this, tr("Import bookmarks"));
    if (fileName.isEmpty())
        return;

    QFile file(fileName);
    if (file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QDomDocument doc;
        QString      error;
#if QT_VERSION < QT_VERSION_CHECK(6, 8, 0)
        if (doc.setContent(&file, &error)) {
#else
        auto result = doc.setContent(&file);
        error       = result.errorMessage;
        if (result) {
#endif
            QDomElement root = doc.firstChildElement("bookmarks");
            if (root.isNull())
                return;
            QDomElement elem = root.firstChildElement("conference");
            while (!elem.isNull()) {
                ConferenceBookmark c(elem);

                QStandardItem *item = new QStandardItem(c.name().isEmpty() ? c.jid().bare() : c.name());
                item->setData(QVariant(c.name()), MucNameRole);
                item->setData(QVariant(c.jid().full()), JidRole);
                item->setData(QVariant(c.autoJoin()), AutoJoinRole);
                item->setData(QVariant(c.nick()), NickRole);
                item->setData(QVariant(c.password()), PasswordRole);
                appendItem(item);

                elem = elem.nextSiblingElement("conference");
            }
        } else {
            QMessageBox::warning(this, tr("Error!"), error);
        }
    }
}

void BookmarkManageDlg::exportBookmarks()
{
    QString fileName = FileUtil::getSaveFileName(this, tr("Export bookmarks"), "bookmarks.txt");
    if (fileName.isEmpty())
        return;

    QFile file(fileName);
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        QDomDocument doc;
        QDomElement  root = doc.createElement("bookmarks");
        doc.appendChild(root);
        for (int row = 0; row < model_->rowCount(); ++row) {
            QModelIndex        index = model_->index(row, 0, QModelIndex());
            ConferenceBookmark cb    = bookmarkFor(index);
            root.appendChild(cb.toXml(doc));
        }
        file.write(doc.toString().toLocal8Bit());
    }
}
