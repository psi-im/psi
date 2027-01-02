/*
 * chatdlg.cpp - dialog for handling chats
 * Copyright (C) 2001-2007  Justin Karneges, Michail Pishchagin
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

#include "chatdlg.h"
#include "chatmessagecontent.h"
#include "chateditproxy.h"
#include "contactsettings.h"
#include "rtt/rttsharing.h"
#include "rtt/rttsendqueue.h"

#include "avatars.h"
#include "eventdb.h"
#include "filesharedlg.h"
#include "filesharingmanager.h"
#include "filesharingpublication.h"
#include "iconaction.h"
#include "iconselect.h"
#include "jidutil.h"
#include "messagefileshares.h"
#include "messageforward.h"
#include "pgputil.h"
#include "widgets/MamChatWidget.h"
#ifdef PSI_PLUGINS
#include "pluginmanager.h"
#endif
#include "iris/xmpp_caps.h"
#include "iris/xmpp_client.h"
#include "iris/xmpp_forwarding.h"
#include "iris/xmpp_htmlelement.h"
#include "iris/xmpp_message.h"
#include "psiaccount.h"
#include "psichatdlg.h"
#include "psicontactlist.h"
#include "psiencryptioncontroller.h"
#include "psiiconset.h"
#include "psioptions.h"
#include "psirichtext.h"
#include "shortcutmanager.h"
#include "tabdlg.h"
#include "textutil.h"
#include "userlist.h"

#include <QDateTime>
#include <QKeyEvent>
#include <QLoggingCategory>
#include <QMessageBox>
#include <QMimeData>
#include <QScopedValueRollback>
#include <QTimer>
#include <Qt>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

Q_DECLARE_LOGGING_CATEGORY(rttDeliveryLog)

static const QString geometryOption = "options.ui.chat.size";

ChatDlg *ChatDlg::create(const Jid &jid, PsiAccount *account, TabManager *tabManager)
{
    ChatDlg *chat = new PsiChatDlg(jid, account, tabManager);
    chat->init();
    return chat;
}

ChatDlg::ChatDlg(const Jid &jid, PsiAccount *pa, TabManager *tabManager) :
    TabbableWidget(jid, pa, tabManager), highlightersInstalled_(false), delayedMessages(nullptr)
{
    pending_          = 0;
    keepOpen_         = false;
    warnSend_         = false;
    transid_          = -1;
    key_              = "";
    lastWasEncrypted_ = false;
    trackBar_         = false;

    status_ = -1;

    const bool roomPrivate = pa->isRoomPrivatePeer(jid);
    if (!roomPrivate || ((pa->edb()->features() & EDB::PrivateContacts) != 0)) {
        historyState = false;
        preloadHistory();
    } else
        historyState = true;

    autoSelectContact_ = false;
    if (!roomPrivate) {
        UserListItem *uli = account()->findFirstRelevant(jid);
        if (!uli || (!uli->isPrivate() && (jid.resource().isEmpty() || uli->userResourceList().count() <= 1))) {
            const bool inherited = defaultAutoJid();
            autoSelectContact_ = directRosterContact() ? pa->contactSettings()->autoJid(jid.bare(), inherited)
                                                       : inherited;
        }
    }

    // Message events
    contactChatState_ = XMPP::StateNone;
    refreshInitialChatState();
    lastChatState_       = XMPP::StateNone;
    sendComposingEvents_ = false;
    isComposing_         = false;
    composingTimer_      = nullptr;
    updateRealJid();
}

void ChatDlg::init()
{
    initUi();
    refreshRttContext();
    rttController_ = new PsiRtt::Controller({
        [this] { return rttContext(); },
        [this] { return chatEdit()->getTextToSend(); },
        [this](const QString &peer, const XMPP::Rtt::Packet &packet) {
            if (!rttSendQueue_) {
                const QPointer<ChatDlg> self(this);
                auto clock = std::make_shared<QElapsedTimer>(); clock->start();
                rttSendQueue_                 = std::make_shared<PsiRtt::SendQueue>(
                    [self](const QString &to, const XMPP::Rtt::Packet &data, PsiRtt::SendQueue::Guard guard,
                           PsiRtt::SendQueue::Done done) {
                        if (!self) {
                            done(false);
                            return;
                        }
                        const auto context = self->rttContext();
                        self->account()->sendRttMessage(Jid(to), data, context.encryptionMethod,
                                                        std::move(guard), std::move(done));
                    },
                    [clock] { return clock->elapsed(); },
                    [self] {
                        if (self && self->rttController_) {
                            const auto guard = self->rttController_->deliveryGuard();
                            QTimer::singleShot(0, self.data(), [self, guard] {
                                if (self && guard()) self->rttController_->deliveryFailed();
                            });
                        }
                    });
            }
            return rttSendQueue_->enqueue(peer, packet,
                                          rttController_->deliveryGuard(packet.event == XMPP::Rtt::Event::Cancel));
        },
        [this](const std::vector<PsiRtt::Draft> &drafts) {
            QList<MamChatWidget::LiveDraft> bubbles;
            for (const auto &draft : drafts) {
                bubbles.append({ draft.local ? QStringLiteral("local") : draft.peer,
                    whoNick(draft.local), draft.text, draft.local, draft.synchronized });
            }
            if (auto *timeline = chatTimeline()) {
                timeline->setLiveDrafts(bubbles);
                if (rttDeliveryLog().isDebugEnabled()) {
                    int remote = 0;
                    for (const auto &draft : drafts)
                        if (!draft.local)
                            ++remote;
                    qCDebug(rttDeliveryLog) << "preview" << remote << bubbles.size()
                                            << timeline->itemCount() << timeline->isVisible();
                }
            }
        },
        [this] { if (rttSendQueue_) rttSendQueue_->invalidate(); },
        [this](const QString &peer, const QString &method, std::function<bool()> allowed) {
            account()->sendRttMessage(Jid(peer), { XMPP::Rtt::Event::Cancel, 0, {} }, method,
                                      std::move(allowed), [](bool) {});
        }
    }, this);
    const auto refreshRtt = [this] { refreshRttContext(); };
    connect(chatEdit(), &ChatEdit::textChanged, rttController_, &PsiRtt::Controller::poll);
    connect(account(), &PsiAccount::updatedActivity, this, refreshRtt);
    connect(account(), &PsiAccount::disconnected, this, [this] {
        rttController_->reset(false);
        refreshRttContext();
    });
    initActions();
    initToolBar();
    setShortcuts();

    chatEdit()->installEventFilter(this);
    bool isPrivate = account()->isRoomPrivatePeer(jid());

    // seems its useless hack
    // connect(chatView(), SIGNAL(selectionChanged()), SLOT(logSelectionChanged())); //

    // SyntaxHighlighters modify the QTextEdit in a QTimer::singleShot(0, ...) call
    // so we need to install our hooks after it fired for the first time
    QTimer::singleShot(10, this, SLOT(initComposing()));
    connect(this, SIGNAL(composing(bool)), SLOT(updateIsComposing(bool)));

    setAcceptDrops(true);
    updateContact(jid(), true);

    X11WM_CLASS("chat");
    setLooks();

    updateEncryption();

    auto *encryptionController = account()->encryptionController();
    connect(encryptionController, &PsiEncryptionController::methodsChanged, this, [this, refreshRtt] {
        updateEncryption();
        refreshRtt();
    });
    connect(encryptionController, &PsiEncryptionController::methodStateChanged, this,
            [this, refreshRtt](const QString &) {
                updateEncryption();
                refreshRtt();
            });
    connect(encryptionController, &PsiEncryptionController::peerAvailabilityChanged, this,
            [this, refreshRtt](const XMPP::Jid &changed) {
                if (changed.bare() == jid().bare()) {
                    updateEncryption();
                    refreshRtt();
                }
            });
    connect(encryptionController, &PsiEncryptionController::selectedMethodChanged, this,
            [this, refreshRtt](const XMPP::Jid &changed, const QString &) {
                if (changed.bare() == jid().bare()) {
                    updateEncryption();
                    refreshRtt();
                }
            });
    connect(account(), SIGNAL(encryptedMessageSent(int, bool, int, const QString &)),
            SLOT(encryptedMessageSent(int, bool, int, const QString &)));
    // Bind only after the initial method is known and the send queue can use its controller.
    refreshRttContext();
    if (rttContext_.eligible && !account()->jid().compare(jid(), false))
        PsiRtt::bindSharing(*rttController_, *account()->contactSettings(), jid().bare(), rttContext_,
                            [this] { return rttRosterContact(); });
    account()->dialogRegister(this, isPrivate ? jid() : jid().withResource({}));

    chatEdit()->setFocus();
}

#ifdef PSI_RC_MUC_RUNTIME_TEST
int ChatDlg::rcEncryptionNotice(const QString &peer, const QString &message)
{
    const auto rows = [this] { return chatTimeline()->messageCount() + (delayedMessages ? delayedMessages->size() : 0); };
    const auto before = rows();
    account()->encryptionController()->encryptionError(Jid(peer), message);
    return int(rows() - before);
}
#endif

ChatDlg::~ChatDlg()
{
    if (rttSendQueue_)
        rttSendQueue_->invalidate();
    delete delayedMessages;
    account()->dialogUnregister(this);
}

XMPP::EncryptedSession *ChatDlg::encryptionSession() const { return nullptr; }

QString ChatDlg::encryptionMethodId() const { return {}; }

bool ChatDlg::defaultAutoJid() const
{
    const auto *options = PsiOptions::instance();
    return options->getOption("options.ui.chat.default-jid-mode").toString() == "auto"
        && !options->getOption("options.ui.chat.default-jid-mode-ignorelist").toString().toLower()
                .split(",", Qt::SkipEmptyParts).contains(jid().bare());
}

bool ChatDlg::rttRosterContact() const { return rttContext_.eligible && directRosterContact(); }

bool ChatDlg::directRosterContact() const
{
    if (account()->jid().compare(jid(), false))
        return false;
    const auto *item = account()->find(jid().bare());
    return item && item->inList() && !item->isPrivate();
}

void ChatDlg::refreshRttContext()
{
    auto *controller = account()->encryptionController();
    const auto peer = controller->capabilityJid(jid());
    const auto selected = controller->selectedMethod(jid());
    const auto active = encryptionMethodId();
    const bool pgp = isPgpEncryptionEnabled();
    auto &context = rttContext_;
    const bool wasEncrypted = context.encrypted;
    context.peer = peer.full();
    context.encryptionMethod = active.isEmpty() ? selected : active;
    context.encrypted = pgp || !context.encryptionMethod.isEmpty();
    context.encryptedTransport = !pgp && !context.encryptionMethod.isEmpty()
        && (selected.isEmpty() || selected == context.encryptionMethod)
        && controller->fullContentAvailable(peer, context.encryptionMethod);
    context.supported = account()->client()->capsManager()->features(peer).list().contains(QStringLiteral("urn:xmpp:rtt:0"));
    context.eligible = !account()->isRoomPrivatePeer(jid()) && !account()->groupchats().contains(jid().bare());
    if (rttController_) {
        rttController_->poll();
        if (!wasEncrypted && context.encrypted && rttRosterContact()) {
            auto *settings = account()->contactSettings();
            if (settings->rttSharing(jid().bare()) != ContactSettings::RttSharing::Off)
                PsiRtt::restoreSharing(*rttController_, *settings, jid().bare(), true);
        }
    }
}

PsiRtt::ChatContext ChatDlg::rttContext() const
{
    auto context = rttContext_;
    context.connected = account()->isConnected() && account()->loggedIn();
    const auto *document = chatEdit()->document();
    int first = 0;
    while (first < document->characterCount() - 1 && document->characterAt(first).isSpace())
        ++first;
    context.eligible = context.eligible && chatEdit()->isEnabled() && !rttCommitting_
        && (context.encrypted || !warnSend_) && !chatEdit()->isCorrection()
        && document->characterAt(first) != QLatin1Char('/');
    return context;
}

void ChatDlg::sendMessage(Message &message, bool log)
{
    account()->dj_sendMessage(message, log, encryptionSession(), encryptionMethodId());
}

void ChatDlg::initComposing()
{
    highlightersInstalled_ = true;
    initHighlighters();
}

void ChatDlg::doTrackBar()
{
    trackBar_ = false;
    chatTimeline()->markUnreadBoundary();
}

void ChatDlg::initActions()
{
    act_send_ = new QAction(this);
    act_send_->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    addAction(act_send_);
    connect(act_send_, SIGNAL(triggered()), SLOT(doSend()));

    act_close_ = new QAction(this);
    addAction(act_close_);
    connect(act_close_, SIGNAL(triggered()), SLOT(close()));

    act_hide_ = new QAction(this);
    addAction(act_hide_);
    connect(act_hide_, SIGNAL(triggered()), SLOT(hideTab()));

    act_scrollup_ = new QAction(this);
    addAction(act_scrollup_);
    connect(act_scrollup_, &QAction::triggered, this, [this] {
        scrollNativeHistory(false);
    });

    act_scrolldown_ = new QAction(this);
    addAction(act_scrolldown_);
    connect(act_scrolldown_, &QAction::triggered, this, [this] {
        scrollNativeHistory(true);
    });
}

void ChatDlg::setShortcuts()
{
    act_send_->setShortcuts(ShortcutManager::instance()->shortcuts("chat.send"));
    act_scrollup_->setShortcuts(ShortcutManager::instance()->shortcuts("common.scroll-up"));
    act_scrolldown_->setShortcuts(ShortcutManager::instance()->shortcuts("common.scroll-down"));
    act_hide_->setShortcuts(ShortcutManager::instance()->shortcuts("common.hide"));

    if (!isTabbed()) {
        act_close_->setShortcuts(ShortcutManager::instance()->shortcuts("common.close"));
    } else {
        act_close_->QAction::setShortcuts(QList<QKeySequence>());
    }
}

void ChatDlg::closeEvent(QCloseEvent *e)
{
    if (readyToHide()) {
        e->accept();
    } else {
        e->ignore();
    }
}

/**
 * Runs all the gumph necessary before hiding a chat.
 * (checking new messages, setting the autodelete, cancelling composing etc)
 * \return ChatDlg is ready to be hidden.
 */
