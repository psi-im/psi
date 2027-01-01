/*
 * psicontactlist.cpp - general abstraction of the psi-specific contact list
 * Copyright (C) 2006  Michail Pishchagin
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

#include "contactsettings.h"
#include "psicontactlist.h"

#include "accountadddlg.h"
#include "iris/xmpp_serverinfomanager.h"
#include "psiaccount.h"
#include "psicon.h"
#include "psicontact.h"
#include "psievent.h"
#include "psioptions.h"

#include <QTimer>

/**
 * Constructs new PsiContactList. \param psi will not be PsiContactList's parent though.
 */
PsiContactList::PsiContactList(PsiCon *psi) :
    QObject(), psi_(psi), showAgents_(false), showHidden_(false), showSelf_(false), showOffline_(false),
    showAway_(true), showBusy_(true), accountsLoaded_(false), contactSortStyle_(""), deinitAccCounter_(0)
{
}

/**
 * Destroys the PsiContactList along with all PsiAccounts.
 */
PsiContactList::~PsiContactList()
{
    emit destroying();
    accountsLoaded_ = false;

    // PsiAccount calls some signals while being deleted prior to being unlinked,
    // which in result could cause calls to PsiContactList::accounts()
    QList<PsiAccount *> toDelete(accounts_);

    enabledAccounts_.clear();

    for (PsiAccount *account : toDelete)
        delete account;
}

void PsiContactList::gracefulDeinit()
{
    deinitAccCounter_ = 0;
    decltype(accounts_) loggedAccs;

    for (auto account : std::as_const(enabledAccounts_)) {
        if (account->isAvailable()) {
            deinitAccCounter_++;
            loggedAccs.append(account);
        } else if (account->isActive()) {
            account->fastLogout();
        }
    }
    if (!deinitAccCounter_) {
        emit gracefulDeinitFinished();
        return;
    }

    for (auto account : loggedAccs) {
        connect(account, &PsiAccount::disconnected, this, &PsiContactList::gracefulDeinitOnDisconnected);
        account->fastLogout();
    }
}

void PsiContactList::gracefulDeinitOnDisconnected()
{
    disconnect(reinterpret_cast<PsiAccount *>(sender()), &PsiAccount::disconnected, this,
               &PsiContactList::gracefulDeinitOnDisconnected);
    deinitAccCounter_--;
    if (!deinitAccCounter_) {
        emit gracefulDeinitFinished();
    }
}

/**
 * Returns pointer to the global Psi Controller.
 */
PsiCon *PsiContactList::psi() const { return psi_; }

/**
 * Returns list of all accounts if \param enabledOnly is false,
 * equivalent to enabledAccounts() otherwise.
 */
const QList<PsiAccount *> &PsiContactList::accounts() const { return accounts_; }

/**
 * Returns list with all enabled accounts.
 */
const QList<PsiAccount *> &PsiContactList::enabledAccounts() const { return enabledAccounts_; }

/**
 * Returns true, if there are some enabled accounts which are active.
 */
bool PsiContactList::haveActiveAccounts() const
{
    for (PsiAccount *account : enabledAccounts_)
        if (account->isActive())
            return true;
    return false;
}

bool PsiContactList::haveAvailableAccounts() const
{
    for (PsiAccount *account : enabledAccounts_)
        if (account->isAvailable())
            return true;
    return false;
}

/**
 * Returns true if enabledAccounts() list is not empty.
 */
bool PsiContactList::haveEnabledAccounts() const { return !enabledAccounts_.isEmpty(); }

/**
 * Returns true if there are some accounts that are trying to establish a connection.
 */
bool PsiContactList::haveConnectingAccounts() const
{
    for (PsiAccount *account : enabledAccounts())
        if (account->isActive() && !account->isAvailable())
            return true;

    return false;
}

/**
 * At the moment, it returns first enabled account.
 */
PsiAccount *PsiContactList::defaultAccount() const
{
    if (!enabledAccounts_.isEmpty()) {
        return enabledAccounts_.first();
    }
    return nullptr;
}

/**
 * Creates new PsiAccount based on some initial settings. This is used by AccountAddDlg.
 */
PsiAccount *PsiContactList::createAccount(const QString &name, const Jid &j, const QString &pass, bool opt_host,
                                          const QString &host, int port, UserAccount::SSLFlag ssl, QString proxyID,
                                          const QString &tlsOverrideDomain, const QByteArray &tlsOverrideCert)
{
    UserAccount acc;
    acc.name = name;

    acc.jid = j.full();
    if (!pass.isEmpty()) {
        acc.opt_pass = true;
        acc.pass     = pass;
    }

    acc.opt_host = opt_host;
    acc.host     = host;
    acc.port     = quint16(port);
    acc.ssl      = ssl;
    acc.proxyID  = proxyID;

    acc.tog_offline = showOffline();
    acc.tog_agents  = showAgents();
    acc.tog_hidden  = showHidden();
    acc.tog_self    = showSelf();

    acc.tlsOverrideCert   = tlsOverrideCert;
    acc.tlsOverrideDomain = tlsOverrideDomain;

    PsiAccount *pa = loadAccount(acc);
    pa->savePassword();

    emit saveAccounts();
    emit accountCreated(pa);

    return pa;
}

