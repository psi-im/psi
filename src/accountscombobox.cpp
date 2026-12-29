/*
 * accountscombobox.cpp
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

#include "accountscombobox.h"

#include "psiaccount.h"
#include "psicon.h"
#include "psicontactlist.h"

AccountsComboBox::AccountsComboBox(QWidget *parent) :
    QComboBox(parent), controller_(nullptr), account_(nullptr), onlineOnly_(false)
{
    setSizePolicy(QSizePolicy(QSizePolicy::MinimumExpanding, QSizePolicy::Fixed));
    connect(this, SIGNAL(activated(int)), this, SLOT(changeAccount()));
}

AccountsComboBox::~AccountsComboBox() { }

PsiAccount *AccountsComboBox::account() const { return account_; }

void AccountsComboBox::setAccount(PsiAccount *account)
{
    account_ = account;
    updateAccounts();
}

void AccountsComboBox::setSendingAccount(PsiAccount *account)
{
    // A disconnect must not silently move an existing draft to another identity.
    preserveSender_ = true;
    onlineOnly_     = true;
    setPlaceholderText(tr("Select an online account"));
    setAccount(account);
}

PsiCon *AccountsComboBox::controller() const { return controller_; }

void AccountsComboBox::setController(PsiCon *controller)
{
    if (controller_) {
        disconnect(controller_, SIGNAL(accountCountChanged()), this, SLOT(updateAccounts()));
        disconnect(controller_, SIGNAL(accountActivityChanged()), this, SLOT(updateAccounts()));
    }

    controller_ = controller;

    if (controller_) {
        connect(controller_, SIGNAL(accountCountChanged()), this, SLOT(updateAccounts()));
        connect(controller_, SIGNAL(accountActivityChanged()), this, SLOT(updateAccounts()));
        if (controller_->contactList()->haveEnabledAccounts()) {
            setAccount(controller_->contactList()->enabledAccounts().first());
        }
    }

    updateAccounts();
}

bool AccountsComboBox::onlineOnly() const { return onlineOnly_; }

void AccountsComboBox::setOnlineOnly(bool onlineOnly)
{
    onlineOnly_ = onlineOnly;
    updateAccounts();
}

void AccountsComboBox::changeAccount()
{
    if (!controller_ || currentIndex() < 0)
        return;
    auto *selected = controller_->contactList()->getAccount(currentData().toString());
    if (!selected || !accounts().contains(selected)) {
        updateAccounts();
        return;
    }
    account_ = selected;
    emit activated(account_);
    if (preserveSender_)
        emit senderAvailable(true);
}

void AccountsComboBox::updateAccounts()
{
    clear();
    const auto accs = accounts();
    for (PsiAccount *account : accs)
        addItem(account->nameWithJid(), account->id());

    if (preserveSender_) {
        // Preserve the user's choice across reconnects, but not account removal.
        if (account_ && (!controller_ || !controller_->contactList()->accounts().contains(account_))) {
            account_ = nullptr;
            setCurrentIndex(-1);
            emit senderAvailable(false);
            emit activated(nullptr);
            return;
        }
        setCurrentIndex(accs.indexOf(account_));
        emit senderAvailable(currentIndex() >= 0);
        return;
    }
    if (!accs.contains(account_)) {
        account_ = accs.value(0);
        emit activated(account_);
    }
    setCurrentIndex(accs.indexOf(account_));
}

QList<PsiAccount *> AccountsComboBox::accounts() const
{
    QList<PsiAccount *> result;
    if (controller_) {
        for (PsiAccount *account : controller_->contactList()->enabledAccounts())
            if (!onlineOnly_ || account->isAvailable())
                result << account;
    }

    return result;
}
