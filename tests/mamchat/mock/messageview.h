/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "chatreply.h"
#include "forwardselection.h"
#include "messagestate.h"

// Test-only MessageView contract. Keeps this widget test independent from
// PsiAccount, PsiOptions and the full application while compiling the actual
// MamChatWidget.cpp, LongListWidget.cpp and their real Qt rows.
#include <QDateTime>
#include <QList>
#include <QSet>
#include <QString>

class FileSharingItem;

class MessageView {
public:
    enum Type {
        Message,
        System,
        Reactions,
        MessageRetraction,
        MUCJoin,
        MUCPart,
        Status,
        Subject,
        Urls,
        NickChange,
        FileTransferRequest,
        FileTransferFinished,
        DeliveryReceipt,
        DisplayedMarker,
        MessageSecurity
    };
    explicit MessageView(Type type = Message) : type_(type) { }

    static MessageView mucJoinMessage(const QString &nick, int, const QString &message,
                                      const QString & = {}, int = 0)
    {
        MessageView view(MUCJoin);
        view.setNick(nick);
        view.setPlainText(message);
        return view;
    }

    bool           isJoinLeaveHidden() const { return false; }
    bool           isStatusChangeHidden() const { return false; }
    Type           type() const { return type_; }
    const QString &messageId() const { return id_; }
    void           setMessageId(const QString &id) { id_ = id; }
    void           addReference(FileSharingItem *item) { references_.append(item); }
    const QList<FileSharingItem *> &references() const { return references_; }
    void           setMarkable(bool value = true) { markable_ = value; }
    bool           isMarkable() const { return markable_; }
    bool           stylingDisabled() const { return stylingDisabled_; }
    void           setStylingDisabled(bool disabled) { stylingDisabled_ = disabled; }
    bool           isEmote() const { return emote_; }
    void           setEmote(bool value = true) { emote_ = value; }
    bool           isAlert() const { return alert_; }
    void           setAlert(bool value = true) { alert_ = value; }
    void           setHistoryId(qint64 id) { historyId_ = id; }
    qint64         historyId() const { return historyId_; }
    void setRevisionEventId(qint64 id) { revisionEventId_ = id; }
    qint64 revisionEventId() const { return revisionEventId_ > 0 ? revisionEventId_ : historyId(); }
    void           setRevisionTime(const QDateTime &time) { revisionTime_ = time; }
    QDateTime      revisionTime() const { return revisionTime_.isValid() ? revisionTime_ : when_; }
    void           setReactionTargetId(const QString &id) { target_ = id; }
    QString        reactionTargetId() const { return target_; }
    void           setRetractionTargetId(const QString &id) { retractTarget_ = id; }
    QString        retractionTargetId() const { return retractTarget_; }
    void setRoomStanzaId(const QString &id) { roomStanzaId_ = id; }
    QString roomStanzaId() const { return roomStanzaId_; }
    void setModeratedRetraction(bool value = true) { moderatedRetraction_ = value; }
    bool isModeratedRetraction() const { return moderatedRetraction_; }
    void           setUserId(const QString &id) { userId_ = id; }
    QString        userId() const { return userId_; }
    void           setMucAuthor(const QString &author) { mucAuthor_ = author; }
    const QString &mucAuthor() const { return mucAuthor_; }
    void           setReactionsId(const QString &id) { reactionsId_ = id; }
    QString        reactionsId() const { return reactionsId_; }
    void           setReactions(const QSet<QString> &value) { reactions_ = value; }
    QSet<QString>  reactions() const { return reactions_; }
    const QString &archiveId() const { return archiveId_; }
    void           setArchiveId(const QString &id) { archiveId_ = id; }
    void setDisplayedSyncId(const QString &id) { displayedSyncId_ = id; }
    const QString &displayedSyncId() const { return displayedSyncId_; }
    const QString &replaceId() const { return replaceId_; }
    void           setReplaceId(const QString &id)
    {
        replaceId_ = id;
        if (!id.isEmpty())
            edited_ = true;
    }
    void             setEdited(bool edited = true) { edited_ = edited; }
    bool             isDraft() const { return draft_; }
    void             setDraft(bool draft = true) { draft_ = draft; }
    void             setEncrypted(bool encrypted, const QString &protocol = {})
    {
        securityKnown_      = true;
        encrypted_          = encrypted;
        encryptionProtocol_ = encrypted ? protocol : QString();
    }
    bool           isSecurityKnown() const { return securityKnown_; }
    bool           isEncrypted() const { return encrypted_; }
    const QString &encryptionProtocol() const { return encryptionProtocol_; }
    bool             isEdited() const { return edited_ || messageState_.testFlag(MessageState::Edited); }
    void setMessageState(MessageState::Flags state) { messageState_ = state; }
    MessageState::Flags messageState() const { return messageState_; }
    const QString   &retractionId() const { return retractionId_; }
    void             setRetractionId(const QString &id) { retractionId_ = id; }
    bool             isLocal() const { return local_; }
    void             setLocal(bool local) { local_ = local; }
    void             setSpooled(bool value) { spooled_ = value; }
    bool             isSpooled() const { return spooled_; }
    const QDateTime &dateTime() const { return when_; }
    void             setDateTime(const QDateTime &dateTime) { when_ = dateTime; }
    const QString   &nick() const { return nick_; }
    void             setNick(const QString &nick) { nick_ = nick; }
    const QString   &text() const { return body_; }
    void             setText(const QString &text) { body_ = text; }
    void             setPlainText(const QString &body) { body_ = body; }
    QByteArray forwardStyles() const { return {}; }
    QSharedPointer<const ForwardFiles> file_;
    QSharedPointer<const ForwardFiles> forwardFiles() const { return file_; }
    QString forwardSource_;
    const QString &forwardSource() const { return forwardSource_; }
    void setForwardSource(const QString &source) { forwardSource_ = source; }
    void discardHistoryPayload()
    { file_.clear(); forwardSource_.clear(); body_.clear(); userText_.clear(); reply_ = {}; forwarded_ = {}; replyBody_.clear(); hasReplyFallback_ = false; }
    void restoreHistoryPayload(const MessageView &source)
    {
        file_ = source.file_;
        forwardSource_ = source.forwardSource_;
        body_ = source.body_; userText_ = source.userText_; reply_ = source.reply_; forwarded_ = source.forwarded_;
        replyBody_ = source.replyBody_; hasReplyFallback_ = source.hasReplyFallback_;
        if (references_.isEmpty()) references_ = source.references_;
    }
    void setSessionOnlyHistory(bool value) { sessionOnlyHistory_ = value; }
    bool sessionOnlyHistory() const { return sessionOnlyHistory_; }
    bool canReloadHistoryPayload() const { return reloadableHistoryPayload_; }
    void preserveHistoryPayload() { reloadableHistoryPayload_ = false; }
    QString          formattedText() const { return body_; }
    QString          formattedUserText() const { return userText_; }
    const QString &thread() const { return thread_; }
    void setThread(const QString &thread) { thread_ = thread; }
    const ChatReply &forwardedQuote() const { return forwarded_; }
    void setForwardedQuote(const ChatReply &quote) { forwarded_ = quote; }
    const ChatReply &reply() const { return reply_; }
    void setReply(const ChatReply &reply, const QString &body = {}, bool fallback = false)
    { reply_ = reply; replyBody_ = body; hasReplyFallback_ = fallback; }
    const QString &replyBody() const { return replyBody_; }
    QString replyFormattedText() const { return replyBody_.toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>")); }
    bool hasReplyFallback() const { return hasReplyFallback_; }
    void             setUserText(const QString &text) { userText_ = text; }

private:
    QList<FileSharingItem *> references_;
    ChatReply reply_, forwarded_;
    QString thread_;
    QString replyBody_;
    bool hasReplyFallback_ = false;
    QDateTime     revisionTime_;
    QString       target_, retractTarget_, userId_, reactionsId_, roomStanzaId_, mucAuthor_;
    QSet<QString> reactions_;
    qint64        historyId_ = 0;
    MessageState::Flags messageState_;
    Type          type_;
    QString       id_;
    QString       archiveId_, displayedSyncId_;
    QString       replaceId_;
    QString       retractionId_;
    QString       body_;
    QString       userText_;
    QString       nick_;
    QDateTime     when_;
    bool          moderatedRetraction_ = false;
    qint64 revisionEventId_ = 0;
    bool          sessionOnlyHistory_ = false;
    bool          reloadableHistoryPayload_ = true;
    bool          local_   = false;
    bool          spooled_ = false;
    bool          edited_  = false;
    bool          draft_   = false;
    bool          markable_ = false;
    bool          stylingDisabled_ = false;
    bool          emote_ = false;
    bool          alert_ = false;
    bool          securityKnown_ = false;
    bool          encrypted_     = false;
    QString       encryptionProtocol_;
};