bool ChatDlg::readyToHide()
{
    // really lame way of checking if we are encrypting
    if (!chatEdit()->isEnabled()) {
        return false;
    }

    if (keepOpen_) {
        QMessageBox mb(QMessageBox::Information, tr("Warning"),
                       tr("A new chat message was just received.\nDo you still want to close the window?"),
                       QMessageBox::Cancel, this);
        mb.addButton(tr("Close"), QMessageBox::AcceptRole);
        if (mb.exec() == QMessageBox::Cancel) {
            return false;
        }
    }
    keepOpen_ = false; // tabdlg calls readyToHide twice on tabdlg close, only display message once.

    setAttribute(Qt::WA_DeleteOnClose);

    // Reset 'contact is composing' & cancel own composing event
    resetComposing();
    setChatState(XMPP::StateGone);
    if (contactChatState_ == XMPP::StateComposing || contactChatState_ == XMPP::StateInactive) {
        setContactChatState(XMPP::StatePaused);
    }

    if (pending_ > 0) {
        pending_ = 0;
        emit messagesRead(jid());
        invalidateTab();
    }
    doFlash(false);

    chatEdit()->setFocus();
    return true;
}

void ChatDlg::refreshInitialChatState()
{
    if (contactChatState_ == XMPP::StateNone
        && PsiOptions::instance()->getOption("options.messages.send-composing-events-at-start").toBool()
        && account()->client()->capsManager()->features(jid()).hasChatState())
        contactChatState_ = XMPP::StateActive;
}

