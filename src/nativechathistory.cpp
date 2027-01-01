/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "nativechathistory.h"
#include "chatmessagecontent.h"
#include "eventdb.h"
#include "filesharingmanager.h"
#include "historysync.h"
#include "iris/xmpp_htmlelement.h"
#include "messagefileshares.h"
#include "messageforward.h"
#include "translationmanager.h"
#include "messageview.h"
#include "mucmessageauthor.h"
#include "psiaccount.h"
#include "psioptions.h"
#include "widgets/MamChatWidget.h"
#include <QPointer>
#ifdef PSI_PLUGINS
#include "pluginmanager.h"
#endif

void appendLiveHistoryMessage(MamChatWidget *timeline, const MessageView &view, const MessageEvent::Ptr &delivery)
{
    if (!timeline)
        return;
    const QPointer<MamChatWidget> target(timeline);
    const auto generation = target->historyGeneration();
    quint64 payloadRevision = 0;
    const auto key = target->appendMessage(view, &payloadRevision);
    if (!target || target->historyGeneration() != generation || !delivery || key.isEmpty() || payloadRevision == 0)
        return;
    const auto commit = delivery->historyCommit();
    if (!commit)
        return;
    if (view.isLocal() && !timeline->isGroupChat()) {
        delivery->setSendRetryHandler([target, generation, key, payloadRevision](MessageEvent::SendRetry retry) {
            return target && target->offerSendRetry(generation, key, payloadRevision, std::move(retry));
        });
    }
    // The context disconnects on teardown; the generation rejects clears.
    if (commit->pending()) {
        QObject::connect(commit.data(), &MessageHistoryCommit::finished, timeline,
                         [timeline, generation, key, payloadRevision](qint64 id, bool sessionOnly) {
                             timeline->confirmHistoryId(generation, key, payloadRevision, id, sessionOnly);
                         });
    } else {
        timeline->confirmHistoryId(generation, key, payloadRevision, commit->eventId(), commit->sessionOnly());
    }
}

void installNativeHistoryPayloadLoader(MamChatWidget *timeline, PsiAccount *account, bool room,
                                       std::function<XMPP::Jid()> peer, std::function<QString()> ownNick,
                                       std::function<QString(bool)> nickname)
{
    if (!timeline || !account)
        return;
    QPointer<MamChatWidget> target(timeline);
    QPointer<PsiAccount> owner(account);
    timeline->setHistoryPayloadLoader(
        [target, owner, room, peer, ownNick, nickname](const QList<qint64> &ids, MamChatWidget::PayloadResult done) {
            if (!target)
                return;
            if (!owner || !(owner->edb()->features() & EDB::ArchiveCache)) {
                done({}, false);
                return;
            }
            const auto requestedPeer = peer();
            const auto requestedNick = ownNick();
            owner->edb()->requestResolvedHistoryEvents(ids, target,
                [target, owner, room, requestedPeer, requestedNick, nickname, done = std::move(done)]
                (QHash<qint64, EDBItemPtr> records, bool ok) mutable {
                    if (!target)
                        return;
                    if (!owner) {
                        done({}, false);
                        return;
                    }
                    QHash<qint64, MessageView> result;
                    if (ok) {
                        for (auto it = records.cbegin(); it != records.cend(); ++it) {
                            const auto view = nativeLocalHistoryMessage(it.value(), owner, requestedPeer, room,
                                                                       requestedNick, nickname, false);
                            if (view)
                                result.insert(it.key(), *view);
                        }
                    }
                    done(std::move(result), ok);
                }, EDB::HistoryResolution::ExactRevision);
        });
}

MessageView nativeHistoryMessage(PsiAccount *account, const XMPP::Jid &peer, const XMPP::Message &message, bool local, bool applyPlugins)
{
    const bool subject = message.body().isEmpty() && !message.subject().isNull()
        && !MessageFileShares::hasFileShares(message) && !MessageForward::hasQuote(message) && message.html().body().isNull();
    ChatMessageFilter filter;
#ifdef PSI_PLUGINS
    if (account && applyPlugins && !subject) {
        filter = [account, &peer, local](QString &body, QDomElement &html) {
            PluginManager::instance()->appendingChatMessage(account, peer.full(), body, html, local);
        };
    }
#else
    Q_UNUSED(applyPlugins);
#endif
    const auto content = prepareChatMessageContent(subject ? message.subject() : message.body(), message.html(),
        PsiOptions::instance()->getOption("options.html.chat.render").toBool(), filter);
    auto view = MessageView::fromPlainText(content.body, subject ? MessageView::Subject : MessageView::Message);
    if (content.renderHtml)
        view.setHtml(content.html);
    if (content.changedByFilter)
        view.preserveHistoryPayload();
    if (account)
        account->psi()->fileSharingManager()->fillMessageView(view, message, account);
    view.setMarkable(message.isMarkable());
    if (account) {
        const XMPP::Jid issuer(message.type() == XMPP::Message::Type::Groupchat ? peer.bare() : account->jid().bare());
        view.setDisplayedSyncId(message.stanzaId(issuer).id);
    }
    view.setReplyMetadata(message);
    view.setForwardSource(MessageForward::sourceText(message, content.changedByFilter, content.renderHtml, TranslationManager::instance()->currentXMLLanguage()));
    return view;
}