void PsiContactList::createAccount(const UserAccount &acc)
{
    PsiAccount *pa = loadAccount(acc);
    emit        saveAccounts();
    emit        accountCreated(pa);
}

/**
 * Call this to remove account completely from system.
 */
void PsiContactList::removeAccount(PsiAccount *account)
{
    emit accountRemoved(account);
    account->contactSettings()->discardAccount();
    account->deleteQueueFile();
    delete account;
    emit saveAccounts();
}

/**
 * Obsolete. Call PsiAccount::setEnabled() directly.
 */
void PsiContactList::setAccountEnabled(PsiAccount *account, bool enabled) { account->setEnabled(enabled); }

/**
 * Counts total number of unread events for all accounts.
 */
int PsiContactList::queueCount() const
{
    int total = 0;
    for (PsiAccount *account : enabledAccounts_)
        total += account->eventQueue()->count();
    return total;
}

int PsiContactList::queueContactCount() const
{
    int total = 0;
    for (PsiAccount *account : enabledAccounts_)
        total += account->eventQueue()->contactCount();
    return total;
}

/**
 * Finds account with unprocessed event of highest priority, starting with
 * non-DND accounts.
 */
PsiAccount *PsiContactList::queueLowestEventId()
{
    PsiAccount *low = nullptr;

    // first try to get event from non-dnd account
    low = tryQueueLowestEventId(false);

    // if failed, then get the event from dnd account instead
    if (!low)
        low = tryQueueLowestEventId(true);

    return low;
}

/**
 * Creates new PsiAccount from \param acc.
 */
PsiAccount *PsiContactList::loadAccount(const UserAccount &acc)
{
    emit        beginBulkContactUpdate();
    PsiAccount *pa = psi_->createAccount(acc);
    connect(pa, SIGNAL(enabledChanged()), SIGNAL(accountCountChanged()));
    emit accountAdded(pa);
    emit endBulkContactUpdate();
    return pa;
}

/**
 * Loads accounts from \param list
 */
void PsiContactList::loadAccounts(const UserAccountList &_list)
{
    UserAccountList list = _list;
    emit            beginBulkContactUpdate();
    for (const UserAccount &account : list)
        loadAccount(account);
    emit endBulkContactUpdate();

    accountsLoaded_ = true;
    emit loadedAccounts();
    emit accountCountChanged();
}

/**
 * Creates new UserAccountList from all the PsiAccounts ready for saving to disk.
 */
UserAccountList PsiContactList::getUserAccountList() const
{
    UserAccountList acc;
    for (PsiAccount *account : accounts_) {
        acc += account->userAccount();
    }
    return acc;
}

/**
 * Moves accounts from list to top. affects default account
 */
void PsiContactList::setAccountsOrder(QList<PsiAccount *> accounts)
{
    int  start    = 0;
    bool needSave = false;
    for (PsiAccount *account : accounts) {
        int index = accounts_.indexOf(account, start);
        if (index != -1) {
            accounts_.move(index, start);
            if (index != start) {
                needSave = true;
            }
            start++;
        }
    }
    if (needSave) {
        emit accountOrderChanged();
        emit saveAccounts();
    }
}

/**
 * It's called by each and every PsiAccount on its creation.
 */
void PsiContactList::link(PsiAccount *account)
{
    Q_ASSERT(!accounts_.contains(account));
    if (accounts_.contains(account))
        return;
    connect(account, SIGNAL(updatedActivity()), this, SIGNAL(accountActivityChanged()));
    connect(account->serverInfoManager(), SIGNAL(featuresChanged()), this, SIGNAL(accountFeaturesChanged()));
    connect(account, SIGNAL(queueChanged()), this, SIGNAL(queueChanged()));
    connect(account, SIGNAL(beginBulkContactUpdate()), this, SIGNAL(beginBulkContactUpdate()));
    connect(account, SIGNAL(endBulkContactUpdate()), this, SIGNAL(endBulkContactUpdate()));
    connect(account, SIGNAL(rosterRequestFinished()), this, SIGNAL(rosterRequestFinished()));
    accounts_.append(account);
    if (account->enabled())
        addEnabledAccount(account);
    connect(account, SIGNAL(enabledChanged()), SLOT(accountEnabledChanged()));
    emit accountCountChanged();
}

/**
 * It's called by each and every PsiAccount on its destruction.
 */
void PsiContactList::unlink(PsiAccount *account)
{
    Q_ASSERT(accounts_.contains(account));
    if (!accounts_.contains(account))
        return;
    disconnect(account, SIGNAL(updatedActivity()), this, SIGNAL(accountActivityChanged()));
    accounts_.removeAll(account);
    removeEnabledAccount(account);
    emit accountCountChanged();
}

/**
 * TODO
 */
