/*
 * chatdlg.h - dialog for handling chats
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

#ifndef CHATDLG_H
#define CHATDLG_H

#include "accountincomingmessage.h"
#include "advwidget.h"
#include "messageview.h"
#include "psievent.h"
#include "rtt/rttcontroller.h"
#include "tabbablewidget.h"

#include <QCloseEvent>
#include <QContextMenuEvent>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QKeyEvent>
#include <QResizeEvent>
#include <QShowEvent>
#include <QTextEdit>
#include <memory>

class ChatEdit;
class MamChatWidget;
class FileSharingItem;
class PsiAccount;
class QDragEnterEvent;
class QDropEvent;
class UserListItem;
namespace PsiRtt { class SendQueue; }

namespace XMPP {
class EncryptedSession;
class Jid;
class Message;
}
using namespace XMPP;

struct UserStatus {
    UserStatus() : userListItem(nullptr), statusType(XMPP::Status::Offline) { }
    UserListItem      *userListItem;
    XMPP::Status::Type statusType;
    QString            status;
    int                priority = 0;
    QString            publicKeyID;
};

class ChatDlg : public TabbableWidget {
    Q_OBJECT
protected:
    ChatDlg(const Jid &jid, PsiAccount *account, TabManager *tabManager);
    virtual void init();

public:
    static ChatDlg *create(const Jid &jid, PsiAccount *account, TabManager *tabManager);
    ~ChatDlg();

    // reimplemented
    void           setJid(const Jid &) override;
    const QString &getDisplayName() const override;

    // reimplemented
    bool                  readyToHide() override;
    TabbableWidget::State state() const override;
    int                   unreadMessageCount() const override;
    QString               desiredCaption() const override;
    void                  ensureTabbedCorrectly() override;

public:
    PsiAccount                     *account() const;
    void                            setInputText(const QString &text);
    void                            insertQuote(const QString &text);
    Jid                             realJid() const;
    bool                            autoSelectContact() const { return autoSelectContact_; }
    static UserStatus               userStatusFor(const Jid &jid, QList<UserListItem *> ul, bool forceEmptyResource);
    void                            preloadHistory(bool forceLocal = false);
    bool                            localHistoryPreloadPending() const { return localHistoryPending_; }
    bool                            localHistoryPopulated() const { return localHistoryPopulated_; }
    void                            dispatchMessage(const MessageView &mv, const MessageEvent::Ptr &delivery = {});
    virtual void                    appendSysMsg(const QString &txt) = 0;
    void appendMessage(const Message &, bool local = false, qint64 historyId = 0, const QString &archiveId = {},
                       MessageState::Flags messageState = {}, const MessageEvent::Ptr &delivery = {});
    // The encryption outcome of a sent message, known once its job finishes.
    void                            outgoingMessageSecurity(const QString &messageId, bool encrypted,
                                                            const QString &protocol);
    virtual XMPP::EncryptedSession *encryptionSession() const;
    virtual QString                 encryptionMethodId() const;
    void applyDisplayedSyncUnreadCount(int count);
#ifdef PSI_RC_MUC_RUNTIME_TEST
    Q_INVOKABLE int rcEncryptionNotice(const QString &peer, const QString &message);
#endif

signals:
    void localHistoryPreloadFinished();
    void aInfo(const XMPP::Jid &);
    void aHistory(const XMPP::Jid &);
    void aVoice(const XMPP::Jid &);
    void aWhiteboard(const XMPP::Jid &);
    void messagesRead(const XMPP::Jid &);
    void aSend(XMPP::Message &, const MessageEvent::Ptr &delivery = {});
    void aFile(const XMPP::Jid &);
    void messageAppended(const QString &, QWidget *);

    /**
     * Signals if user (re)started/stopped composing
     */
    void composing(bool);