std::optional<MessageView> nativeLocalHistoryMessage(const EDBItemPtr &entry, PsiAccount *account,
                                                     const XMPP::Jid &peer, bool room, const QString &ownNick,
                                                     const std::function<QString(bool)> &nickname, bool applyPlugins)
{
    const auto event = entry->event();
    if (event->type() != PsiEvent::Message)
        return {};
    const auto me = event.staticCast<MessageEvent>();
    const auto message = me->message().displayMessage();
    // Local history is indexed by bare JID. Older versions also stored
    // outbound invitations here, with our account resource as the sender.
    if (room && (message.type() != XMPP::Message::Type::Groupchat || !message.from().compare(peer, false)))
        return {};
    if (room && message.moderatedRetraction().kind == XMPP::Message::ModeratedRetraction::Kind::Action) {
        if (!message.from().isBare())
            return {};
        MessageView event(MessageView::MessageRetraction);
        event.setRetractionId(message.retraction());
        event.setModeratedRetraction();
        return event;
    }
    MessageView protocol(MessageView::System);
    const bool local = room ? !ownNick.isEmpty() && message.from().resource() == ownNick : me->originLocal();
    if (MessageView::protocolMessage(message, local, protocol)) {
        protocol.setMucAuthor(me->mucAuthor());
        return protocol;
    }
    if (entry->protocolOnly())
        return {};
    auto mv = nativeHistoryMessage(account, peer, message, local, applyPlugins);
    mv.setHistoryId(entry->id().toLongLong());
    mv.setRevisionEventId(entry->revisionEventId());
    mv.setMessageState(entry->messageFlags());
    mv.setRevisionTime(entry->revisionTime());
    mv.setReactionTargetId(entry->reactionTarget().isEmpty() ? MessageView::reactionTarget(message)
                                                           : entry->reactionTarget());
    mv.setRetractionTargetId(entry->retractionTarget().isEmpty() ? MessageView::retractionTarget(message)
                                                               : entry->retractionTarget());
    if (room) {
        const auto assigned = message.stanzaId(peer.withResource({})).id;
        mv.setRoomStanzaId(assigned.isEmpty() ? entry->archiveId() : assigned);
        mv.setMucAuthor(me->mucAuthor());
    }
    mv.setEncrypted(message.wasEncrypted(), message.encryptionProtocol());
    mv.setArchiveId(entry->archiveId());
    if (mv.displayedSyncId().isEmpty())
        mv.setDisplayedSyncId(entry->archiveId());
    mv.setMessageId(message.id());
    mv.setReplaceId(message.replaceId());
    mv.setUserId(message.from().full());
    mv.setNick(room ? message.from().resource() : nickname ? nickname(local) : local ? ownNick : peer.full());
    mv.setLocal(local);
    mv.setDateTime(message.timeStamp());
    mv.setSpooled(true);
    mv.setMarkable(message.isMarkable());
    return mv;
}

namespace {
void applyLocalHistoryPage(MamChatWidget *timeline, PsiAccount *account, const QString &peer, bool room,
                           const QString &ownNick, const EDBResult &entries,
                           const std::function<QString(bool)> &nickname)
{
    QList<QPair<QString, MessageView>> page;
    for (const auto &entry : entries) {
        auto mv = nativeLocalHistoryMessage(entry, account, XMPP::Jid(peer), room, ownNick, nickname);
        if (mv)
            page.append(qMakePair(mv->archiveId(), *mv));
    }
    timeline->prependArchivePage(page);
}
}

// A local page is read without executing SQLite on the GUI thread. Its
// presentation projection still runs on the GUI, where account and plugin
// objects are valid. Completion is tied to the lifetime of the timeline.
void prependLocalChatHistoryAsync(MamChatWidget *timeline, PsiAccount *account, const QString &peer, bool room,
                                  const QString &ownNick, qint64 before, bool exhausted,
                                  const std::function<void(qint64, bool, bool)> &finished,
                                  const std::function<QString(bool)> &nickname,
                                  const std::function<bool()> &stillCurrent)
{
    if (!timeline || !account)
        return;
    if (exhausted) {
        finished(before, true, true);
        return;
    }
    QPointer<MamChatWidget> target(timeline);
    QPointer<PsiAccount> owner(account);
    account->edb()->requestLocalHistoryPage(
        account->id(), XMPP::Jid(peer), before, HistorySync::PageSize, timeline,
        [target, owner, peer, room, ownNick, before, finished, nickname, stillCurrent](EDBResult entries, bool success) {
            if (!target || !owner || (stillCurrent && !stillCurrent()))
                return;
            if (!success) {
                finished(before, false, false);
                return; // A failed read is not an archive boundary.
            }
            const bool done = entries.size() < HistorySync::PageSize;
            const qint64 nextBefore = entries.isEmpty() ? before : entries.first()->id().toLongLong();
            applyLocalHistoryPage(target, owner, peer, room, ownNick, entries, nickname);
            finished(nextBefore, done, true);
        });
}