bool PsiContactList::showAgents() const { return showAgents_; }

/**
 * TODO
 */
bool PsiContactList::showHidden() const { return showHidden_; }

/**
 * TODO
 */
bool PsiContactList::showSelf() const { return showSelf_; }

bool PsiContactList::showOffline() const { return showOffline_; }
bool    PsiContactList::showAway() const { return showAway_; }
bool    PsiContactList::showBusy() const { return showBusy_; }
QString PsiContactList::contactSortStyle() const { return contactSortStyle_; }

/**
 * TODO
 */
void PsiContactList::setShowAgents(bool showAgents)
{
    if (showAgents_ != showAgents) {
        showAgents_ = showAgents;
        emit showAgentsChanged(showAgents_);
    }
}

/**
 * TODO
 */
void PsiContactList::setShowHidden(bool showHidden)
{
    if (showHidden_ != showHidden) {
        showHidden_ = showHidden;
        emit showHiddenChanged(showHidden_);
    }
}

/**
 * TODO
 */
void PsiContactList::setShowSelf(bool showSelf)
{
    if (showSelf_ != showSelf) {
        showSelf_ = showSelf;
        emit showSelfChanged(showSelf_);
    }
}

void PsiContactList::setShowOffline(bool showOffline)
{
    if (showOffline_ != showOffline) {
        showOffline_ = showOffline;
        emit showOfflineChanged(showOffline_);
    }
}

void PsiContactList::setShowAway(bool showAway)
{
    if (showAway_ != showAway) {
        showAway_ = showAway;
        emit showAwayChanged(showAway_);
    }
}

void PsiContactList::setShowBusy(bool showBusy)
{
    if (showBusy_ != showBusy) {
        showBusy_ = showBusy;
        emit showBusyChanged(showBusy_);
    }
}

void PsiContactList::setContactSortStyle(QString style)
{
    if (contactSortStyle_ != style) {
        contactSortStyle_ = style;
        emit contactSortStyleChanged(contactSortStyle_);
    }
}

PsiAccount *PsiContactList::tryQueueLowestEventId(bool includeDND)
{
    PsiAccount *low       = nullptr;
    int         low_id    = 0;
    int         low_prior = EventPriorityDontCare;

    for (PsiAccount *account : std::as_const(enabledAccounts_)) {
        int n = account->eventQueue()->nextId();
        if (n == -1)
            continue;

        if (!includeDND && account->status().type() == XMPP::Status::DND)
            continue;

        int p = account->eventQueue()->peekNext()->priority();
        if (!low || (n < low_id && p == low_prior) || p > low_prior) {
            low       = account;
            low_id    = n;
            low_prior = p;
        }
    }

    return low;
}

void PsiContactList::accountEnabledChanged()
{
    PsiAccount *account = static_cast<PsiAccount *>(sender());
    if (account->enabled())
        addEnabledAccount(account);
    else
        removeEnabledAccount(account);
}

PsiAccount *PsiContactList::getAccount(const QString &id) const
{
    for (PsiAccount *account : accounts())
        if (account->id() == id)
            return account;

    return nullptr;
}

PsiAccount *PsiContactList::getAccountByJid(const XMPP::Jid &jid) const
{
    for (PsiAccount *account : accounts())
        if (account->jid().compare(jid, false))
            return account;

    return nullptr;
}

const QList<PsiContact *> &PsiContactList::contacts() const { return contacts_; }

void PsiContactList::addEnabledAccount(PsiAccount *account)
{
    if (enabledAccounts_.contains(account))
        return;

    enabledAccounts_.append(account);
    connect(account, &PsiAccount::addedContact, this, &PsiContactList::accountAddedContact);
    connect(account, &PsiAccount::removedContact, this, &PsiContactList::accountRemovedContact);

    emit beginBulkContactUpdate();
    accountAddedContact(account->selfContact());
    for (PsiContact *contact : account->contactList())
        accountAddedContact(contact);
    emit endBulkContactUpdate();
}

void PsiContactList::removeEnabledAccount(PsiAccount *account)
{
    if (!enabledAccounts_.contains(account))
        return;

    emit beginBulkContactUpdate();
    accountRemovedContact(account->selfContact());
    for (PsiContact *contact : account->contactList())
        accountRemovedContact(contact);
    emit endBulkContactUpdate();
    disconnect(account, &PsiAccount::addedContact, this, &PsiContactList::accountAddedContact);
    disconnect(account, &PsiAccount::removedContact, this, &PsiContactList::accountRemovedContact);
    enabledAccounts_.removeAll(account);
}

void PsiContactList::accountAddedContact(PsiContact *contact)
{
    Q_ASSERT(!contacts_.contains(contact));
    contacts_.append(contact);
    emit addedContact(contact);
}

void PsiContactList::accountRemovedContact(PsiContact *contact)
{
    Q_ASSERT(contacts_.contains(contact));
    contacts_.removeAll(contact);
    emit removedContact(contact);
}

bool PsiContactList::accountsLoaded() const { return accountsLoaded_; }
