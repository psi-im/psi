/*
 * mucjoindlg.cpp
 * Copyright (C) 2001-2008  Justin Karneges, Michail Pishchagin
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

#include "mucjoindlg.h"

#include "accountscombobox.h"
#include "bookmarkmanager.h"
#include "eventdb.h"
#include "groupchatdlg.h"
#include "iconset.h"
#include "iris/xmpp_client.h"
#include "jidutil.h"
#include "mucroomaddress.h"
#include "mucuniqueroom.h"
#include "psiaccount.h"
#include "psicon.h"
#include "psicontactlist.h"
#include "psiiconset.h"

#include <QAction>
#include <QInputDialog>
#include <QString>
#include <QStringList>

static const int     nickConflictCode = 409;
static const QString additionalSymbol = "_";
static const int     timeout          = 90000;

enum FavoritesItemRoles { FavoritesJidRole = Qt::UserRole, FavoritesPasswordRole, FavoritesIsBookmark };

MUCJoinDlg::MUCJoinDlg(PsiCon *psi, PsiAccount *pa) : QDialog(nullptr), nickAlreadyCompleted_(false)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowFlags(Qt::Dialog | Qt::WindowTitleHint | Qt::WindowMinimizeButtonHint | Qt::WindowCloseButtonHint
                   | Qt::CustomizeWindowHint);
    setModal(false);
    ui_.setupUi(this);
    auto *unique = ui_.le_room->addAction(IconsetFactory::icon("psi/add").icon(), QLineEdit::TrailingPosition);
    unique->setText(tr("Request a unique room address"));
    unique->setToolTip(unique->text());
    connect(unique, &QAction::triggered, this, &MUCJoinDlg::requestUniqueRoom);
    connect(ui_.le_room, &QLineEdit::textEdited, this, [this](const QString &text) {
        // Never reuse a favorite's password when the user changes rooms.
        ui_.le_pass->clear();
        if (text.startsWith(QLatin1String("xmpp:"), Qt::CaseInsensitive) && text.contains('?'))
            normalizeRoomAddress();
    });
    connect(ui_.le_room, &QLineEdit::editingFinished, this, &MUCJoinDlg::normalizeRoomAddress);
    ui_.lb_error->hide();
#ifndef Q_OS_MACOS
    setWindowIcon(IconsetFactory::icon("psi/groupChat").icon());
#endif
    controller_ = psi;
    account_    = nullptr;
    controller_->dialogRegister(this);
    ui_.ck_history->setChecked(true);
    ui_.ck_history->hide();
    joinButton_ = ui_.buttonBox->addButton(tr("&Join"), QDialogButtonBox::AcceptRole);
    joinButton_->setDefault(true);
    timer_ = new QTimer(this);
    timer_->setInterval(timeout);
    connect(timer_, &QTimer::timeout, this, [this]() {
        account_->groupChatLeave(jid_.domain(), jid_.node());
        error(404, tr("No response from server for %1 seconds").arg(timeout / 1000));
    });

    reason_ = MucCustomJoin;

    updateIdentity(pa);

    ui_.cb_ident->setController(controller_);
    ui_.cb_ident->setOnlineOnly(true);
    connect(ui_.cb_ident, SIGNAL(activated(PsiAccount *)), SLOT(updateIdentity(PsiAccount *)));
    ui_.cb_ident->setAccount(pa);

    connect(controller_, SIGNAL(accountCountChanged()), this, SLOT(updateIdentityVisibility()));
    updateIdentityVisibility();

    setWindowTitle(CAP(windowTitle()));

    connect(ui_.lwFavorites, SIGNAL(currentRowChanged(int)), SLOT(favoritesCurrentRowChanged(int)));
    connect(ui_.lwFavorites, SIGNAL(itemDoubleClicked(QListWidgetItem *)),
            SLOT(favoritesItemDoubleClicked(QListWidgetItem *)));
    connect(ui_.lwFavorites, &QListWidget::customContextMenuRequested, this,
            &MUCJoinDlg::lwFavorites_customContextMenuRequested);

    ui_.lwFavorites->setContextMenuPolicy(Qt::CustomContextMenu);
    ui_.lwFavorites->setSizeAdjustPolicy(QAbstractScrollArea::AdjustToContentsOnFirstShow);

    favoritesCurrentRowChanged(ui_.lwFavorites->currentRow());

    setWidgetsEnabled(true);
    adjustSize();
}

void MUCJoinDlg::lwFavorites_customContextMenuRequested(const QPoint &pos)
{
    QPoint globalPos = ui_.lwFavorites->mapToGlobal(pos);

    auto item = ui_.lwFavorites->itemAt(pos);
    if (!item)
        return;

    QMenu    myMenu;
    QAction *bookmarkAction;
    QAction *destroyAction;
    if (item->data(FavoritesIsBookmark).toBool()) {
        bookmarkAction = new QAction(IconsetFactory::icon(QLatin1String("psi/bookmark_add")).icon(),
                                     tr("Remove from bookmarks"), &myMenu);
        connect(bookmarkAction, &QAction::triggered, this, [this, item](bool) {
            auto jid = item->data(FavoritesJidRole).toString();
            account_->bookmarkManager()->removeConference(XMPP::Jid(jid).bare());
            item->setIcon(IconsetFactory::icon(QLatin1String("psi/history")).icon());
            item->setData(FavoritesIsBookmark, false);
            controller_->recentGCAdd(jid);
        });
    } else {
        bookmarkAction = new QAction(IconsetFactory::icon(QLatin1String("psi/bookmark_remove")).icon(),
                                     tr("Add to bookmarks"), &myMenu);
        connect(bookmarkAction, &QAction::triggered, this, [this, item](bool) {
            auto jid = XMPP::Jid(item->data(FavoritesJidRole).toString());
            account_->bookmarkManager()->addConference(
                { jid.node(), jid.bare(), ConferenceBookmark::Never, jid.resource() });
            item->setIcon(IconsetFactory::icon(QLatin1String("psi/bookmarks")).icon());
            item->setData(FavoritesIsBookmark, true);
        });
    }
    destroyAction = new QAction(IconsetFactory::icon(QLatin1String("psi/remove")).icon(), tr("Remove"), &myMenu);
    connect(destroyAction, &QAction::triggered, this, [this, item](bool) {
        auto jid = item->data(FavoritesJidRole).toString();
        if (item->data(FavoritesIsBookmark).toBool())
            account_->bookmarkManager()->removeConference(XMPP::Jid(jid).bare());
        controller_->recentGCRemove(jid);
        ui_.lwFavorites->takeItem(ui_.lwFavorites->row(item));
        delete item;
    });

    myMenu.addAction(bookmarkAction);
    myMenu.addAction(destroyAction);

    // Show context menu at handling position
    myMenu.exec(globalPos);
}

MUCJoinDlg::~MUCJoinDlg()
{
    cancelUniqueRoom();
    if (controller_)
        controller_->dialogUnregister(this);
    if (account_)
        account_->dialogUnregister(this);
}

void MUCJoinDlg::done(int r)
{
    cancelUniqueRoom();
    cancelHistoryLookup();
    if (ui_.busy->isActive()) {
        // int n = QMessageBox::information(0, tr("Warning"), tr("Are you sure you want to cancel joining groupchat?"),
        // tr("&Yes"), tr("&No")); if(n != 0)
        //    return;
        account_->groupChatLeave(jid_.domain(), jid_.node());
    }
    QDialog::done(r);
}

void MUCJoinDlg::updateIdentity(PsiAccount *pa)
{
    cancelUniqueRoom();
    cancelHistoryLookup();
    if (account_)
        disconnect(account_, SIGNAL(disconnected()), this, SLOT(pa_disconnected()));

    account_ = pa;
    joinButton_->setEnabled(bool(account_));

    if (!account_) {
        ui_.busy->stop();
        return;
    }

    connect(account_, SIGNAL(disconnected()), this, SLOT(pa_disconnected()));
    updateFavorites();
}

void MUCJoinDlg::updateIdentityVisibility()
{
    bool visible = controller_->contactList()->enabledAccounts().count() > 1;
    ui_.cb_ident->setVisible(visible);
    ui_.lb_identity->setVisible(visible);
}

void MUCJoinDlg::updateFavorites()
{
    QListWidgetItem *recentLwi = nullptr, *lwi;

    if (!ui_.le_room->text().isEmpty()) {
        ui_.lwFavorites->blockSignals(true);
    }
    ui_.lwFavorites->clear();

    QHash<QString, QListWidgetItem *>     bmMap; // jid to item
    QMultiMap<QString, QListWidgetItem *> nmMap; // name to item
    if (account_ && account_->bookmarkManager()->isAvailable()) {
        for (const ConferenceBookmark &c : account_->bookmarkManager()->conferences()) {
            if (!c.jid().isValid()) {
                continue;
            }
            QString jidBare(c.jid().bare());
            QString name = c.name();
            if (name.isEmpty()) {
                name = jidBare;
            }
            QString s = QString("%1 (%2)").arg(name, c.nick());
            lwi       = new QListWidgetItem(IconsetFactory::icon(QLatin1String("psi/bookmarks")).icon(), s);
            lwi->setData(FavoritesJidRole, c.jid().withResource(c.nick()).full());
            lwi->setData(FavoritesPasswordRole + 1, c.password());
            lwi->setData(FavoritesIsBookmark, true);
            bmMap.insert(jidBare, lwi);
            nmMap.insert(name.toLower(), lwi);
        }
    }
    for (auto &item : nmMap) { // sorted by key (name)
        ui_.lwFavorites->addItem(item);
    }

    const auto &jids = controller_->recentGCList();
    for (const QString &j : jids) {
        Jid jid(j);
        if (!jid.isValid()) {
            continue;
        }
        QString bareJid = jid.bare();
        lwi             = bmMap.value(bareJid);
        if (!lwi) {
            QString s = JIDUtil::toString(jid, false);
            if (!jid.resource().isEmpty())
                s += QStringLiteral(" (%1)").arg(jid.resource());
            lwi       = new QListWidgetItem(IconsetFactory::icon(QLatin1String("psi/history")).icon(), s);
            lwi->setData(FavoritesJidRole, j);
            lwi->setData(FavoritesIsBookmark, false);
            ui_.lwFavorites->addItem(lwi);
        }
        if (!recentLwi) {
            recentLwi = lwi;
        }
    }

    ui_.lwFavorites->setVisible(ui_.lwFavorites->count() > 0);
    if (ui_.lwFavorites->count() > 0) {
        ui_.lwFavorites->setFocus();
    } else {
        ui_.le_room->setFocus();
    }

    if (recentLwi && ui_.le_room->text().isEmpty()) {
        ui_.lwFavorites->setCurrentItem(recentLwi);
    }
    ui_.lwFavorites->blockSignals(false);
}

void MUCJoinDlg::pa_disconnected()
{
    cancelUniqueRoom();
    cancelHistoryLookup();
    if (ui_.busy->isActive()) {
        ui_.busy->stop();
    }
}

void MUCJoinDlg::favoritesCurrentRowChanged(int row)
{
    if (row < 0) {
        return;
    }
    QListWidgetItem *lwi = ui_.lwFavorites->currentItem();
    Jid              jid(lwi->data(FavoritesJidRole).toString());
    QString          password(lwi->data(FavoritesPasswordRole).toString());
    if (!jid.isValid() || jid.node().isEmpty()) {
        return;
    }

    setJid(jid);
    ui_.le_nick->setText(jid.resource());
    ui_.le_pass->setText(password);
}

void MUCJoinDlg::favoritesItemDoubleClicked(QListWidgetItem *lwi)
{
    Jid     jid(lwi->data(FavoritesJidRole).toString());
    QString password(lwi->data(FavoritesPasswordRole).toString());
    if (!jid.isValid() || jid.node().isEmpty()) {
        return;
    }

    setJid(jid);
    ui_.le_nick->setText(jid.resource());
    ui_.le_pass->setText(password);
    doJoin();
}

void MUCJoinDlg::requestUniqueRoom()
{
    if (!account_ || !account_->checkConnected(this) || uniqueRoom_)
        return;
    QStringList services;
    const auto  current = MucRoomAddress::parse(ui_.le_room->text()).jid;
    const auto service = current.isValid() ? Jid(current.domain()) : MucUniqueRoom::serviceAddress(ui_.le_room->text());
    if (service.isValid())
        services.append(service.domain());
    for (int i = 0; i < ui_.lwFavorites->count(); ++i) {
        const auto domain = Jid(ui_.lwFavorites->item(i)->data(FavoritesJidRole).toString()).domain();
        if (!domain.isEmpty() && !services.contains(domain))
            services.append(domain);
    }
    auto *dialog = new QInputDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(tr("Request a unique room address"));
    dialog->setLabelText(tr("Conference service"));
    dialog->setComboBoxItems(services);
    dialog->setComboBoxEditable(true);
    dialog->setOkButtonText(tr("Request"));
    connect(dialog, &QInputDialog::textValueSelected, this, [this, account = account_](const QString &text) {
        if (!account || account != account_ || !account->isConnected() || uniqueRoom_)
            return;
        const auto target = MucUniqueRoom::serviceAddress(text);
        if (!target.isValid()) {
            showError(tr("Enter a conference service domain, for example conference.example.org."));
            return;
        }
        ui_.lb_error->hide();
        setWidgetsEnabled(false);
        ui_.busy->start();
        auto *task  = new MucUniqueRoom(account->client()->rootTask(), target);
        uniqueRoom_ = task;
        connect(task, &XMPP::Task::finished, this, [this, task] {
            if (uniqueRoom_ != task)
                return;
            uniqueRoom_.clear();
            ui_.busy->stop();
            setWidgetsEnabled(true);
            if (!task->success()) {
                showError(task->unsupported() ? tr("This service does not support unique room names.")
                                              : tr("Could not obtain a unique room name from this service."));
                return;
            }
            ui_.le_pass->clear();
            setJid(task->room());
            ui_.le_nick->setFocus();
        });
        task->go(true);
    });
    dialog->open();
}

void MUCJoinDlg::cancelUniqueRoom()
{
    if (uniqueRoom_) {
        uniqueRoom_->safeDelete();
        uniqueRoom_.clear();
        ui_.busy->stop();
        setWidgetsEnabled(true);
    }
}

void MUCJoinDlg::doJoin(MucJoinReason r)
{
    if (uniqueRoom_ || historyLookup_ || !account_ || !account_->checkConnected(this))
        return;

    ui_.lb_error->clear();
    ui_.lb_error->hide();
    reason_ = r;

    const auto room = normalizeRoomAddress();
    const QString nick = ui_.le_nick->text();
    const QString pass = ui_.le_pass->text();
    if (ui_.le_room->text().trimmed().isEmpty() || nick.isEmpty()) {
        showError(tr("You must fill out the fields in order to join."));
        return;
    }

    const auto j    = room.withResource(nick);
    if (!room.isValid() || !j.isValid()) {
        showError(tr("You entered an invalid room name."));
        return;
    }

    GCMainDlg *gc = account_->findDialog<GCMainDlg *>(j.bare());
    if (gc) {
        if (gc->isHidden() && !gc->isTabbed())
            gc->ensureTabbedCorrectly();
        gc->bringToFront();
        if (gc->isInactive()) {
            // The tab belongs to this bare room JID for its entire lifetime.
            // Its own nickname is maintained separately by GCMainDlg.
            gc->reactivate();
        }
        joined();
        return;
    }

    // A new room window is created only after self-presence. Read the
    // local boundary asynchronously before sending the initial presence.
    const Jid bare(j.bare());
    auto *db = account_->edb();
    if (!ui_.ck_history->isChecked() || !db || !(db->features() & EDB::ArchiveCache)
        || !account_->mucHistoryLoggingEnabled(bare)) {
        sendJoin(j, pass, {});
        return;
    }

    setWidgetsEnabled(false);
    auto *lookup = historyLookup_ = new QTimer(this);
    lookup->setSingleShot(true);
    const auto finish = [this, lookup, j, pass](const QDateTime &last) {
        if (historyLookup_ != lookup)
            return;
        cancelHistoryLookup();
        if (account_ && account_->isConnected())
            sendJoin(j, pass, last);
    };
    // A busy database must not hold up joining a room indefinitely.
    connect(lookup, &QTimer::timeout, this, [finish] { finish({}); });
    lookup->start(1000);
    // Look past trailing protocol events without scanning the room backlog.
    db->requestLocalHistoryPage(account_->id(), bare, 0, 8, lookup, [finish, bare](const EDBResult &entries, bool ok) {
        if (!ok)
            return finish({});
        for (auto it = entries.crbegin(); it != entries.crend(); ++it) {
            if (!*it || (*it)->protocolOnly())
                continue;
            const auto event = (*it)->event();
            if (!event || event->type() != PsiEvent::Message)
                continue;
            const auto message = event.staticCast<MessageEvent>()->message().displayMessage();
            if (message.type() == Message::Type::Groupchat && message.from().compare(bare, false)
                && message.decryptionFailure() == Message::DecryptionFailure::None && message.timeStamp().isValid())
                return finish(message.timeStamp());
        }
        finish({});
    });
}

void MUCJoinDlg::cancelHistoryLookup()
{
    if (!historyLookup_)
        return;
    historyLookup_->stop();
    historyLookup_->deleteLater();
    historyLookup_ = nullptr;
    setWidgetsEnabled(true);
}

void MUCJoinDlg::sendJoin(const Jid &j, const QString &pass, const QDateTime &last)
{
    if (!account_->groupChatJoin(j.domain(), j.node(), j.resource(), pass, !ui_.ck_history->isChecked(), last)) {

        // wrap at dashes
        //  "<html>%1<br/><br/><nobr>&ndash;&nbsp;<b>%2</b>: %3</nobr><br/><nobr>&ndash;&nbsp;<b>%4</b>:
        //  %5</nobr></html>"
        //  "%1<br/><br/>-&nbsp;<b>%2</b>:&nbsp;%3<br/>-&nbsp;<b>%4</b>:&nbsp;%5"
        QString dialogMessage = QString("%1\n\n- %2: %3\n- %4: %5")
                                    .arg(tr("You are in or joining this room already!"), tr("Account"),
                                         account_->jid().bare(), tr("Room"), j.bare());

        showError(dialogMessage);
        return;
    }

    controller_->dialogUnregister(this);
    jid_ = j;
    account_->dialogRegister(this, jid_);

    setWidgetsEnabled(false);
    timer_->start();
    ui_.busy->start();
}

void MUCJoinDlg::setWidgetsEnabled(bool enabled)
{
    ui_.cb_ident->setEnabled(enabled);
    ui_.lwFavorites->setEnabled(enabled && ui_.lwFavorites->count() > 0);
    ui_.gb_info->setEnabled(enabled);
    joinButton_->setEnabled(enabled);
}

void MUCJoinDlg::joined()
{
    controller_->recentGCAdd(jid_.full());
    timer_->stop();
    ui_.busy->stop();

    nickAlreadyCompleted_ = false;
    closeDialogs(this);
    deleteLater();
    account_->addMucItem(jid_.bare());
}

void MUCJoinDlg::error(int error, const QString &str)
{
    timer_->stop();
    ui_.busy->stop();
    setWidgetsEnabled(true);

    account_->dialogUnregister(this);
    controller_->dialogRegister(this);

    if (!nickAlreadyCompleted_ && reason_ == MucAutoJoin && error == nickConflictCode) {
        nickAlreadyCompleted_ = true;
        ui_.le_nick->setText(ui_.le_nick->text() + additionalSymbol);
        doJoin(reason_);
        return;
    }

    nickAlreadyCompleted_ = false;
    showError(tr("Unable to join groupchat.\nReason: %1").arg(str));
}

void MUCJoinDlg::showError(const QString &text)
{
    ui_.lb_error->setText(text);
    ui_.lb_error->show();
    if (!isVisible())
        show();
}

XMPP::Jid MUCJoinDlg::normalizeRoomAddress()
{
    const auto room = MucRoomAddress::parse(ui_.le_room->text());
    if (!room.jid.isValid())
        return {};
    setJid(room.jid);
    if (!room.jid.resource().isEmpty())
        setNick(room.jid.resource());
    if (!room.password.isEmpty())
        setPassword(room.password);
    return room.jid;
}

void MUCJoinDlg::setJid(const Jid &mucJid) { ui_.le_room->setText(mucJid.bare()); }

void MUCJoinDlg::setNick(const QString &nick) { ui_.le_nick->setText(nick); }

void MUCJoinDlg::setPassword(const QString &password) { ui_.le_pass->setText(password); }

void MUCJoinDlg::accept() { doJoin(); }