protected:
    virtual void setShortcuts();

    // reimplemented
    void closeEvent(QCloseEvent *) override;
    void hideEvent(QHideEvent *) override;
    void showEvent(QShowEvent *) override;
    void dropEvent(QDropEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    bool eventFilter(QObject *obj, QEvent *event) override;
    void sendComposedMessage(Message message);

public slots:
    // reimplemented
    virtual void deactivated() override;
    virtual void activated() override;

    virtual void optionsUpdate();
    void         updateContact(const XMPP::Jid &, bool);
    void         incomingMessage(const XMPP::Message &, RttDelivery rtt = RttDelivery::None,
                                 const MessageEvent::Ptr &delivery = {});
    virtual void updateAvatar() = 0;
    // AvatarFactory change handler; acts only on the peer and our own account.
    virtual void updateAvatar(const XMPP::Jid &);

protected slots:
    void         doInfo();
    virtual void doHistory();
    virtual void doClear();
    virtual void doSend();
    void         doVoice();
    void         doWhiteboard();
    void         doFile();

private slots:
    virtual void updateEncryption();
    void         encryptedMessageSent(int, bool, int, const QString &);
    void         setChatState(XMPP::ChatState s);
    void         updateIsComposing(bool);
    void         setContactChatState(XMPP::ChatState s);
    void         logSelectionChanged();
    void         capsChanged(const XMPP::Jid &);
    void         addEmoticon(QString text, QString iconName);
    void         initComposing();
    void         setComposing();
    void         getHistory();

protected slots:
    void sendOutgoingReactions(const QString &messageId, const QSet<QString> &reactions);
    void sendMessageRetraction(const QString &messageId);
    void checkComposing();

protected:
    // reimplemented
    void invalidateTab() override;

    void         updateRealJid();
    void         resetComposing();
    void         doneSend();
    void         holdMessages(bool hold);
    void         displayMessage(const MessageView &mv, const MessageEvent::Ptr &delivery = {});
    // Basic widget timeline overrides these without changing event-delivery semantics.
    virtual bool displayNativeMessage(const MessageView &, const MessageEvent::Ptr & = {}) { return false; }
    virtual bool scrollNativeHistory(bool) { return false; }
    virtual void clearNativeHistory() { }
    void         resetLocalHistorySource() { localHistoryPopulated_ = false; }
    void         sendMessage(Message &message, bool log = true);
    virtual void setLooks();
    virtual void chatEditCreated();
    void         initHighlighters();

    virtual void initUi() = 0;
    virtual void initToolBar() = 0;
    virtual void capsChanged();
    virtual void updateJidWidget(const QList<UserListItem *> &ul, int status, bool fromPresence);
    virtual void contactUpdated(UserListItem *u, int status, const QString &statusString);

    virtual bool isPgpEncryptionEnabled() const;

protected:
    virtual void nicksChanged();

    bool rttRosterContact() const;
    void refreshRttContext();
    PsiRtt::ChatContext rttContext() const;
    PsiRtt::ChatContext rttContext_;
    PsiRtt::Controller *rttController_ = nullptr;
    bool rttCommitting_ = false;
    std::shared_ptr<PsiRtt::SendQueue> rttSendQueue_;

    QString whoNick(bool local) const;

    virtual MamChatWidget *chatTimeline() const = 0;
    virtual ChatEdit *chatEdit() const = 0;

protected:
    bool defaultAutoJid() const;
    bool directRosterContact() const;
    bool autoSelectContact_;

private:
    void refreshInitialChatState();
    bool    highlightersInstalled_;
    QString dispNick_;
    int     status_, priority_;
    QString statusString_;

    void     initActions();
    QAction *act_send_;
    QAction *act_scrollup_;
    QAction *act_scrolldown_;
    QAction *act_close_;
    QAction *act_hide_;

    int  pending_;
    bool keepOpen_;
    bool warnSend_;

    bool trackBar_;
    void doTrackBar();

    QString key_;
    int     transid_;
    Message m_;
    MessageEvent::Ptr outgoingDelivery_;
    bool    lastWasEncrypted_;
    Jid     realJid_;

    // Message Events & Chat States
    QTimer             *composingTimer_;
    bool                isComposing_;
    bool                sendComposingEvents_;
    bool                historyState;
    bool                localHistoryPending_ = false;
    bool                localHistoryPopulated_ = false;
    QString             eventId_;
    QString             currentThread_;
    ChatState           contactChatState_;
    ChatState           lastChatState_;
    struct DelayedMessage {
        MessageView view;
        MessageEvent::Ptr delivery;
    };
    QList<DelayedMessage> *delayedMessages;

};

#endif // CHATDLG_H