void ChatDlg::capsChanged(const Jid &j)
{
    if (jid().compare(j, false)) {
        if (jid().compare(j))
            refreshInitialChatState();
        capsChanged();
        refreshRttContext();
    }
}

void ChatDlg::capsChanged() { }

void ChatDlg::hideEvent(QHideEvent *e)
{
    if (isMinimized()) {
        resetComposing();
        setChatState(XMPP::StateInactive);
    }
    TabbableWidget::hideEvent(e);
}

void ChatDlg::showEvent(QShowEvent *)
{
    //
}

void ChatDlg::logSelectionChanged()
{
#ifdef Q_OS_MACOS
    // A hack to only give the message log focus when text is selected
// seems its already useless. at least copy works w/o this hack
//    if (chatView()->textCursor().hasSelection()) {
//        chatView()->setFocus();
//    }
//    else {
//        chatEdit()->setFocus();
//    }
#endif
}

void ChatDlg::deactivated()
{
    TabbableWidget::deactivated();

    trackBar_ = true;

    resetComposing();
    setChatState(XMPP::StateInactive);
}

void ChatDlg::activated()
{
    TabbableWidget::activated();
    if (account()->isRoomPrivatePeer(jid()))
        account()->client()->capsManager()->requestCaps(jid());

    if (pending_ > 0) {
        pending_ = 0;
        emit messagesRead(jid());
        invalidateTab();
    }
    doFlash(false);

    chatEdit()->setFocus();

    trackBar_ = false;

    setChatState(XMPP::StateActive);
}

void ChatDlg::dropEvent(QDropEvent *event)
{
    // All regular chats are PsiChatDlg today. Route drops through the same
    // sharing settings as the chat menu and paste action.
    if (auto *chat = qobject_cast<PsiChatDlg *>(this)) {
        chat->shareFiles(event->mimeData());
        return;
    }
    FileShareDlg::shareFiles(
        account(), account()->client()->jid(), jid(), event->mimeData(),
        [this](const QList<XMPP::Message> &messages, bool encrypted) {
            if (!encrypted)
                for (const auto &message : messages)
                    sendComposedMessage(message);
        }, this);
}

void ChatDlg::dragEnterEvent(QDragEnterEvent *event)
{
    Q_ASSERT(event);
    // bool accept = false;
    if (account()->loggedIn() && event->mimeData()->hasUrls()) {
        const auto &urls = event->mimeData()->urls();
        for (const QUrl &url : urls) {
            if (!url.toLocalFile().isEmpty()) {
                event->accept();
                break;
            }
        }
    }
}

void ChatDlg::setJid(const Jid &j)
{
    if (!j.compare(jid())) {
        resetComposing();
        if (!j.compare(jid(), false) || account()->groupchats().contains(jid().bare()))
            currentThread_.clear();
        if (rttController_) rttController_->peerChanged(j.full());
        account()->dialogUnregister(this);
        TabbableWidget::setJid(j);
        updateRealJid();
        bool isPrivate = account()->isRoomPrivatePeer(jid());
        account()->dialogRegister(this, isPrivate ? jid() : jid().withResource({}));
        updateContact(jid(), false);
    }
}

const QString &ChatDlg::getDisplayName() const { return dispNick_; }

UserStatus ChatDlg::userStatusFor(const Jid &jid, QList<UserListItem *> ul, bool forceEmptyResource)
{
    if (ul.isEmpty())
        return UserStatus();

    UserStatus u;

    u.userListItem = ul.first();
    if (jid.resource().isEmpty() || forceEmptyResource) {
        // use priority
        if (u.userListItem->isAvailable()) {
            const UserResource &r = *u.userListItem->userResourceList().priority();
            u.statusType          = r.status().type();
            u.status              = r.status().status();
            u.priority            = r.status().priority();
            u.publicKeyID         = r.publicKeyID();
        }
    } else {
        // use specific
        UserResourceList::ConstIterator rit = u.userListItem->userResourceList().find(jid.resource());
        if (rit != u.userListItem->userResourceList().constEnd()) {
            u.statusType  = (*rit).status().type();
            u.status      = (*rit).status().status();
            u.priority    = (*rit).status().priority();
            u.publicKeyID = (*rit).publicKeyID();
        }
    }

    if (u.statusType == XMPP::Status::Offline) {
        u.status   = u.userListItem->lastUnavailableStatus().status();
        u.priority = 0;
    }

    return u;
}

