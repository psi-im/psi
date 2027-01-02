/*
 * groupchatdlg.h - dialogs for handling groupchat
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

#ifndef GROUPCHATDLG_H
#define GROUPCHATDLG_H

#include "advwidget.h"
#include "languagemanager.h"
#include "mucmessageauthor.h"
#include "mucmanager.h"
#include "psievent.h"
#include "tabbablewidget.h"
#include "ui_groupchatdlg.h"
#include "widgets/MamHistorySource.h"

#include <QDialog>
#include <QElapsedTimer>
#include <QHash>
#include <QPointer>
#include <QSet>
#include <QWidget>

class GCMainDlg;
class QAction;
class QMenu;
class MamChatWidget;
class QMimeData;
class HistorySync;
class MessageView;
class PsiAccount;
class PsiCon;
class PsiOptions;
class QColorGroup;
class QRect;

namespace XMPP {
class Message;
class MAMTask;
class DiscoInfoTask;
class EncryptedSession;
class EncryptionJob;
}
using namespace XMPP;

class GCMainDlg : public TabbableWidget {
    Q_OBJECT
    MamChatWidget *nativeTimeline_ = nullptr;
    QHash<QString, XMPP::Jid> formerParticipantAddresses_;
    void showContactContextMenu(const QString &nick, const QPoint &globalPosition);
    QPointer<HistorySync> mamTask_;
    QString mamBeforeId_;
    QSet<QString>         mamSeenBeforeIds_;
    bool mamRefreshTail_ = false;
    qint64 localBeforeId_ = 0;
    bool localExhausted_ = false;
    bool localHistoryLoading_ = false;
    quint64 localHistoryGeneration_ = 0;
    bool mamExhausted_ = false;
    bool mamArchiveReady_ = false;
    void updateDisplayedSync();
    void scheduleOccupantMetadata();
    void requestVisibleOccupantMetadata();
    void resetOccupantMetadata();
    bool needsOccupantAvatar(const QString &nick, const QByteArray &hash) const;
public:
    GCMainDlg(PsiAccount *, const Jid &, TabManager *tabManager);
    ~GCMainDlg();

    PsiAccount *account() const;

    void leave();
    bool hideOnClose() const override;

    void             error(int, const QString &);
    void             gcSelfPresence(const Status &s);
    void             presence(const QString &, const Status &);
    void             message(const Message &, const PsiEvent::Ptr &e = PsiEvent::Ptr());
    void             joined();
    void             setPassword(const QString &);
    const QString   &nick() const;
    const QDateTime &lastMsgTime() const;
    bool             isLastMessageAlert() const;
#ifdef PSI_RC_MUC_RUNTIME_TEST
    Q_INVOKABLE bool rcRosterAlerting() const;
#endif
    MucMessageAuthor::Policy messageAuthorPolicy() const;

    QString     roomDiscoName() const;
    QString     roomDiscoDescription() const;
    bool        isInactive() const;
    QAction    *inviteAction() const;
    QAction    *setTopicAction() const;
    QAction    *configureRoomAction() const;
    void        reactivate();
    void        appendSysMsg(const QString &, bool alert = false);
    void        dispatchMessage(const MessageView &mv, const MessageEvent::Ptr &delivery = {});
    QStringList mucRosterContent() const;
    // Entry point for all outgoing MUC messages, including files, topics and reactions.
    void sendMessage(Message &message);

    // reimplemented
    virtual TabbableWidget::State state() const;
    virtual int                   unreadMessageCount() const;
    int                           unreadIncomingCount() const;
    bool                          hasUnreadIncoming() const;
    const QString                &getDisplayName() const;
    virtual QString               desiredCaption() const;
    virtual void                  setVSplitterPosition(int log, int chat);

protected:
    void setShortcuts();
    void loadOlderMamMessages();
    void loadMamRange(const MamHistorySource::Request &);

    // reimplemented
    void resizeEvent(QResizeEvent *e);
    void dragEnterEvent(QDragEnterEvent *);
    void dropEvent(QDropEvent *);
    void closeEvent(QCloseEvent *);
    void mucInfoDialog(const QString &title, const QString &message, const MUCItem::Actor &actor,
                       const QString &reason);
    void setStatusTabIcon(int status);

signals:
    void aSend(Message &);
    void messagesRead(const Jid &);
    void unreadStateChanged();
    void roomInfoChanged();
    void messageAppended(const QString &, QWidget *);

public slots:
    // reimplemented
    virtual void deactivated();
    virtual void activated();
    virtual void ensureTabbedCorrectly();

    void optionsUpdate();
    void doBookmark();
    void doBookmarkAt(const QPoint &globalPos);

private slots:
    void openURL(const QString &);
    void onNickInsertClick(const QString &nick);
    void scrollUp();
    void scrollDown();
    void mle_returnPressed();
    void openTopic();
    void sendNewTopic(const QMap<LanguageManager::LangId, QString> &topics);
    // void openFind();
    void configureRoom();
    void pa_updatedActivity();
    void goDisc();
    void goConn();
    void goForcedLeave();
    void lv_action(const QString &, const Status &, int);
    void doClear();
    void doClearButton();
    void buildMenu();
    void logSelectionChanged();
    void setConnecting();
    void unsetConnecting();
    void action_error(MUCManager::Action, int, const QString &);
    void updateMucName();
    void updateGCVCard();
    void discoInfoFinished();
    void updateBookmarkIcon();
#ifdef WHITEBOARDING
    void openWhiteboard();
#endif
    void chatEditCreated();
    void sendButtonMenu();
    void editTemplates();
    void doPasteAndSend();
    void sendTemp(const QString &);
    void psButtonEnabled();
    void horizSplitterMoved();
    void setUserListVisible(bool visible);
    void verticalSplitterMoved(int, int);
    void doMinimize();
    void avatarUpdated(const Jid &jid);
    void doContactContextMenu(const QString &nick);

    void outgoingReactions(const QString &messageId, const QSet<QString> &reactions);
    void sendMessageRetraction(const QString &messageId);
    void sendModeratedRetraction(const QString &roomStanzaId);
    bool canModerateMessages() const;

public:
    class Private;
    friend class Private;

private:
    Private         *d;
    Ui::GroupChatDlg ui_;

    bool lastWasEncrypted_ = false;
    QPointer<XMPP::DiscoInfoTask> roomDiscoTask_;
    bool canChangeTopic() const;
    bool topicModeratorsOnly_ = false;
    bool roomInfoKnown_ = false;
    bool roomMembersOnly_ = false;
    bool roomNonAnonymous_ = false;
    QAction *encryptionAction_ = nullptr;
    QMenu *encryptionMenu_ = nullptr;
    QPointer<QObject> roomEncryptionScope_;
    QStringList uncoveredRoomRecipients_;
    QString activeRoomMethod_;

    QPointer<XMPP::EncryptedSession> roomEncryptionSession_;
    QMetaObject::Connection roomMembershipInvalidated_;
    QMetaObject::Connection roomMethodUnregistered_;
    QSet<XMPP::EncryptionJob *> pendingEncryptedMessages_;
    QHash<QString, QElapsedTimer> pendingEchoTimers_;
    void closeRoomEncryptionSession();
    void cancelPendingEncryptedMessages();
    QString roomEncryptionError(const QString &methodId) const;
    void buildEncryptionMenu();
    void invalidateRoomConfiguration();
    void updateEncryptionAction();
    void shareFiles(const QMimeData *data = nullptr);
    void prepareEncryptedGroupchat(const Message &message, const QString &methodId, bool allowTrustPrompt);
    void sendEncryptedGroupchat(const Message &message, const QString &methodId, const QList<Jid> &members,
                                bool allowTrustPrompt);

    void doAlert();
    void appendMessage(const Message &, bool, const MessageEvent::Ptr &delivery = {});
    void setLooks();
    void setToolbuttons();
    void updateUserListButton();

    void mucKickMsgHelper(const QString &nick, const Status &s, const QString &nickJid, const QString &title,
                          const QString &youSimple, const QString &youBy, const QString &someoneSimple,
                          const QString &someoneBy);

    void contextMenuEvent(QContextMenuEvent *);

    inline XMPP::Jid jidForNick(const QString &nick) const;

    void setMucSelfAvatar();
    void updateIdentityVisibility();
    void updateCounter();
    void updateConfiguration();
};

#endif // GROUPCHATDLG_H
