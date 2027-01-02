/*
 * messageview.h - message data for chatview
 * Copyright (C) 2010-2017  Sergey Ilinykh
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

#ifndef MESSAGEVIEW_H
#define MESSAGEVIEW_H
#include "chatreply.h"
#include "forwardselection.h"
#include "messagestate.h"

#include "filesharingitem.h"
#include "iris/xmpp_message.h"

#include <QDateTime>
#include <QVariantMap>
#include <QSharedDataPointer>
#include <QSharedPointer>

class MessageView {
public:
    enum Type {
        Message,
        System,
        Status,
        Subject,
        MUCJoin,
        MUCPart,
        NickChange,
        FileTransferRequest,
        FileTransferFinished,
        Reactions,
        MessageRetraction,
        DeliveryReceipt,
        DisplayedMarker,
        MessageSecurity // Outgoing message: whether it went out encrypted.
    };

    enum Flag {
        Emote            = 0x1,
        Alert            = 0x2,
        Local            = 0x4,
        Spooled          = 0x8,
        AwaitingReceipt  = 0x10,
        HideStatusChange = 0x20,
        HideJoinLeave    = 0x40,
        Edited           = 0x80,
        SecurityKnown    = 0x100,
        Encrypted        = 0x200,
        Draft            = 0x400,
    };
    Q_DECLARE_FLAGS(Flags, Flag)

    MessageView(Type);

    static MessageView fromPlainText(const QString &, Type);
    static MessageView fromHtml(const QString &, Type);

    static MessageView systemMessage(const QString &message) { return fromPlainText(message, System); }
    static MessageView subjectMessage(const QString &subject, const QString &prefix = QString());

    // accepts plain/text nick, plain/text status and rich/text statusText
    static MessageView statusMessage(const QString &nick, int status, const QString &statusText = QString(),
                                     int priority = 0);

    // accepts plain/text nick, plain/text status and rich/text statusText
    static MessageView mucJoinMessage(const QString &nick, int status, const QString &message,
                                      const QString &statusText = QString(), int priority = 0);
    static MessageView mucPartMessage(const QString &nick, const QString &message = QString(),
                                      const QString &statusText = QString());
    static MessageView nickChangeMessage(const QString &nick, const QString &newNick);
    static MessageView reactionsMessage(const QString &nick, const QString &targetMessageId,
                                        const QSet<QString> &reactions);
    static MessageView retractionMessage(const QString &targetMessageId);
    // Protocol events update an existing row; they never create a text row.
    static MessageView receiptMessage(const QString &targetMessageId)
    {
        MessageView mv(DeliveryReceipt);
        mv.setMessageId(targetMessageId);
        return mv;
    }
    static MessageView displayedMarkerMessage(const QString &targetMessageId)
    {
        MessageView mv(DisplayedMarker);
        mv.setMessageId(targetMessageId);
        return mv;
    }
    static bool    protocolMessage(const XMPP::Message &, bool local, MessageView &);
    static QString reactionTarget(const XMPP::Message &);
    static QString retractionTarget(const XMPP::Message &);
    void setReplyMetadata(const XMPP::Message &);
    // XEP-0393 sender-requested suppression of styling.
    bool stylingDisabled() const { return _stylingDisabled; }
    void setStylingDisabled(bool disabled) { _stylingDisabled = disabled; }
    // XEP-0297 carries a quotation, never a reference to a local message.
    const ChatReply &forwardedQuote() const;
    const ChatReply &reply() const;
    void setReply(const ChatReply &);
    const QString &replyFormattedText() const;
    bool hasReplyFallback() const;

    Type type() const { return _type; }
    const QString &forwardSource() const { return payload_ ? payload_->forwardSource : emptyString(); }
    QSharedPointer<const ForwardFiles> forwardFiles() const { return payload_ ? payload_->forwardFiles : nullptr; }
    QByteArray forwardStyles() const { return payload_ ? payload_->forwardStyles : QByteArray(); }
    void setForwardSource(const XMPP::Message &message, bool filtered, bool rich);
    const QString &text() const { return payload_ ? payload_->text : emptyString(); }
    void setText(const QString &text) { payload().text = text; }
    const QString &userText() const { return payload_ ? payload_->userText : emptyString(); }
    void setUserText(const QString &text) { payload().userText = text; }

    void setPlainText(const QString &);
    void setHtml(const QString &);
    // Keep routing, flags and chronology after releasing all presentation.
    void discardHistoryPayload() { payload_ = nullptr; }
    void restoreHistoryPayload(const MessageView &source) { payload_ = source.payload_; }
    void setSessionOnlyHistory(bool value) { sessionOnlyHistory_ = value; }
    bool sessionOnlyHistory() const { return sessionOnlyHistory_; }
    bool canReloadHistoryPayload() const { return reloadableHistoryPayload_; }
    void preserveHistoryPayload() { reloadableHistoryPayload_ = false; }
    QString formattedText() const;
    QString formattedUserText() const;
    bool    hasStatus() const;

    inline const Flags &flags() const { return _flags; }

    inline void setAlert(bool state = true) { _flags.setFlag(Alert, state); }
    inline bool isAlert() const { return bool(_flags & Alert); }
    inline void setLocal(bool state = true) { _flags.setFlag(Local, state); }
    inline bool isLocal() const { return bool(_flags & Local); }
    inline void setEmote(bool state = true) { _flags.setFlag(Emote, state); }
    inline bool isEmote() const { return bool(_flags & Emote); }
    inline void setSpooled(bool state = true) { _flags.setFlag(Spooled, state); }
    inline bool isSpooled() const { return bool(_flags & Spooled); }
    inline void setEdited(bool edited = true) { _flags.setFlag(Edited, edited); }
    // Whether the message travelled encrypted. Unknown until set: a freshly
    // sent message learns it only when its encryption job finishes.
    inline void setEncrypted(bool encrypted, const QString &protocol = {})
    {
        _flags.setFlag(SecurityKnown);
        _flags.setFlag(Encrypted, encrypted);
        _encryptionProtocol = encrypted ? protocol : QString();
    }
    inline bool           isSecurityKnown() const { return bool(_flags & SecurityKnown); }
    inline bool           isEncrypted() const { return bool(_flags & Encrypted); }
    inline const QString &encryptionProtocol() const { return _encryptionProtocol; }
    static MessageView    securityMessage(const QString &messageId, bool encrypted, const QString &protocol)
    {
        MessageView mv(MessageSecurity);
        mv.setMessageId(messageId);
        mv.setEncrypted(encrypted, protocol);
        return mv;
    }
    inline bool isDraft() const { return bool(_flags & Draft); }
    inline void setDraft(bool draft = true) { _flags.setFlag(Draft, draft); }
    inline bool isEdited() const { return bool(_flags & Edited) || _messageState.testFlag(MessageState::Edited); }
    void setMessageState(MessageState::Flags state) { _messageState = state; }
    MessageState::Flags messageState() const { return _messageState; }
    inline void setAwaitingReceipt(bool b = true) { _flags.setFlag(AwaitingReceipt, b); }
    inline bool isAwaitingReceipt() const { return bool(_flags & AwaitingReceipt); }
    inline void setMarkable(bool markable = true) { _markable = markable; }
    inline bool isMarkable() const { return _markable; }
    inline void setStatusChangeHidden(bool b = true) { _flags.setFlag(HideStatusChange, b); }
    inline bool isStatusChangeHidden() const { return bool(_flags & HideStatusChange); }
    inline void setJoinLeaveHidden(bool b = true) { _flags.setFlag(HideJoinLeave, b); }
    inline bool isJoinLeaveHidden() const { return bool(_flags & HideJoinLeave); }

    inline void setStatus(int s) { _status = s; }
    inline int  status() const { return _status; }
    inline void setStatusPriority(int s) { _statusPriority = s; }
    inline int  statusPriority() const { return _statusPriority; }

    inline void                            setNick(const QString &nick) { _nick = nick; }
    inline const QString                  &nick() const { return _nick; }
    inline void                            setMessageId(const QString &id) { _messageId = id; }
    inline const QString                  &thread() const { return _thread; }
    inline const QString                  &messageId() const { return _messageId; }
    // Verified archive UID from a MAM result; never substitute for stanza id.
    inline void                            setArchiveId(const QString &id) { _archiveId = id; }
    inline const QString                  &archiveId() const { return _archiveId; }
    void setDisplayedSyncId(const QString &id) { displayedSyncId_ = id; }
    const QString &displayedSyncId() const { return displayedSyncId_; }
    void setHistoryId(qint64 id) { _historyId = id; }
    qint64 historyId() const { return _historyId; }
    void setRevisionEventId(qint64 id) { revisionEventId_ = id; }
    qint64 revisionEventId() const { return revisionEventId_ > 0 ? revisionEventId_ : historyId(); }
    void                                   setRevisionTime(const QDateTime &time) { _revisionTime = time; }
    QDateTime revisionTime() const { return _revisionTime.isValid() ? _revisionTime : _dateTime; }
    void      setReactionTargetId(const QString &id) { _reactionTargetId = id; }
    QString   reactionTargetId() const { return _reactionTargetId; }
    void      setRetractionTargetId(const QString &id) { _retractionTargetId = id; }
    QString   retractionTargetId() const { return _retractionTargetId; }
    void setRoomStanzaId(const QString &id) { roomStanzaId_ = id; }
    QString roomStanzaId() const { return roomStanzaId_; }
    void setMucAuthor(const QString &author) { mucAuthor_ = author; }
    const QString &mucAuthor() const { return mucAuthor_; }
    void setModeratedRetraction(bool value = true) { moderatedRetraction_ = value; }
    bool isModeratedRetraction() const { return moderatedRetraction_; }
    inline void                            setUserId(const QString &id) { _userId = id; }
    inline const QString                  &userId() const { return _userId; }
    inline void                            setDateTime(const QDateTime &dt) { _dateTime = dt; }
    inline const QDateTime                &dateTime() const { return _dateTime; }
    inline void                            setReplaceId(const QString &id)
    {
        _replaceId = id;
        if (!id.isEmpty())
            setEdited();
    }
    inline const QString                  &replaceId() const { return _replaceId; }
    void setQuoteId(const QString &id) { protocol().quoteId = id; }
    const QString &quoteId() const { return protocol_ ? protocol_->quoteId : emptyString(); }
    void setRetractionId(const QString &id) { protocol().retractionId = id; }
    const QString &retractionId() const { return protocol_ ? protocol_->retractionId : emptyString(); }
    void addReference(FileSharingItem *fsi) { payload().references.append(fsi); }
    const QList<FileSharingItem *> &references() const
    {
        static const QList<FileSharingItem *> empty;
        return payload_ ? payload_->references : empty;
    }
    void setReactionsId(const QString &id) { protocol().reactionsId = id; }
    const QString &reactionsId() const { return protocol_ ? protocol_->reactionsId : emptyString(); }
    void setReactions(const QSet<QString> &values) { protocol().reactions = values; }
    const QSet<QString> &reactions() const
    {
        static const QSet<QString> empty;
        return protocol_ ? protocol_->reactions : empty;
    }

private:
    QString roomStanzaId_;
    QString mucAuthor_;
    bool moderatedRetraction_ = false;
    Type                     _type;
    Flags                    _flags;
    MessageState::Flags      _messageState;
    int                      _status;
    int                      _statusPriority;
    QString                  _messageId;
    QString                  _thread;
    QString                  _archiveId;
    QString                  displayedSyncId_;
    qint64                   _historyId = 0;
    QString                  _userId;   // TODO: convert to XMPP::Jid, only used in message corrections as of now
    QString                  _nick;     // rich / as is
    QDateTime                _dateTime;
    QDateTime                _revisionTime;
    QString                  _reactionTargetId;
    QString                  _retractionTargetId;
    QString                  _replaceId;
    struct ReplyData : QSharedData {
        ChatReply reply;
        QString formatted;
        bool hasFallback = false;
    };
    struct Payload : QSharedData {
        QString text, userText, forwardSource;
        QByteArray forwardStyles;
        QSharedPointer<const ForwardFiles> forwardFiles;
        QList<FileSharingItem *> references;
        QSharedDataPointer<ReplyData> reply;
        QSharedPointer<const ChatReply> forwarded;
    };
    struct Protocol : QSharedData {
        QString quoteId, retractionId, reactionsId;
        QSet<QString> reactions;
    };
    QSharedDataPointer<Payload> payload_;
    QSharedDataPointer<Protocol> protocol_;
    Payload &payload()
    {
        if (!payload_)
            payload_ = new Payload;
        return *payload_;
    }
    Protocol &protocol()
    {
        if (!protocol_)
            protocol_ = new Protocol;
        return *protocol_;
    }
    static const QString &emptyString()
    {
        static const QString empty;
        return empty;
    }
    bool                     _markable = false;
    qint64 revisionEventId_ = 0;
    bool                     sessionOnlyHistory_ = false;
    bool                     reloadableHistoryPayload_ = true;
    bool                     _stylingDisabled = false;
    QString                  _encryptionProtocol;
};

Q_DECLARE_OPERATORS_FOR_FLAGS(MessageView::Flags)

#endif // MESSAGEVIEW_H