void ChatDlg::preloadHistory(bool forceLocal)
{
    if (!forceLocal && account()->isConnected() && !account()->isRoomPrivatePeer(jid())
        && !(account()->edb()->features() & EDB::ArchiveCache))
        return; // The optional flat-file backend has no persistent archive identity.
    int cnt = PsiOptions::instance()->getOption("options.ui.chat.history.preload-history-size").toInt();
    if (cnt > 0 && !localHistoryPending_) {
        localHistoryPending_ = true;
        holdMessages(true);
        if (cnt > 100) // This is limit, just in case.
            cnt = 100;
        EDBHandle *h = new EDBHandle(account()->edb());
        // Remember which exact chat owned this asynchronous SQLite request.
        // A dialog can switch peer before finished() is delivered.
        h->setProperty("_psiPreloadPeerJid", jid().full());
        connect(h, SIGNAL(finished()), this, SLOT(getHistory()));
        Jid j = jid();
        if (!account()->isRoomPrivatePeer(j))
            j = jid().bare();
        int start = account()->eventQueue()->count(jid(), !j.resource().isEmpty());
        h->get(account()->id(), j, QDateTime(), EDB::Backward, start, cnt);
    }
}

void ChatDlg::getHistory()
{
    EDBHandle *h = qobject_cast<EDBHandle *>(sender());
    if (!h)
        return;

    const bool stillSamePeer = h->property("_psiPreloadPeerJid").toString() == jid().full();
    if (stillSamePeer) {
        historyState       = true;
        const EDBResult &r = h->result();
        for (int i = r.count() - 1; i >= 0; --i) {
            const EDBItemPtr &item = r.at(i);
            PsiEvent::Ptr     e    = item->event();
            if (e->type() == PsiEvent::Message) {
                localHistoryPopulated_ = true;
                MessageEvent::Ptr me = e.staticCast<MessageEvent>();
                MessageView       protocol(MessageView::System);
                if (MessageView::protocolMessage(me->message(), me->originLocal(), protocol)) {
                    displayMessage(protocol);
                    continue;
                }
                if (item->protocolOnly())
                    continue;
                appendMessage(me->message(), me->originLocal(), item->id().toLongLong(), item->archiveId(), item->messageFlags());
            }
        }
    }
    delete h;
    holdMessages(false);
    localHistoryPending_ = false;
    emit localHistoryPreloadFinished();
}

void ChatDlg::ensureTabbedCorrectly()
{
    TabbableWidget::ensureTabbedCorrectly();
    setShortcuts();
    QList<UserListItem *> ul         = account()->findRelevant(jid());
    UserStatus            userStatus = userStatusFor(jid(), ul, false);
    setTabIcon(PsiIconset::instance()->statusPtr(jid(), userStatus.statusType)->icon());
    if (!isTabbed() && geometryOptionPath().isEmpty()) {
        setGeometryOptionPath(geometryOption);
    }
}

void ChatDlg::updateContact(const Jid &j, bool fromPresence)
{
    if ((j.resource().isEmpty() || j.resource() == QLatin1String("Muc")) && account()->groupchats().contains(j.bare()))
        return;
    // if groupchat, only update if the resource matches
    if (!jid().compare(j) && (account()->isRoomPrivatePeer(jid()) || account()->isRoomPrivatePeer(j))) {
        return;
    }

    if (jid().compare(j, false)) {
        QList<UserListItem *> ul = account()->findRelevant(j);
        if (ul.isEmpty()) {
            qWarning("Trying to update not existing contact");
            return;
        }
        UserStatus userStatus = userStatusFor(jid(), ul, false);

        Jid oldJid = jid();
        updateJidWidget(ul, userStatus.statusType, fromPresence);
        bool jidSwitched = !oldJid.compare(jid(), true);
        if (jidSwitched) {
            userStatus = userStatusFor(jid(), ul, false);
        }

        if (userStatus.statusType == XMPP::Status::Offline)
            contactChatState_ = XMPP::StateNone;

        bool statusWithPriority = PsiOptions::instance()->getOption("options.ui.chat.status-with-priority").toBool();
        bool statusChanged      = false;
        if (jidSwitched || status_ != userStatus.statusType || statusString_ != userStatus.status
            || (statusWithPriority && priority_ != userStatus.priority)) {
            statusChanged = true;
            status_       = userStatus.statusType;
            statusString_ = userStatus.status;
            priority_     = userStatus.priority;
        }

        contactUpdated(userStatus.userListItem, userStatus.statusType, userStatus.status);

        if (userStatus.userListItem) {
            dispNick_ = userStatus.userListItem->displayName();
            nicksChanged();
            invalidateTab();

            key_ = userStatus.publicKeyID;
            updateEncryption();

            if (PsiOptions::instance()->getOption("options.ui.chat.show-status-changes").toBool() && fromPresence
                && statusChanged) {
                dispatchMessage(MessageView::statusMessage(dispNick_, status_, statusString_, priority_));
            }
        }

        // Update capabilities
        capsChanged(jid());

        // Reset 'is composing' event if the status changed
        if (statusChanged && contactChatState_ != XMPP::StateNone) {
            if (contactChatState_ == XMPP::StateComposing || contactChatState_ == XMPP::StateInactive) {
                setContactChatState(XMPP::StatePaused);
            }
        }
    }
}

void ChatDlg::updateJidWidget(const QList<UserListItem *> &ul, int status, bool fromPresence)
{
    Q_UNUSED(ul);
    Q_UNUSED(status);
    Q_UNUSED(fromPresence);
}

void ChatDlg::contactUpdated(UserListItem *u, int status, const QString &statusString)
{
    Q_UNUSED(u);
    Q_UNUSED(status);
    Q_UNUSED(statusString);
}

void ChatDlg::doVoice() { emit aVoice(jid()); }
void ChatDlg::doWhiteboard() { emit aWhiteboard(jid()); }

void ChatDlg::updateAvatar(const Jid &j)
{
    if (j.compare(jid(), false))
        updateAvatar();
}

void ChatDlg::setLooks()
{
    // update the font
    QFont f;
    f.fromString(PsiOptions::instance()->getOption("options.ui.look.font.chat").toString());
    chatTimeline()->setFont(f);
    chatEdit()->setFont(f);

    // update contact info
    status_ = -2; // sick way of making it redraw the status
    updateContact(jid(), false);

    // update the widget icon
    setWindowIcon(IconsetFactory::icon("psi/start-chat").icon());

    setWindowOpacity(double(qMax(MINIMUM_OPACITY, PsiOptions::instance()->getOption("options.ui.chat.opacity").toInt()))
                     / 100);
}

void ChatDlg::optionsUpdate()
{
    setLooks();
    setShortcuts();

    if (!isTabbed() && isHidden()) {
        deleteLater();
        return;
    }
}