NativeHistoryPage nativeArchivePage(PsiAccount *account, HistorySync *task, const XMPP::Jid &peer, bool room,
                                    const QString &ownNick, const std::function<QString(bool)> &nickname, bool applyPlugins)
{
    NativeHistoryPage page;
    for (const auto &entry : task->entries()) {
        const QString uid = entry.uid;
        if (uid.isEmpty())
            continue;
        page.uids.append(uid);
        if (entry.suppressed)
            continue;
        auto archived = task->message(uid);
        const auto moderation = archived.moderatedRetraction();
        const bool roomSource = room && archived.from().compare(peer, false)
            && archived.type() == XMPP::Message::Type::Groupchat;
        if (moderation.kind == XMPP::Message::ModeratedRetraction::Kind::Action) {
            if (roomSource && archived.from().isBare()) {
                MessageView event(MessageView::MessageRetraction);
                event.setRetractionId(archived.retraction());
                event.setModeratedRetraction();
                page.messages.append(qMakePair(uid, event));
            }
            ++page.protocolEvents;
            continue;
        }
        if (entry.timestamp.isValid())
            archived.setTimeStamp(entry.timestamp);
        QDateTime revisionTime;
        qint64    historyId        = task->eventId(uid);
        MessageState::Flags messageState;
        QString   reactionTarget   = MessageView::reactionTarget(archived);
        QString   retractionTarget = MessageView::retractionTarget(archived);
        if (reactionTarget.isEmpty())
            reactionTarget = uid;
        if (retractionTarget.isEmpty())
            retractionTarget = uid;
        // HistorySync has already resolved the entire page in the SQL
        // worker. Never synchronously query SQLite while painting 40 rows.
        const auto resolved = task->resolvedMessage(uid);
        if (resolved.found) {
            archived = resolved.message;
            historyId = resolved.historyId; // Root ID preserves the original position.
            messageState = resolved.messageState;
            revisionTime = resolved.revisionTime;
            if (!resolved.reactionTarget.isEmpty())
                reactionTarget = resolved.reactionTarget;
            if (!resolved.retractionTarget.isEmpty())
                retractionTarget = resolved.retractionTarget;
        }
        const bool local
            = room ? !ownNick.isEmpty() && archived.from().resource() == ownNick : archived.from().compare(account->jid(), false);
        MessageView protocol(MessageView::System);
        const QString mucAuthor = !room ? QString() : resolved.found ? resolved.mucAuthor
                                                                      : MucMessageAuthor::fromExtra(entry.extra);
        if (MessageView::protocolMessage(archived, local, protocol)) {
            protocol.setMucAuthor(mucAuthor);
            page.messages.append(qMakePair(uid, protocol));
            ++page.protocolEvents;
            continue;
        }
        const bool tombstone = roomSource
            && moderation.kind == XMPP::Message::ModeratedRetraction::Kind::Tombstone;
        if (task->protocolOnly(uid) && !tombstone) {
            ++page.protocolEvents;
            continue;
        }
        if (room && (!archived.from().compare(peer, false) || archived.type() != XMPP::Message::Type::Groupchat))
            continue;
        auto view = tombstone ? MessageView::fromPlainText(QString(), MessageView::Message)
                              : nativeHistoryMessage(account, peer, archived, local, applyPlugins);
        if (room && archived.from().resource().isEmpty() && view.type() == MessageView::Message)
            view = MessageView::fromPlainText(archived.body(), MessageView::System);
        view.setArchiveId(uid);
        if (view.displayedSyncId().isEmpty())
            view.setDisplayedSyncId(uid);
        view.setHistoryId(historyId);
        view.setRevisionEventId(resolved.revisionEventId);
        view.setSessionOnlyHistory(historyId <= 0
            && (!(account->edb()->features() & EDB::ArchiveCache)
                || !(room ? account->mucHistoryLoggingEnabled(peer) : account->directHistoryEnabled(peer))
                || (archived.processingHints() & (XMPP::Message::NoStore | XMPP::Message::NoPermanentStore))));
        if (tombstone) {
            view.setModeratedRetraction();
            messageState |= MessageState::Retracted;
        }
        view.setMessageState(messageState);
        view.setRevisionTime(revisionTime);
        view.setReactionTargetId(reactionTarget);
        view.setRetractionTargetId(retractionTarget);
        if (room) {
            const auto assigned = archived.stanzaId(peer.withResource({})).id;
            view.setRoomStanzaId(assigned.isEmpty() ? uid : assigned);
            view.setMucAuthor(mucAuthor);
        }
        view.setEncrypted(archived.wasEncrypted(), archived.encryptionProtocol());
        view.setMessageId(archived.id());
        view.setReplaceId(archived.replaceId());
        view.setUserId(archived.from().full());
        view.setNick(room ? archived.from().resource() : nickname ? nickname(local) : local ? ownNick : peer.bare());
        view.setLocal(local);
        view.setSpooled(true);
        view.setDateTime(archived.timeStamp());
        if (view.type() == MessageView::Message)
            ++page.visibleMessages;
        page.messages.append(qMakePair(uid, view));
    }
    return page;
}
