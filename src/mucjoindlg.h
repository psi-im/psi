/*
 * mucjoindlg.h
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

#ifndef MUCJOINDLG_H
#define MUCJOINDLG_H

#include "iris/xmpp_jid.h"
#include "ui_mucjoin.h"

#include <QDateTime>
#include <QDialog>
#include <QPointer>
#include <QTimer>

class MucUniqueRoom;
class PsiCon;
class PsiAccount;
class QString;

class MUCJoinDlg : public QDialog {
    Q_OBJECT

public:
    enum MucJoinReason { MucAutoJoin, MucCustomJoin };

    MUCJoinDlg(PsiCon *, PsiAccount *);
    ~MUCJoinDlg();

    void setJid(const XMPP::Jid &jid);
    void setNick(const QString &nick);
    void setPassword(const QString &password);

    void joined();
    void error(int, const QString &);

public slots:
    void done(int);
    void doJoin(MucJoinReason reason = MucCustomJoin);

    // reimplemented
    void accept();

public:
    MucJoinReason getReason() const { return reason_; }

private slots:
    void updateIdentity(PsiAccount *);
    void updateIdentityVisibility();
    void pa_disconnected();
    void favoritesCurrentRowChanged(int);
    void favoritesItemDoubleClicked(QListWidgetItem *lwi);
    void lwFavorites_customContextMenuRequested(const QPoint &pos);

private:
    Ui::MUCJoin   ui_;
    PsiCon       *controller_;
    QPointer<PsiAccount> account_;
    QPushButton  *joinButton_;
    XMPP::Jid     jid_;
    MucJoinReason reason_;
    QTimer       *timer_;
    bool          nickAlreadyCompleted_;

    QPointer<MucUniqueRoom> uniqueRoom_;
    void                    requestUniqueRoom();
    void                    cancelUniqueRoom();
    QTimer *historyLookup_ = nullptr;
    void cancelHistoryLookup();
    XMPP::Jid normalizeRoomAddress();
    void sendJoin(const XMPP::Jid &room, const QString &password, const QDateTime &last);
    void disableWidgets();
    void enableWidgets();
    void setWidgetsEnabled(bool enabled);
    void showError(const QString &text);
    void updateFavorites();
};

#endif // MUCJOINDLG_H