void ChatDlg::updateEncryption() { }

void ChatDlg::doInfo() { emit aInfo(jid()); }

void ChatDlg::doHistory() { emit aHistory(jid()); }

void ChatDlg::doFile() { emit aFile(jid()); }

void ChatDlg::doClear()
{
    clearNativeHistory();
}

QString ChatDlg::desiredCaption() const
{
    QString cap = "";

    if (pending_ > 0) {
        cap += "* ";
        if (pending_ > 1) {
            cap += QString("[%1] ").arg(pending_);
        }
    }
    cap += dispNick_;

    if (contactChatState_ == XMPP::StateComposing) {
        cap = tr("%1 (Composing ...)").arg(cap);
    } else if (contactChatState_ == XMPP::StateInactive || contactChatState_ == XMPP::StateGone) {
        cap = tr("%1 (Inactive)").arg(cap);
    }

    return cap;
}

void ChatDlg::invalidateTab() { TabbableWidget::invalidateTab(); }

void ChatDlg::updateRealJid() { realJid_ = account()->realJid(jid()); }

Jid ChatDlg::realJid() const { return realJid_; }

bool ChatDlg::isPgpEncryptionEnabled() const { return false; }

void ChatDlg::doSend()
{
    if (!chatEdit()->isEnabled()) {
        return;
    }

    auto textToSend = chatEdit()->getTextToSend();
    if (textToSend.isEmpty()) {
        return;
    }

    if (textToSend == "/clear") {
        chatEdit()->clear();
        doClear();
        QString line1, line2;
        MiniCommand_Depreciation_Message("/clear", "clear", line1, line2);
        appendSysMsg(line1);
        appendSysMsg(line2);
        return;
    }

    Message message;
    message.setBody(textToSend);
    if (PsiOptions::instance()->getOption("options.html.chat.send", true).toBool()) {
        HTMLElement html = chatEdit()->toHTMLElement();
        if (!html.body().isNull())
            message.setHTML(html);
    }
    const auto method = encryptionMethodId();
    if (!method.isEmpty() && account()->loggedIn() && account()->isAvailable() && !rttCommitting_) {
        const auto target = jid();
        const QPointer<QTextDocument> document = chatEdit()->document();
        const auto *composer = qobject_cast<ChatEditProxy *>(chatEdit()->parentWidget());
        const auto resume = [this, message, target, method, document, revision = document->revision(),
                             owner = account()->jid().bare(), thread = currentThread_,
                             reply = composer ? composer->replyRevision() : 0,
                             correction = chatEdit()->isCorrection() ? chatEdit()->correctionId() : QString()] {
            const auto *editor = qobject_cast<ChatEditProxy *>(chatEdit()->parentWidget());
            if (!document || chatEdit()->document() != document || document->revision() != revision
                || jid().full() != target.full() || account()->jid().bare() != owner || method != encryptionMethodId()
                || currentThread_ != thread || (editor ? editor->replyRevision() : 0) != reply
                || (chatEdit()->isCorrection() ? chatEdit()->correctionId() : QString()) != correction
                || !isVisible()) {
                appendSysMsg(tr("Message not sent. Review the draft and press Send again."));
                return;
            }
            sendComposedMessage(message);
        };
        if (account()->encryptionController()->reviewBeforeSend(method, target, this, resume))
            return;
    }
    sendComposedMessage(message);
}

void ChatDlg::sendComposedMessage(Message m)
{
    if (!chatEdit()->isEnabled() || !account()->loggedIn() || rttCommitting_)
        return;

    if (!account()->isAvailable()) {
        appendSysMsg(tr("Message not sent. Wait for the connection to recover and try again."));
        return;
    }
    const auto rttDestination = rttController_ ? rttController_->finalPeer() : QString();
    const QScopedValueRollback<bool> committing(rttCommitting_, true);

    // Preserve the draft when the selected method cannot attempt encryption.
    auto *controller = account()->encryptionController();
    const auto error = controller->checkMessageSend(encryptionMethodId(), jid());
    if (!error.isEmpty()) {
        controller->reportError(jid(), tr("Message NOT sent: %1").arg(error));
        return;
    }

    if (warnSend_ && encryptionMethodId().isEmpty()) {
        warnSend_ = false;
        int n     = QMessageBox::information(this, tr("Warning"),
                                             tr("<p>Encryption was recently disabled by the remote contact.  "
                                                    "Are you sure you want to send this message without encryption?</p>"),
                                             QMessageBox::Yes | QMessageBox::No);
        if (n != QMessageBox::Yes) {
            return;
        }
    }

    // Finish at the resource that received this draft, rather than routing
    // the final body to a potentially different priority resource.
    m.setTo(rttDestination.isEmpty() || chatEdit()->isCorrection() || isPgpEncryptionEnabled()
                ? jid() : Jid(rttDestination));
    m.setType(Message::Type::Chat);
    if (!currentThread_.isEmpty() && !chatEdit()->isCorrection())
        m.setThread(currentThread_, true);
    m.setTimeStamp(QDateTime::currentDateTime());
    if (isPgpEncryptionEnabled()) {
        m.setWasEncrypted(true);
        m.setEncryptionProtocol("Legacy OpenPGP");
    }

    QString id = account()->client()->genUniqueId();
    m.setId(id); // we need id early for message manipulations in chatview
    if (chatEdit()->isCorrection()) {
        m.setReplaceId(chatEdit()->correctionId());
    }
    chatEdit()->setLastMessageId(id);
    if (rttController_)
        rttController_->committed();
    // xep-0184 Message Receipts
    if (PsiOptions::instance()->getOption("options.ui.notifications.request-receipts").toBool()) {
        QStringList sl;
        sl << "urn:xmpp:receipts";
        // FIXME uncomment next lines when all bugs will be fixed
        // if (!jid().resource().isEmpty() || (account()->capsManager()->isEnabled() &&
        //    account()->capsManager()->features(jid()).test(sl))) {
        // if (true) {
        m.setMessageReceipt(ReceiptRequest);
        using Manager = XMPP::EncryptionManager;
        const auto markerPolicy = account()->client()->encryptionManager()->notificationPolicy(
            encryptionMethodId(), Manager::Notification::DisplayedMarker);
        m.setMarkable(markerPolicy != Manager::NotificationPolicy::Suppress);
        // rememberPosition(id);
        //}
    }

    // Keep the editable text free of the reply fallback added for sending.
    chatEdit()->appendMessageHistory(m.body());
    if (auto *composer = qobject_cast<ChatEditProxy *>(chatEdit()->parentWidget()))
        composer->applyReply(m);
    m_ = m;

    // Request events
    if (PsiOptions::instance()->getOption("options.messages.send-composing-events").toBool()) {
        // Only request more events when really necessary
        if (sendComposingEvents_) {
            m.addEvent(ComposingEvent);
        }
        m.setChatState(XMPP::StateActive);
    }

    // Cancel queued typing even if encryption will complete asynchronously.
    resetComposing();
    setChatState(XMPP::StateActive);

    // A process-local token belongs to this particular composed echo and
    // survives asynchronous encryption, without a stanza-ID lookup.
    outgoingDelivery_.reset(new MessageEvent(account()));
    outgoingDelivery_->beginHistoryCommit();
    if (isPgpEncryptionEnabled()) {
        chatEdit()->setEnabled(false);
        transid_ = account()->sendPgpEncryptedMessage(m, outgoingDelivery_);
        if (transid_ == -1) {
            outgoingDelivery_.clear();
            chatEdit()->setEnabled(true);
            chatEdit()->setFocus();
            return;
        }
    } else {
        emit aSend(m_, outgoingDelivery_);
        doneSend();
    }

    chatEdit()->setFocus();
}

