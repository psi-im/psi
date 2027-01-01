/*
 * statusdlg.h - dialogs for setting and reading status messages
 * Copyright (C) 2001-2002  Justin Karneges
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

#ifndef STATUSDLG_H
#define STATUSDLG_H

#include "iris/xmpp_jid.h"
#include "presetpresence.h"

#include <QDialog>
#include <QList>

class PsiAccount;
class PsiCon;
class QKeyEvent;
class UserListItem;

namespace XMPP {
class Status;
}
using namespace XMPP;

enum setStatusEnum { setStatusForAccount = 0, setStatusForJid, setStatusForJidList };

class StatusShowDlg : public QDialog {
    Q_OBJECT
public:
    StatusShowDlg(const UserListItem &);
};

class StatusSetDlg : public QDialog {
    Q_OBJECT
public:
    StatusSetDlg(PsiCon *, const Status &, bool withPriority = true);
    StatusSetDlg(PsiAccount *, const Status &, bool withPriority = true);
    ~StatusSetDlg();
    void selectPreset(const QString &name);

    void setJid(const Jid &);
    void setJidList(const QList<XMPP::Jid> &);

signals:
    void set(const XMPP::Status &, bool withPriority, bool isManualStatus, const PresetPresence &presence);
    void cancelled();
    void setJid(const Jid &, const Status &);
    void setJidList(const QList<XMPP::Jid> &, const Status &);

private slots:
    void doButton();
    void cancel();
    void reject();
    void chooseStatusPreset(int);

private:
    class Private;
    Private *d;

    void init();
};

#endif // STATUSDLG_H
