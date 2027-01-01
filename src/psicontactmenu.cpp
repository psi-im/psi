/*
 * psicontactmenu.cpp - a PsiContact context menu
 * Copyright (C) 2008-2010  Yandex LLC (Michail Pishchagin)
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

#include "avatars.h"
#include "avcall/avcall.h"
#include "avcall/mediadevicewatcher.h"
#include "bookmarkmanager.h"
#include "contactlistmodel.h"
#include "contactsettings.h"
#include <QActionGroup>
#include "groupchatdlg.h"
#include "iconaction.h"
#include "iconset.h"
#include "invitetogroupchatmenu.h"
#include "iris/xmpp_tasks.h"
#include "pluginmanager.h"
#include "psiaccount.h"
#include "psicon.h"
#include "psicontact.h"
#include "psicontactmenu_p.h"
#include "psioptions.h"
#include "psiprivacymanager.h"
#include "shortcutmanager.h"
#include "userlist.h"

#include <QApplication>
#include <QClipboard>
#include <QCursor>
#include <QFileDialog>
#include <QInputDialog>
#include <QMessageBox>
#include <QPointer>
#include <QWidgetAction>

//----------------------------------------------------------------------------
// GroupMenu
//----------------------------------------------------------------------------

//----------------------------------------------------------------------------
// PsiContactMenu::Private
//----------------------------------------------------------------------------

PsiContactMenu::Private::Private(PsiContactMenu *menu, PsiContact *_contact) :
    QObject(nullptr), contact_(_contact), menu_(menu), authMenu_(nullptr)
{
    Jid jid = _contact->jid();
    menu->setLabelTitle(_contact->isPrivate() ? jid.full() : jid.bare());
    connect(menu, SIGNAL(aboutToShow()), SLOT(updateActions()));

    connect(contact_, SIGNAL(updated()), SLOT(updateActions()));

    renameAction_ = new QAction(tr("Re&name"), this);
    renameAction_->setShortcuts(menu->shortcuts("contactlist.rename"));
    connect(renameAction_, SIGNAL(triggered()), this, SLOT(rename()));

    removeAction_ = new IconAction(tr("&Remove"), this, "psi/remove");
    removeAction_->setShortcuts(ShortcutManager::instance()->shortcuts("contactlist.delete"));
    connect(removeAction_, SIGNAL(triggered()), SLOT(removeContact()));

    addAuthAction_ = new IconAction(tr("Add/Authorize to Contact List"), this, "psi/addContact");
    connect(addAuthAction_, SIGNAL(triggered()), SLOT(addAuth()));

    transportLogonAction_ = new IconAction(tr("&Log On"), this, "");
    connect(transportLogonAction_, SIGNAL(triggered()), SLOT(transportLogon()));
    transportLogonAction_->setShortcuts(ShortcutManager::instance()->shortcuts("contactlist.login-transport"));

    transportLogoffAction_ = new IconAction(tr("Log &Off"), this, "");
    connect(transportLogoffAction_, SIGNAL(triggered()), SLOT(transportLogoff()));

    receiveIncomingEventAction_ = new IconAction(tr("&Receive Incoming Event"), this, "");
    connect(receiveIncomingEventAction_, SIGNAL(triggered()), SLOT(receiveIncomingEvent()));
    receiveIncomingEventAction_->setShortcuts(ShortcutManager::instance()->shortcuts("contactlist.event"));

    clearEventsAction_ = new QAction(tr("Clear Pending Events…"), this);
    connect(clearEventsAction_, &QAction::triggered, this, [this]() {
        if (!contact_)
            return;
        QPointer<PsiAccount> account = contact_->account();
        const auto jid = contact_->jid();
        const auto question = tr("Clear all pending events for %1?").arg(jid.full().toHtmlEscaped());
        if (QMessageBox::question(nullptr, tr("Clear Pending Events"), question, QMessageBox::Yes | QMessageBox::No,
                                  QMessageBox::No) == QMessageBox::Yes && account)
            account->clearContactEvents(jid);
    });

    sendMessageAction_ = new IconAction(tr("Send &Message"), this, "psi/sendMessage");
    connect(sendMessageAction_, SIGNAL(triggered()), SLOT(sendMessage()));
    sendMessageAction_->setShortcuts(ShortcutManager::instance()->shortcuts("contactlist.message"));

    openChatAction_ = new IconAction(tr("Open &Chat Window"), this, "psi/start-chat");
    connect(openChatAction_, SIGNAL(triggered()), SLOT(openChat()));
    openChatAction_->setShortcuts(ShortcutManager::instance()->shortcuts("contactlist.chat"));

    voiceCallAction_ = new IconAction(tr("Voice Call"), this, "psi/avcall");
    connect(voiceCallAction_, SIGNAL(triggered()), SLOT(voiceCall()));

    sendFileAction_ = new IconAction(tr("Send &File"), this, "psi/upload");
    connect(sendFileAction_, SIGNAL(triggered()), SLOT(sendFile()));

    authResendAction_ = new IconAction(tr("Re&send Authorization To"), this, "");
    connect(authResendAction_, SIGNAL(triggered()), SLOT(authResend()));

    authRerequestAction_ = new IconAction(tr("Re&request Authorization From"), this, "");
    connect(authRerequestAction_, SIGNAL(triggered()), SLOT(authRerequest()));

    authRemoveAction_ = new IconAction(tr("Re&move Authorization From"), this, "");
    connect(authRemoveAction_, SIGNAL(triggered()), SLOT(authRemove()));

    customStatusAction_ = new IconAction(tr("Sen&d Status"), this, "psi/action_direct_presence");
    connect(customStatusAction_, SIGNAL(triggered()), SLOT(customStatus()));

    pictureAssignAction_ = new IconAction(tr("&Assign Custom Picture"), this, "");
    connect(pictureAssignAction_, SIGNAL(triggered()), SLOT(pictureAssign()));
    pictureAssignAction_->setShortcuts(ShortcutManager::instance()->shortcuts("contactlist.assign-custom-avatar"));

    pictureClearAction_ = new IconAction(tr("&Clear Custom Picture"), this, "");
    connect(pictureClearAction_, SIGNAL(triggered()), SLOT(pictureClear()));
    pictureClearAction_->setShortcuts(ShortcutManager::instance()->shortcuts("contactlist.clear-custom-avatar"));

    vcardAction_ = new IconAction(tr("User &Info"), this, "psi/vCard");
    connect(vcardAction_, SIGNAL(triggered()), SLOT(vcard()));
    vcardAction_->setShortcuts(ShortcutManager::instance()->shortcuts("common.user-info"));

    historyAction_ = new IconAction(tr("&History"), this, "psi/history");
    connect(historyAction_, SIGNAL(triggered()), SLOT(history()));
    historyAction_->setShortcuts(ShortcutManager::instance()->shortcuts("common.history"));

    inviteToGroupchatMenu_ = new InviteToGroupChatMenu(menu_);
    inviteToGroupchatMenu_->setTitle(tr("In&vite To"));
    inviteToGroupchatMenu_->setIcon(IconsetFactory::icon("psi/groupChat").icon());
    connect(inviteToGroupchatMenu_, SIGNAL(inviteToGroupchat(PsiAccount *, QString)),
            SLOT(inviteToGroupchat(PsiAccount *, QString)));

    groupMenu_ = new GroupMenu(menu_);
    groupMenu_->setTitle(tr("&Group"));
    connect(groupMenu_, SIGNAL(groupActivated(QString)), SLOT(setContactGroup(QString)));

    sendMessageToMenu_ = new ResourceMenu(tr("Send Message T&o"), contact_, menu_);
    connect(sendMessageToMenu_, SIGNAL(resourceActivated(PsiContact *, const XMPP::Jid &)),
            SLOT(sendMessageTo(PsiContact *, const XMPP::Jid &)));

    voiceCallToMenu_ = new ResourceMenu(tr("Call &To"), contact_, menu_);
    connect(voiceCallToMenu_, SIGNAL(resourceActivated(PsiContact *, const XMPP::Jid &)),
            SLOT(voiceCallTo(PsiContact *, const XMPP::Jid &)));

    openChatToMenu_ = new ResourceMenu(tr("Open Chat &To"), contact_, menu_);
    connect(openChatToMenu_, SIGNAL(resourceActivated(PsiContact *, const XMPP::Jid &)),
            SLOT(openChatTo(PsiContact *, const XMPP::Jid &)));

    executeCommandMenu_ = new ResourceMenu(tr("E&xecute Command"), contact_, menu_);
    connect(executeCommandMenu_, SIGNAL(resourceActivated(PsiContact *, const XMPP::Jid &)),
            SLOT(executeCommand(PsiContact *, const XMPP::Jid &)));

    activeChatsMenu_ = new ResourceMenu(tr("&Active Chats"), contact_, menu_);
    activeChatsMenu_->setActiveChatsMode(true);
    connect(activeChatsMenu_, SIGNAL(resourceActivated(PsiContact *, const XMPP::Jid &)),
            SLOT(openActiveChat(PsiContact *, const XMPP::Jid &)));

    mucHideAction_ = new IconAction(tr("Hide"), this, "psi/action_muc_hide");
    connect(mucHideAction_, SIGNAL(triggered()), SLOT(mucHide()));
    mucHideAction_->setShortcuts(ShortcutManager::instance()->shortcuts("common.hide"));

    mucShowAction_ = new IconAction(tr("Show"), this, "psi/action_muc_show");
    connect(mucShowAction_, SIGNAL(triggered()), SLOT(mucShow()));
    mucShowAction_->setShortcuts(ShortcutManager::instance()->shortcuts("contactlist.chat"));

    mucLeaveAction_ = new IconAction(tr("Leave"), this, "psi/action_muc_leave");
    connect(mucLeaveAction_, SIGNAL(triggered()), SLOT(mucLeave()));
    mucLeaveAction_->setShortcuts(ShortcutManager::instance()->shortcuts("common.close"));

    blockAction_ = new IconAction(tr("Block"), "psi/stop", tr("Block"), 0, this, nullptr, true);
    connect(blockAction_, SIGNAL(triggered(bool)), SLOT(block(bool)));

    visibleAction_ = new IconAction(tr("Always Visible"), "psi/eye", tr("Always Visible"), 0, this, nullptr, true);
    connect(visibleAction_, SIGNAL(triggered(bool)), SLOT(setAlwaysVisible(bool)));

    _copyUserJid = new IconAction(tr("Copy User JID"), "", tr("Copy User JID"), 0, this);
    connect(_copyUserJid, SIGNAL(triggered(bool)), SLOT(copyJid()));

    _copyMucJid = new IconAction(tr("Copy Groupchat JID"), "", tr("Copy Groupchat JID"), 0, this);
    connect(_copyMucJid, SIGNAL(triggered(bool)), SLOT(copyJid()));

    mucBookmarkAction_ = new QAction(this);
    connect(mucBookmarkAction_, &QAction::triggered, this, [this] {
        if (contact_) {
            if (auto *gc = contact_->account()->findDialog<GCMainDlg *>(contact_->jid()))
                gc->doBookmarkAt(QCursor::pos());
        }
    });

    auto *showLog = new IconAction(tr("Show XMPP Log"), this, "psi/xml");
    connect(showLog, &QAction::triggered, this, [this] {
        if (!contact_ || !contact_->account())
            return;
        const auto address = contact_->jid();
        contact_->account()->showXmlConsole(contact_->isPrivate() ? address.full() : address.bare());
    });

    if (!contact_->isConference()) {
        menu_->addAction(addAuthAction_);
        menu_->addAction(transportLogonAction_);
        menu_->addAction(transportLogoffAction_);
        _separator1 = menu_->addSeparator();

        menu_->addAction(receiveIncomingEventAction_);
        menu_->addAction(clearEventsAction_);
        _separator2 = menu_->addSeparator();

        msgMenu_ = menu_->addMenu(IconsetFactory::icon("psi/sendMessage").icon(), tr("Send &Message"));
        msgMenu_->addAction(sendMessageAction_);
        msgMenu_->addMenu(sendMessageToMenu_);
        msgMenu_->addAction(openChatAction_);
        msgMenu_->addMenu(openChatToMenu_);
        menu_->addAction(sendFileAction_);
        menu_->addAction(voiceCallAction_);
        menu_->addSeparator();

        menu_->addAction(vcardAction_);
        menu_->addAction(historyAction_);
        if (!contact_->isPrivate()) {
            using Policy = ContactSettings::History;
            auto *history = menu_->addMenu(tr("Save chat history"));
            auto *choices = new QActionGroup(history);
            const auto add = [this, history, choices](const QString &text, Policy policy) {
                auto *action = history->addAction(text);
                action->setCheckable(true);
                choices->addAction(action);
                connect(history, &QMenu::aboutToShow, this, [this, action, policy] {
                    if (contact_ && contact_->account())
                        action->setChecked(contact_->account()->contactSettings()->history(contact_->jid().bare()) == policy);
                });
                connect(action, &QAction::triggered, this, [this, policy] {
                    if (contact_ && contact_->account() && !contact_->isPrivate())
                        contact_->account()->contactSettings()->setHistory(contact_->jid().bare(), policy);
                });
            };
            add(tr("Use account setting"), Policy::Default);
            add(tr("Always"), Policy::Always);
            add(tr("Never (also request no server archiving)"), Policy::Never);
        }
        menu_->addSeparator();

        menu_->addAction(renameAction_);
        menu_->addAction(removeAction_);
        menu_->addMenu(groupMenu_);
        menu_->addSeparator();

        menu_->addAction(blockAction_);
        menu_->addSeparator();

        const UserListItem &item = contact_->userListItem();

        switch (item.subscription().type()) {
        case Subscription::From:
            menu_->addAction(authRerequestAction_);
            authRerequestAction_->setIcon(IconsetFactory::icon("psi/events").icon());
            break;

        case Subscription::To:
            menu_->addAction(authResendAction_);
            authResendAction_->setIcon(IconsetFactory::icon("psi/events").icon());
            break;

        case Subscription::None:
            authMenu_ = menu_->addMenu(tr("&Authorization"));
            authMenu_->setIcon(IconsetFactory::icon("psi/events").icon());
            authMenu_->addAction(authResendAction_);
            authMenu_->addAction(authRerequestAction_);
            break;

        default:
            break;
        }

        pictureMenu_ = menu_->addMenu(tr("&Picture"));
        pictureMenu_->addAction(pictureAssignAction_);
        pictureMenu_->addAction(pictureClearAction_);

        menu_->addSeparator();
        menu_->addMenu(inviteToGroupchatMenu_);
        menu_->addMenu(executeCommandMenu_);
        menu_->addMenu(activeChatsMenu_);

        menu_->addSeparator();

        _advancedMenu = menu_->addMenu(tr("Advanc&ed"));
        _advancedMenu->addAction(_copyUserJid);
        _advancedMenu->addAction(showLog);
        _advancedMenu->addAction(customStatusAction_);
        _advancedMenu->addAction(visibleAction_);
        _advancedMenu->addAction(authRemoveAction_);
        _advancedMenu->addMenu(voiceCallToMenu_);

#ifdef PSI_PLUGINS
        PluginManager::instance()->addContactMenu(_advancedMenu, contact_->account(), contact_->jid().full());
#endif

        updateActions();
    } else {
        vcardAction_->setText(tr("Room Profile"));
        menu_->addAction(mucHideAction_);
        menu_->addAction(mucShowAction_);
        menu_->addAction(mucLeaveAction_);
        menu_->addSeparator();
        menu_->addAction(vcardAction_);
        menu_->addAction(mucBookmarkAction_);
        if (auto *gc = contact_->account()->findDialog<GCMainDlg *>(contact_->jid())) {
            menu_->addAction(gc->inviteAction());
            menu_->addAction(gc->setTopicAction());
            menu_->addAction(gc->configureRoomAction());
        }
        menu_->addAction(customStatusAction_);
        menu_->addAction(_copyMucJid);
        menu_->addAction(showLog);
    }
    // All actions must exist before an asynchronous readiness update can run.
    connect(MediaDeviceWatcher::instance(), &MediaDeviceWatcher::capabilitiesChanged, this,
            &PsiContactMenu::Private::updateActions);
}

void PsiContactMenu::Private::updateActions()
{
    if (!contact_)
        return;

    if (contact_->isConference()) {
        auto bm = contact_->account()->bookmarkManager();
        const bool saved = bm->isAvailable() && bm->isBookmarked(contact_->jid());
        mucBookmarkAction_->setVisible(bm->isAvailable());
        mucBookmarkAction_->setText(saved ? tr("Edit Bookmark") : tr("Add To Bookmarks"));
        mucBookmarkAction_->setIcon(IconsetFactory::icon(saved ? "psi/bookmarks" : "psi/bookmark_add").icon());
        updateBlockActionState();
        return;
    }

    inviteToGroupchatMenu_->updateMenu(contact_);
    groupMenu_->updateMenu(contact_);

    addAuthAction_->setVisible(contact_->canAddToRsoter());
    addAuthAction_->setEnabled(contact_->account()->isAvailable());
    customStatusAction_->setEnabled(contact_->account()->isAvailable() && !contact_->isPrivate());

    receiveIncomingEventAction_->setVisible(contact_->alerting());
    clearEventsAction_->setVisible(contact_->alerting());
    _separator2->setVisible(contact_->alerting());

    const bool singleMessages = PsiOptions::singleMessagesEnabled();
    msgMenu_->setTitle(singleMessages ? tr("Send &Message") : tr("Open &Chat"));
    msgMenu_->setIcon(IconsetFactory::icon(singleMessages ? "psi/sendMessage" : "psi/start-chat").icon());
    sendMessageAction_->setVisible(singleMessages);
    sendMessageToMenu_->menuAction()->setVisible(false);
    sendMessageAction_->setEnabled(contact_->account()->isAvailable());
    sendMessageToMenu_->setEnabled(!sendMessageToMenu_->isEmpty());
    openChatToMenu_->setEnabled(!openChatToMenu_->isEmpty());
    if (contact_->account()->isAvailable() && executeCommandMenu_->isEmpty()
        && contact_->status().type() == Status::Offline)
        executeCommandMenu_->addResource(XMPP::Status::Offline, "");
    executeCommandMenu_->setEnabled(!executeCommandMenu_->isEmpty());
    activeChatsMenu_->setEnabled(!activeChatsMenu_->isEmpty());
    activeChatsMenu_->menuAction()->setVisible(
        PsiOptions::instance()->getOption("options.ui.menu.contact.active-chats").toBool());
    // One action starts calls and whiteboards: the phone when media can be used, otherwise the whiteboard.
    const bool callMedia = contact_->account()->callUsesMedia(contact_->jid());
    voiceCallAction_->setPsiIcon(callMedia ? QStringLiteral("psi/avcall") : QStringLiteral("psi/whiteboard"));
    voiceCallAction_->setText(callMedia ? tr("Voice Call") : tr("&Whiteboard"));
    voiceCallAction_->setVisible(
        !contact_->isAgent() && (AvCallManager::isSupported() || contact_->account()->canWhiteboard(contact_->jid())));
    voiceCallAction_->setEnabled(contact_->account()->isAvailable());
    voiceCallToMenu_->menuAction()->setVisible(voiceCallAction_->isVisible());
    voiceCallToMenu_->setEnabled(contact_->account()->isAvailable() && !voiceCallToMenu_->isEmpty());
    sendFileAction_->setVisible(!contact_->isAgent());
    sendFileAction_->setEnabled(contact_->account()->isAvailable());
    inviteToGroupchatMenu_->setEnabled(!inviteToGroupchatMenu_->isEmpty() && contact_->account()->isAvailable());
    renameAction_->setVisible(!PsiOptions::instance()->getOption("options.ui.contactlist.lockdown-roster").toBool());
    renameAction_->setEnabled(contact_->isEditable());
    if (contact_->isAgent()) {
        groupMenu_->menuAction()->setVisible(false);
    }
    groupMenu_->setEnabled(contact_->isEditable() && contact_->isDragEnabled());
    transportLogonAction_->setVisible(contact_->isAgent());
    transportLogonAction_->setEnabled(contact_->account()->isAvailable()
                                      && contact_->status().type() == XMPP::Status::Offline);
    transportLogoffAction_->setVisible(contact_->isAgent());
    transportLogoffAction_->setEnabled(contact_->account()->isAvailable()
                                       && contact_->status().type() != XMPP::Status::Offline);
    _separator1->setVisible(transportLogonAction_->isVisible() || addAuthAction_->isVisible()
                            || transportLogoffAction_->isVisible());

    bool showAuth = !(PsiOptions::instance()->getOption("options.ui.contactlist.lockdown-roster").toBool()
                      || !contact_->inList());

    if (authMenu_) {
        authMenu_->menuAction()->setVisible(showAuth);
        authMenu_->setEnabled(contact_->account()->isAvailable());
    }

    authResendAction_->setVisible(showAuth);
    authResendAction_->setEnabled(contact_->account()->isAvailable());

    authRerequestAction_->setVisible(showAuth);
    authRerequestAction_->setEnabled(contact_->account()->isAvailable());

    authRemoveAction_->setVisible(showAuth);
    authRemoveAction_->setEnabled(contact_->account()->isAvailable());

    updateBlockActionState();
    visibleAction_->setChecked(contact_->isAlwaysVisible());
    removeAction_->setVisible(!PsiOptions::instance()->getOption("options.ui.contactlist.lockdown-roster").toBool()
                              && !contact_->isSelf());
    removeAction_->setEnabled(contact_->removeAvailable());
    if (!PsiOptions::instance()->getOption("options.ui.menu.contact.custom-picture").toBool()) {
        pictureMenu_->menuAction()->setVisible(false);
    }
    if (contact_->account()->isServerless()) {
        addAuthAction_->setVisible(false);
        renameAction_->setVisible(false);
        removeAction_->setVisible(false);
        customStatusAction_->setVisible(false);
        groupMenu_->menuAction()->setVisible(false);
        inviteToGroupchatMenu_->menuAction()->setVisible(false);
        if (authMenu_)
            authMenu_->menuAction()->setVisible(false);
        authResendAction_->setVisible(false);
        authRerequestAction_->setVisible(false);
        authRemoveAction_->setVisible(false);
        blockAction_->setVisible(false);
    }
}

void PsiContactMenu::Private::mucHide()
{
    GCMainDlg *gc = contact_->account()->findDialog<GCMainDlg *>(contact_->jid());
    if (gc && (gc->isTabbed() || !gc->isHidden()))
        gc->hideTab();
}

void PsiContactMenu::Private::mucShow()
{
    GCMainDlg *gc = contact_->account()->findDialog<GCMainDlg *>(contact_->jid());
    if (gc) {
        gc->ensureTabbedCorrectly();
        gc->bringToFront();
    }
}

void PsiContactMenu::Private::mucLeave()
{
    GCMainDlg *gc = contact_->account()->findDialog<GCMainDlg *>(contact_->jid());
    if (gc)
        gc->leave();
}

void PsiContactMenu::Private::rename()
{
    if (!contact_)
        return;

    menu_->model()->renameSelectedItem();
}

void PsiContactMenu::Private::addContact() { emit menu_->addSelection(); }

void PsiContactMenu::Private::removeContact() { emit menu_->removeSelection(); }

void PsiContactMenu::Private::inviteToGroupchat(PsiAccount *account, QString groupchat)
{
    if (!contact_)
        return;
    account->actionInvite(contact_->jid(), groupchat);
    QMessageBox::information(nullptr, tr("Invitation"),
                             tr("Sent groupchat invitation to <b>%1</b>.").arg(contact_->name().toHtmlEscaped()));
}

void PsiContactMenu::Private::setContactGroup(QString group)
{
    if (!contact_)
        return;
    contact_->setGroups(QStringList() << group);
}

void PsiContactMenu::Private::block(bool)
{
    if (!contact_)
        return;

    contact_->toggleBlockedStateConfirmation();
}

void PsiContactMenu::Private::setAlwaysVisible(bool visible)
{
    if (!contact_)
        return;

    contact_->setAlwaysVisible(visible);
}

void PsiContactMenu::Private::addAuth()
{
    if (!contact_)
        return;

    auto j = contact_->realJid().withResource(QString());
    if (contact_->inList())
        contact_->account()->actionAuth(j);
    else
        contact_->account()->actionAdd(j);

    QMessageBox::information(nullptr, tr("Add"),
                             tr("Added/Authorized <b>%1</b> to the contact list.").arg(contact_->name().toHtmlEscaped()));
}

void PsiContactMenu::Private::receiveIncomingEvent()
{
    if (!contact_)
        return;
    contact_->account()->actionRecvEvent(contact_->jid());
}

void PsiContactMenu::Private::sendMessage()
{
    if (!contact_)
        return;
    contact_->account()->actionSendMessage(contact_->jid());
}

void PsiContactMenu::Private::openChat()
{
    if (!contact_)
        return;
    contact_->account()->actionOpenChat(contact_->jid());
}

void PsiContactMenu::Private::voiceCall()
{
    if (!contact_)
        return;
    contact_->account()->actionVoice(contact_->jid());
}

void PsiContactMenu::Private::voiceCallTo(PsiContact *, const XMPP::Jid &jid)
{
    if (!contact_)
        return;
    contact_->account()->actionVoiceSpecific(jid);
}

void PsiContactMenu::Private::sendFile()
{
    if (!contact_)
        return;
    contact_->account()->sendFiles(contact_->jid());
}

void PsiContactMenu::Private::transportLogon()
{
    if (!contact_)
        return;
    contact_->account()->actionAgentSetStatus(contact_->jid(), contact_->account()->status());
}

void PsiContactMenu::Private::transportLogoff()
{
    if (!contact_)
        return;
    contact_->account()->actionAgentSetStatus(contact_->jid(), XMPP::Status::Offline);
}

void PsiContactMenu::Private::authResend()
{
    if (!contact_)
        return;
    contact_->account()->actionAuth(contact_->jid());
    QMessageBox::information(nullptr, tr("Authorize"), tr("Sent authorization to <b>%1</b>.").arg(contact_->name().toHtmlEscaped()));
}

void PsiContactMenu::Private::authRerequest()
{
    if (!contact_)
        return;
    contact_->account()->actionAuthRequest(contact_->jid());
    QMessageBox::information(nullptr, tr("Authorize"),
                             tr("Rerequested authorization from <b>%1</b>.").arg(contact_->name().toHtmlEscaped()));
}

void PsiContactMenu::Private::authRemove()
{
    if (!contact_)
        return;

    int n = QMessageBox::information(
        nullptr, tr("Remove"),
        tr("Are you sure you want to remove authorization from <b>%1</b>?").arg(contact_->name().toHtmlEscaped()),
        QMessageBox::Yes | QMessageBox::No);

    if (n == 0)
        contact_->account()->actionAuthRemove(contact_->jid());
}

void PsiContactMenu::Private::customStatus()
{
    if (!contact_)
        return;

    contact_->account()->actionSendStatus(contact_->jid());
}

void PsiContactMenu::Private::pictureAssign()
{
    if (!contact_)
        return;
    QString file
        = QFileDialog::getOpenFileName(nullptr, tr("Choose an Image"), "", tr("All files (*.png *.jpg *.gif)"));
    if (!file.isNull()) {
        contact_->account()->avatarFactory()->importManualAvatar(contact_->jid(), file);
    }
}

void PsiContactMenu::Private::pictureClear()
{
    if (!contact_)
        return;
    contact_->account()->avatarFactory()->removeManualAvatar(contact_->jid());
}

void PsiContactMenu::Private::pgpAssignKey()
{
    if (!contact_)
        return;
    contact_->account()->actionAssignPgpKey(contact_->jid());
}

void PsiContactMenu::Private::pgpUnassignKey()
{
    if (!contact_)
        return;
    contact_->account()->actionUnassignPgpKey(contact_->jid());
}

void PsiContactMenu::Private::vcard()
{
    if (!contact_)
        return;
    contact_->account()->actionInfo(contact_->jid());
}

void PsiContactMenu::Private::history()
{
    if (!contact_)
        return;
    contact_->account()->actionHistory(contact_->jid());
}

void PsiContactMenu::Private::sendMessageTo(PsiContact *, const XMPP::Jid &jid)
{
    if (!contact_)
        return;

    contact_->account()->actionSendMessage(jid);
}

void PsiContactMenu::Private::openChatTo(PsiContact *, const XMPP::Jid &jid)
{
    if (!contact_)
        return;

    contact_->account()->actionOpenChatSpecific(jid);
}

void PsiContactMenu::Private::executeCommand(PsiContact *, const XMPP::Jid &jid)
{
    if (!contact_)
        return;

    contact_->account()->actionExecuteCommandSpecific(jid);
}

void PsiContactMenu::Private::openActiveChat(PsiContact *, const XMPP::Jid &jid)
{
    if (!contact_)
        return;

    contact_->account()->actionOpenChatSpecific(jid);
}

void PsiContactMenu::Private::copyJid()
{
    if (contact_)
        qApp->clipboard()->setText(contact_->isPrivate() ? contact_->jid().full() : contact_->jid().bare());
}

void PsiContactMenu::Private::updateBlockActionState()
{
    if (!contact_)
        return;
    blockAction_->setVisible(!(contact_->isPrivate() /* || contact_->isAgent()*/ || contact_->isSelf()));
    blockAction_->setEnabled(
        contact_->account()->isAvailable()
        && dynamic_cast<PsiPrivacyManager *>(contact_->account()->privacyManager())->isAvailable());
    blockAction_->setChecked(contact_->isBlocked());
    blockAction_->setText(blockAction_->isChecked() ? tr("Unblock") : tr("Block"));
}

PsiContactMenu::PsiContactMenu(PsiContact *contact, ContactListModel *model) : ContactListItemMenu(nullptr, model)
//    : ContactListItemMenu(contact, model)
{
    d = new Private(this, contact);
}

PsiContactMenu::~PsiContactMenu() { delete d; }

QList<QAction *> PsiContactMenu::availableActions() const
{
    QList<QAction *> result;
    const auto      &acts = ContactListItemMenu::availableActions();
    for (QAction *a : acts) {
        // if (a != d->removeAction_)
        result << a;
    }
    return result;
}