void ChatDlg::doneSend()
{
    if (auto *composer = qobject_cast<ChatEditProxy *>(chatEdit()->parentWidget()))
        composer->clearReply();
    historyState = false;
    appendMessage(m_, true, 0, {}, {}, outgoingDelivery_);
    outgoingDelivery_.clear();
    disconnect(chatEdit(), SIGNAL(textChanged()), this, SLOT(setComposing()));
    chatEdit()->clear();
    chatEdit()->resetCorrection();

    // Reset composing timer
    connect(chatEdit(), SIGNAL(textChanged()), this, SLOT(setComposing()));
    // Reset composing timer
    resetComposing();
}

void ChatDlg::sendOutgoingReactions(const QString &messageId, const QSet<QString> &reactions)
{
    Message m(jid());
    m.setId(account()->client()->genUniqueId());
    m.setType(Message::Type::Chat);
    m.setReactions({ messageId, reactions });
    m.setProcessingHints(Message::Store);
    emit aSend(m);
}

void ChatDlg::sendMessageRetraction(const QString &messageId)
{
    Message m(jid());
    m.setId(account()->client()->genUniqueId());
    m.setType(Message::Type::Chat);
    m.setRetraction(messageId);
    m.setProcessingHints(Message::Store);
    emit aSend(m);
}

void ChatDlg::encryptedMessageSent(int x, bool b, int e, const QString &dtext)
{
    Q_UNUSED(e);
    if (transid_ == -1 || transid_ != x) {
        return;
    }
    transid_ = -1;
    if (b) {
        doneSend();
    } else {
        outgoingDelivery_.clear();
        PGPUtil::showDiagnosticText(dtext, dtext);
    }
    chatEdit()->setEnabled(true);
    chatEdit()->setFocus();
}

void ChatDlg::incomingMessage(const Message &m, RttDelivery rtt, const MessageEvent::Ptr &delivery)
{
    if (delivery && delivery->account() != account())
        return;
    Message dm = m.displayMessage();
    // Routing and authentication are already established by PsiAccount.
    // A pinned-resource dialog must not consume another device's draft.
    const bool matchingResource
        = autoSelectContact() || jid().resource().isEmpty() || dm.from().resource() == jid().resource();
    if (rtt != RttDelivery::None && rttDeliveryLog().isDebugEnabled()) {
        const auto packet = dm.rtt();
        qCDebug(rttDeliveryLog) << "chat intake" << bool(rttController_) << matchingResource
                                << int(rtt) << dm.body().isNull()
                                << (packet ? int(packet->event) : -1)
                                << (packet ? packet->actions.size() : 0)
                                << (packet && packet->id.empty());
    }
    if (rttController_ && rtt != RttDelivery::None && matchingResource) {
        if (rtt == RttDelivery::Final) {
            rttController_->receive(dm.from().full(), {}, true);
        } else if (rtt == RttDelivery::Protected || !rttContext_.encrypted) {
            const auto packet = dm.rtt();
            if (!dm.body().isNull() || (packet && packet->id.empty())) {
                rttController_->receive(dm.from().full(), packet, !dm.body().isNull());
                if (rttDeliveryLog().isDebugEnabled())
                    qCDebug(rttDeliveryLog) << "receiver preview length" << rttController_->previewText().size();
            }
        }
    }
    const bool local = (delivery && delivery->originLocal()) || m.forwarded().type() == Forwarding::ForwardedCarbonsSent;
    historyState = false;
    if (dm.body().isEmpty() && dm.subject().isEmpty() && !MessageFileShares::hasFileShares(dm)
        && !MessageForward::hasQuote(dm)) {
        // Event message
        if (dm.containsEvent(CancelEvent)) {
            setContactChatState(XMPP::StatePaused);
        } else if (dm.containsEvent(ComposingEvent)) {
            setContactChatState(XMPP::StateComposing);
        }

        if (dm.chatState() != XMPP::StateNone) {
            setContactChatState(dm.chatState());
        }
        MessageView protocol(MessageView::System);
        if (MessageView::protocolMessage(dm, local, protocol))
            displayMessage(protocol);
    } else {
        // Only conversational messages change the implicit reply thread.
        if (matchingResource && !dm.spooled() && dm.replaceId().isEmpty()
            && !local)
            currentThread_ = dm.thread();
        // Check if user requests event messages
        sendComposingEvents_ = dm.containsEvent(ComposingEvent);
        if (!dm.eventId().isEmpty()) {
            eventId_ = dm.eventId();
        }
        if (dm.containsEvents() || dm.chatState() != XMPP::StateNone) {
            setContactChatState(XMPP::StateActive);
        } else {
            setContactChatState(XMPP::StateNone);
        }
        appendMessage(m, local, 0, {}, {}, delivery);
    }
}

QString ChatDlg::whoNick(bool local) const
{
    QString result;

    if (local) {
        result = account()->nick();
    } else {
        result = dispNick_;
    }

    return result;
}

