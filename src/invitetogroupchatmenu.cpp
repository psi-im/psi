/*
 * invitetogroupchatmenu.cpp - invite to groupchat context menu option
 * Copyright (C) 2008-2010  Yandex LLC (Michail Pishchagin)
 *
 * This file is part of the WhoerIM project.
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

#include "invitetogroupchatmenu.h"

#include "psiaccount.h"
#include "psicon.h"
#include "psicontact.h"
#include "psicontactlist.h"

#include <QPointer>
#include <utility>

InviteToGroupChatMenu::InviteToGroupChatMenu(QWidget *parent) : QMenu(parent) { }

void InviteToGroupChatMenu::updateMenu(PsiContact *contact)
{
    if (isVisible())
        return;
    Q_ASSERT(contact);
    clear();
    auto *primary = contact->account();
    auto addRooms = [this](PsiAccount *account, QMenu *menu) {
        auto rooms = account->groupchats();
        rooms.sort(Qt::CaseInsensitive);
        for (const auto &room : std::as_const(rooms)) {
            auto *action = menu->addAction(QString(room).replace('&', "&&"));
            connect(action, &QAction::triggered, this, [this, sender = QPointer<PsiAccount>(account), room] {
                if (sender && sender->isAvailable() && sender->groupchats().contains(room))
                    emit inviteToGroupchat(sender.data(), room);
            });
        }
    };
    if (!primary->isAvailable())
        return;
    addRooms(primary, this);
    bool separate = !isEmpty();
    for (auto *account : primary->psi()->contactList()->enabledAccounts()) {
        if (account == primary || !account->isAvailable() || account->groupchats().isEmpty())
            continue;
        if (separate) {
            addSeparator();
            separate = false;
        }
        addRooms(account, addMenu(account->nameWithJid().replace('&', "&&")));
    }
}