void ChatDlg::appendMessage(const Message &m, bool local, qint64 historyId, const QString &archiveId,
                            MessageState::Flags messageState, const MessageEvent::Ptr &delivery)
{
    Message dm = m.displayMessage();
    MessageView protocol(MessageView::System);
    if (MessageView::protocolMessage(dm, local, protocol)) {
        displayMessage(protocol);
        return;
    }
    if (trackBar_)
        doTrackBar();

    // figure out the encryption state
    bool encChanged = false;
    bool encEnabled = false;
    if (!historyState) {
        if (lastWasEncrypted_ != dm.wasEncrypted()) {
            encChanged = true;
        }
        lastWasEncrypted_ = dm.wasEncrypted();
        encEnabled        = lastWasEncrypted_;
    }

    if (encChanged) {
        const bool encryptedReplies = !encryptionMethodId().isEmpty();
        QString msg = encEnabled ? QStringLiteral("<icon name=\"psi/cryptoYes\"> ")
                                 : QStringLiteral("<icon name=\"psi/cryptoNo\"> ");
        if (!local && encEnabled != encryptedReplies) {
            msg += encEnabled ? tr("Received an encrypted message. Replies are set to be unencrypted.")
                              : tr("Received an unencrypted message. Replies are set to be encrypted.");
        } else if (!encEnabled) {
            msg += tr("Encryption is disabled");
        } else {
            const auto name = account()->encryptionController()->methodDisplayName(m.encryptionProtocol());
            msg += name.isEmpty() ? tr("Encryption is enabled") : tr("%1 encryption is enabled").arg(name.toHtmlEscaped());
        }
        dispatchMessage(MessageView::fromHtml(msg, MessageView::System));
        if (!local) {
            warnSend_ = !encEnabled && !encryptedReplies;
            if (warnSend_)
                QTimer::singleShot(3000, this, [this]() { warnSend_ = false; });
        }
    }

    if (!dm.subject().isEmpty()) {
        MessageView smv = MessageView::subjectMessage(dm.subject());
        smv.setSpooled(historyState);
        dispatchMessage(smv);
    }

    MessageView mv(MessageView::Message);

    ChatMessageFilter filter;
#ifdef PSI_PLUGINS
    filter = [this, local](QString &body, QDomElement &html) {
        PluginManager::instance()->appendingChatMessage(account(), jid().full(), body, html, local);
    };
#endif
    const auto content = prepareChatMessageContent(dm.body(), dm.html(),
        PsiOptions::instance()->getOption("options.html.chat.render").toBool(), filter);
    const auto &body = content.body;
    if (content.changedByFilter || dm.body() != dm.body(dm.lang()))
        mv.preserveHistoryPayload();

    if (content.renderHtml)
        mv.setHtml(content.html);
    else
        mv.setPlainText(body);
    mv.setMessageId(dm.id());
    mv.setReactionTargetId(MessageView::reactionTarget(dm));
    mv.setRetractionTargetId(MessageView::retractionTarget(dm));
    // A local echo of a message being sent learns its encryption state later
    // (outgoingMessageSecurity); received and stored messages know it now.
    if (!local || historyId > 0 || !archiveId.isEmpty() || dm.wasEncrypted())
        mv.setEncrypted(dm.wasEncrypted(), dm.encryptionProtocol());
    mv.setHistoryId(historyId);
    mv.setMessageState(messageState);
    mv.setArchiveId(archiveId);
    mv.setDisplayedSyncId(dm.stanzaId(Jid(account()->jid().bare())).id);
    mv.setLocal(local);
    mv.setNick(whoNick(local));
    // The selected reply endpoint is not necessarily the message sender.
    mv.setUserId(dm.from().isEmpty() && local ? account()->jid().full() : dm.from().full());
    mv.setDateTime(dm.timeStamp());
    mv.setSpooled(historyState);
    mv.setAwaitingReceipt(local && dm.messageReceipt() == ReceiptRequest);
    mv.setMarkable(dm.isMarkable());
    mv.setReplaceId(dm.replaceId());
    account()->psi()->fileSharingManager()->fillMessageView(mv, dm, account());
    mv.setReplyMetadata(dm);
    mv.setForwardSource(dm, content.changedByFilter, content.renderHtml);

    dispatchMessage(mv, delivery);
    emit messageAppended(body, chatTimeline());
}

void ChatDlg::holdMessages(bool hold)
{
    if (hold) {
        if (!delayedMessages)
            delayedMessages = new QList<DelayedMessage>();
    } else if (delayedMessages) {
        for (const auto &entry : std::as_const(*delayedMessages)) {
            if (entry.view.isSpooled())
                displayMessage(entry.view, entry.delivery);
        }
        for (const auto &entry : std::as_const(*delayedMessages)) {
            if (!entry.view.isSpooled())
                displayMessage(entry.view, entry.delivery);
        }
        delete delayedMessages;
        delayedMessages = nullptr;
    }
}

void ChatDlg::dispatchMessage(const MessageView &mv, const MessageEvent::Ptr &delivery)
{
    if (delayedMessages)
        delayedMessages->append(DelayedMessage { mv, delivery });
    else
        displayMessage(mv, delivery);
}

void ChatDlg::outgoingMessageSecurity(const QString &messageId, bool encrypted, const QString &protocol)
{
    if (!messageId.isEmpty())
        dispatchMessage(MessageView::securityMessage(messageId, encrypted, protocol));
}

void ChatDlg::displayMessage(const MessageView &mv, const MessageEvent::Ptr &delivery)
{
    if (mv.type() == MessageView::DisplayedMarker || mv.type() == MessageView::MessageSecurity) {
        displayNativeMessage(mv);
        return;
    }
    if (mv.type() == MessageView::DeliveryReceipt) {
        displayNativeMessage(mv);
        return;
    }
    displayNativeMessage(mv, delivery);
    if (mv.type() == MessageView::Reactions || mv.type() == MessageView::MessageRetraction)
        return;

    // if we're not active, notify the user by changing the title
    MessageView::Type type = mv.type();
    if (type != MessageView::System && type != MessageView::Status && !mv.isSpooled() && !isActiveTab()
        && !mv.isLocal()) {
        ++pending_;
        invalidateTab();
        if (PsiOptions::instance()->getOption("options.ui.flash-windows").toBool()) {
            doFlash(true);
        }
        if (PsiOptions::instance()->getOption("options.ui.chat.raise-chat-windows-on-new-messages").toBool()) {
            if (isTabbed()) {
                TabDlg *tabSet = getManagingTabDlg();
                if (PsiOptions::instance()->getOption("options.ui.chat.switch-tab-on-new-messages").toBool()
                    || !tabSet->isActiveWindow())
                    tabSet->selectTab(this);
                ::bringToFront(tabSet, false);
            } else {
                ::bringToFront(this, false);
            }
        }
    }
    // else {
    //    messagesRead(jid());
    //}

    if (!mv.isLocal()) {
        keepOpen_ = true;
        QTimer::singleShot(1000, this, [this]() { keepOpen_ = false; });
    }
}

void ChatDlg::updateIsComposing(bool b) { setChatState(b ? XMPP::StateComposing : XMPP::StatePaused); }

void ChatDlg::setChatState(ChatState state)
{
    using Manager = XMPP::EncryptionManager;
    if (account()->client()->encryptionManager()->notificationPolicy(encryptionMethodId(),
                                                                     Manager::Notification::ChatState)
        == Manager::NotificationPolicy::Suppress) {
        lastChatState_ = XMPP::StateNone;
        return;
    }

    if (PsiOptions::instance()->getOption("options.messages.send-composing-events").toBool()
        && (sendComposingEvents_ || (contactChatState_ != XMPP::StateNone))) {
        // Don't send to offline resource
        QList<UserListItem *> ul = account()->findRelevant(jid());
        if (ul.isEmpty()) {
            sendComposingEvents_ = false;
            lastChatState_       = XMPP::StateNone;
            return;
        }

        UserListItem *u = ul.first();
        if (!u->isAvailable()) {
            sendComposingEvents_ = false;
            lastChatState_       = XMPP::StateNone;
            return;
        }

        // Transform to more privacy-enabled chat states if necessary
        if (!PsiOptions::instance()->getOption("options.messages.send-inactivity-events").toBool()
            && (state == XMPP::StateGone || state == XMPP::StateInactive)) {
            state = XMPP::StatePaused;
        }

        if (lastChatState_ == XMPP::StateNone
            && (state != XMPP::StateActive && state != XMPP::StateComposing && state != XMPP::StateGone)) {
            // this isn't a valid transition, so don't send it, and don't update laststate
            return;
        }

        if (lastChatState_ == XMPP::StateGone && state == XMPP::StateInactive) {
            // same here
            return;
        }

        // Check if we should send a message
        if (state == lastChatState_ || (lastChatState_ == XMPP::StateActive && state == XMPP::StatePaused)) {
            lastChatState_ = state;
            return;
        }

        // Build event message
        if (!PsiOptions::instance()->getOption("options.messages.dont-send-composing-events").toBool()) {
            Message m(jid());
            m.setProcessingHints(Message::NoStore);
            if (sendComposingEvents_) {
                m.setEventId(eventId_);
                if (state == XMPP::StateComposing) {
                    m.addEvent(ComposingEvent);
                } else if (lastChatState_ == XMPP::StateComposing) {
                    m.addEvent(CancelEvent);
                }
            }
            if (contactChatState_ != XMPP::StateNone) {
                if ((state == XMPP::StateInactive && lastChatState_ == XMPP::StateComposing)
                    || (state == XMPP::StateComposing && lastChatState_ == XMPP::StateInactive)) {
                    // First go to the paused state
                    Message tm(jid());
                    m.setType(Message::Type::Chat);
                    m.setChatState(XMPP::StatePaused);
                    if (account()->isAvailable()) {
                        sendMessage(m, false);
                    }
                }
                m.setChatState(state);
            }

            // Standalone typing/activity notifications are transient, even
            // when their contents are hidden inside an OMEMO envelope.
            // Do not apply this hint to user messages or displayed markers.
            // Send event message
            if (m.containsEvents() || m.chatState() != XMPP::StateNone) {
                m.setType(Message::Type::Chat);
                if (account()->isAvailable()) {
                    sendMessage(m, false);
                }
            }
        }

        // Save last state
        if (lastChatState_ != XMPP::StateGone || state == XMPP::StateActive)
            lastChatState_ = state;
    }
}

void ChatDlg::setContactChatState(ChatState state)
{
    contactChatState_ = state;
    if (state == XMPP::StateGone) {
        appendSysMsg(tr("%1 ended the conversation").arg(TextUtil::escape(dispNick_)));
    }

    invalidateTab();
}

bool ChatDlg::eventFilter(QObject *obj, QEvent *event)
{
    if (rttController_ && obj == chatEdit() && event->type() == QEvent::DynamicPropertyChange
        && static_cast<QDynamicPropertyChangeEvent *>(event)->propertyName() == QByteArrayLiteral("correction"))
        QTimer::singleShot(0, rttController_, [widget = rttController_] { widget->poll(); });

    if (event->type() == QEvent::KeyPress) {
        keyPressEvent(static_cast<QKeyEvent *>(event));
        if (event->isAccepted())
            return true;
    }

    if (obj == chatEdit() && event->type() == QEvent::ShortcutOverride
        && static_cast<QKeyEvent *>(event)->matches(QKeySequence::Copy)
        && !chatEdit()->textCursor().hasSelection() && chatTimeline()->copyCurrentTextSelection())
        return true;

    return QWidget::eventFilter(obj, event);
}

void ChatDlg::addEmoticon(QString text, QString iconName)
{
    if (!isActiveTab())
        return;

    PsiRichText::addEmoticon(chatEdit(), text, iconName);
}

/**
 * Records that the user is composing
 */
void ChatDlg::setComposing()
{
    if (!composingTimer_) {
        /* User (re)starts composing */
        composingTimer_ = new QTimer(this);
        connect(composingTimer_, SIGNAL(timeout()), SLOT(checkComposing()));
        composingTimer_->start(2000);
        // Keep notification processing out of the editor's textChanged stack.
        // Resetting the burst destroys the timer and cancels its queued start.
        QTimer::singleShot(0, composingTimer_, [this] {
            if (isComposing_)
                emit composing(true);
        });
    }
    isComposing_ = true;
}

/**
 * Checks if the user is still composing
 */
void ChatDlg::checkComposing()
{
    if (!isComposing_) {
        // User stopped composing
        composingTimer_->deleteLater();
        composingTimer_ = nullptr;
        emit composing(false);
    }
    isComposing_ = false; // Reset composing
}

void ChatDlg::resetComposing()
{
    if (composingTimer_) {
        delete composingTimer_;
        composingTimer_ = nullptr;
        isComposing_    = false;
    }
}

PsiAccount *ChatDlg::account() const { return TabbableWidget::account(); }

void ChatDlg::insertQuote(const QString &text)
{
    // A reply from another window must not replace a draft or its selection.
    chatEdit()->moveCursor(QTextCursor::End);
    chatEdit()->insertAsQuote(text);
}

void ChatDlg::setInputText(const QString &text) { chatEdit()->replaceDraft(text); }

void ChatDlg::nicksChanged()
{
    // this function is intended to be reimplemented in subclasses
}

void ChatDlg::initHighlighters()
{
    if (highlightersInstalled_) {
        connect(chatEdit(), SIGNAL(textChanged()), this, SLOT(setComposing()));
    }
}

void ChatDlg::chatEditCreated()
{
    chatEdit()->enableChatActions();
    initHighlighters();
}

TabbableWidget::State ChatDlg::state() const
{
    if (unreadMessageCount())
        return TabbableWidget::State::Highlighted;
    switch (contactChatState_) {
    case XMPP::StateComposing:
        return TabbableWidget::State::Composing;
    case XMPP::StateInactive:
    case XMPP::StateGone:
        return TabbableWidget::State::Inactive;
    default:
        return TabbableWidget::State::None;
    }
}

int ChatDlg::unreadMessageCount() const { return pending_; }

void ChatDlg::applyDisplayedSyncUnreadCount(int count)
{
    if (count >= pending_)
        return;
    pending_ = count;
    if (pending_ == 0)
        doFlash(false);
    invalidateTab();
}
