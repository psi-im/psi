// SPDX-License-Identifier: GPL-2.0-or-later
#include "psidisplayedsync.h"

#include "eventdb.h"
#include "messagefileshares.h"
#include "profiles.h"
#include "psiaccount.h"
#include "psioptions.h"
#include "iris/xmpp_client.h"
#include "iris/xmpp_mds.h"
#include "iris/xmpp_pubsub.h"
#include "iris/xmpp_serverinfomanager.h"
#include "iris/xmpp_stanza.h"
#include "iris/xmpp_task.h"

#include <QDomDocument>
#include <QLoggingCategory>

Q_LOGGING_CATEGORY(mdsLog, "psi.mds")

using namespace XMPP;

PsiDisplayedSync::PsiDisplayedSync(PsiAccount &account) : QObject(&account), account_(account)
{
    auto *info = account_.serverInfoManager();
    connect(info, &ServerInfoManager::accountDiscoveryFinished, this, &PsiDisplayedSync::start);
    connect(info, &ServerInfoManager::featuresChanged, this, &PsiDisplayedSync::start);
    connect(account_.client()->pubSubManager(), &PubSubManager::eventReceived, this,
            [this](const Jid &sender, const PubSubEvent &event) {
                if (!sessionActive_ || !account_.isAvailable()
                    || !MessageDisplayedSync::isOwnNotification(sender, account_.jid(), event))
                    return;
                for (const auto &item : event.items())
                    receiveItem(item);
            });
}

QString PsiDisplayedSync::notificationFeature()
{
    return MessageDisplayedSync::node() + QStringLiteral("+notify");
}

void PsiDisplayedSync::beginSession(const Jid &owner)
{
    endSession();
    if (owner_ != owner.bare()) {
        owner_ = owner.bare();
        states_.clear();
        times_.clear();
    }
    sessionActive_ = true;
}

void PsiDisplayedSync::endSession()
{
    ++generation_;
    sessionActive_ = fetching_ = ready_ = false;
    publishing_.clear();
    resolving_.clear();
}

namespace {
QString conversationKey(const Jid &chat, bool room)
{
    return chat.full() + QLatin1Char('\n') + (room ? QLatin1Char('1') : QLatin1Char('0'));
}
}

bool PsiDisplayedSync::ready() const
{
    return sessionActive_ && account_.isAvailable() && ready_;
}

void PsiDisplayedSync::start()
{
    const auto *info = account_.serverInfoManager();
    if (!sessionActive_ || !account_.isAvailable() || ready_ || fetching_
        || info->accountDiscovery() != ServerInfoManager::AccountDiscovery::Succeeded
        || !info->hasPEP()
        || !info->accountFeatures().test("http://jabber.org/protocol/pubsub#publish-options"))
        return;

    fetching_ = true;
    const auto generation = generation_;
    auto *task = account_.client()->pubSubManager()->items(Jid(), MessageDisplayedSync::node());
    connect(task, &Task::finished, this, [this, task, generation] {
        if (generation != generation_ || !account_.isAvailable())
            return;
        fetching_ = false;
        // A nonexistent node is the normal first-use case. Do not publish on
        // a transport or authorization failure: catch-up must finish first.
        if (!task->success() && task->error().condition != Stanza::Error::ErrorCond::ItemNotFound) {
            qCWarning(mdsLog) << "MDS initial fetch failed:" << task->statusString();
            return;
        }
        if (task->success())
            for (const auto &item : task->items())
                receiveItem(item);
        ready_ = true;
        emit readyChanged();
    });
    task->go(true);
}

QStringList PsiDisplayedSync::ids(const Jid &chat, bool room) const
{
    return states_.value(conversationKey(chat, room));
}

void PsiDisplayedSync::remember(const Jid &chat, bool room, const QString &stanzaId)
{
    auto &ids = states_[conversationKey(chat, room)];
    if (ids.contains(stanzaId))
        return;
    ids.append(stanzaId);
    // Notifications carry opaque IDs, not an ordering. Let the corresponding
    // conversation resolve them against its history; never compare ID strings.
    if (ids.size() > 64)
        ids.removeFirst();
    const auto key = conversationKey(chat, room);
    ++resolving_[key];
    emit stateChanged(chat, room);
    // An unopened conversation may already have the exact anchor in its
    // persistent archive. Resolve it off the GUI thread rather than guessing
    // a position from the opaque ID or clearing the entire unread queue.
    const HistoryArchive::Key archive { account_.id(), room ? chat.bare() : account_.jid().bare(), chat.full(),
                                       room, room ? EDB::GroupChat : chat.isBare() ? EDB::Contact : EDB::GroupChatContact };
    const auto generation = generation_;
    account_.edb()->requestArchivedEvent(archive, stanzaId, {}, this,
        [this, chat, room, stanzaId, generation, key](EDBItemPtr entry, bool success) {
            if (generation != generation_)
                return;
            if (success && entry && !entry->protocolOnly() && entry->event()
                && entry->event()->type() == PsiEvent::Message && entry->archiveId() == stanzaId) {
                const auto message = entry->event().staticCast<MessageEvent>()->message().displayMessage();
                notePosition(chat, room, stanzaId, message.timeStamp());
            }
            if (--resolving_[key] == 0) {
                resolving_.remove(key);
                emit stateChanged(chat, room);
            }
        });
    // Live deliveries may not have an archive_items association yet.
    const Jid issuer(room ? chat.bare() : account_.jid().bare());
    for (const auto &queued : account_.eventQueue()->eventsFor(chat, !chat.isBare())) {
        const auto &event = queued.second;
        if (!event || event->type() != PsiEvent::Message)
            continue;
        const auto message = event.staticCast<MessageEvent>()->message().displayMessage();
        if ((message.type() == Message::Type::Groupchat) == room
            && (room || !chat.isBare() || (!message.hasMUCUser() && !account_.findGCContact(message.from())))
            && message.stanzaId(issuer).id == stanzaId) {
            notePosition(chat, room, stanzaId, message.timeStamp());
            break;
        }
    }
}

QDateTime PsiDisplayedSync::knownTime(const Jid &chat, bool room) const
{
    return times_.value(conversationKey(chat, room));
}

void PsiDisplayedSync::notePosition(const Jid &chat, bool room, const QString &stanzaId, const QDateTime &time)
{
    if (!time.isValid() || stanzaId.isEmpty())
        return;
    auto &known = times_[conversationKey(chat, room)];
    if (known.isValid() && time < known)
        return;
    known = time;

    const Jid issuer(room ? chat.bare() : account_.jid().bare());
    const bool logged = (!room && chat.isBare() ? account_.directHistoryEnabled(chat) : account_.userAccount().opt_log)
        && (!room || (account_.mucHistoryLoggingEnabled(chat) && (account_.edb()->features() & EDB::ArchiveCache)))
        && (chat.isBare() || (PsiOptions::instance()->getOption("options.history.store-muc-private").toBool()
                             && (account_.edb()->features() & EDB::PrivateContacts)));
    bool changed = false;
    for (const auto &queued : account_.eventQueue()->eventsFor(chat, !chat.isBare())) {
        const auto &event = queued.second;
        if (!event || event->type() != PsiEvent::Message || event->originLocal())
            continue;
        const auto me = event.staticCast<MessageEvent>();
        const auto message = me->message().displayMessage();
        if ((message.type() == Message::Type::Groupchat) != room
            || (!room && message.type() != Message::Type::Chat && message.type() != Message::Type::Normal)
            || (!room && chat.isBare() && (message.hasMUCUser() || account_.findGCContact(message.from())))
            || !message.invite().isEmpty() || !message.mucInvites().isEmpty() || !message.rosterExchangeItems().isEmpty()
            || (message.body().isEmpty() && !MessageFileShares::hasFileShares(message))
            || (!logged && !me->sentToChatWindow())
            || message.stanzaId(issuer).id.isEmpty())
            continue;
        // Do not discard an unanchored delivery, or another event with an
        // equal timestamp whose relative archive order is not established.
        if (message.stanzaId(issuer).id == stanzaId
            || (message.timeStamp().isValid() && message.timeStamp() < time)) {
            account_.eventQueue()->dequeue(event);
            changed = true;
        }
    }
    if (changed)
        emit unreadQueueChanged(chat);
}

void PsiDisplayedSync::receiveItem(const PubSubItem &item)
{
    MessageDisplayedSync::State state;
    const Jid account(account_.jid().bare());
    const Jid chat(item.id());
    bool room = false;
    if (!MessageDisplayedSync::parseItem(item, account, &state)) {
        // A room may not have been joined yet. Retain its candidate separately
        // from direct-chat state; only a MUC timeline can consume it.
        if (!chat.isBare() || !MessageDisplayedSync::parseItem(item, chat, &state))
            return;
        room = true;
    }
    remember(state.chat, room, state.stanzaId.id);
}

void PsiDisplayedSync::publish(const Jid &chat, bool room, const QString &stanzaId, const QDateTime &time)
{
    if (!ready() || !chat.isValid() || chat.isEmpty() || (room && !chat.isBare())
        || stanzaId.isEmpty() || !time.isValid()
        || time < knownTime(chat, room))
        return;
    const auto key = conversationKey(chat, room);
    if (publishing_.contains(key) || resolving_.contains(key) || states_.value(key).contains(stanzaId))
        return;
    QDomDocument doc;
    const auto payload = MessageDisplayedSync::payload(doc, { room ? chat : Jid(account_.jid().bare()), stanzaId });
    if (payload.isNull())
        return;
    publishing_.insert(key);
    const auto generation = generation_;
    auto *task = account_.client()->pubSubManager()->publish(Jid(), MessageDisplayedSync::node(),
        PubSubItem(chat.full(), payload), MessageDisplayedSync::publishOptions());
    connect(task, &Task::finished, this, [this, task, key, chat, room, stanzaId, time, generation] {
        if (generation != generation_)
            return;
        publishing_.remove(key);
        if (!task->success())
            qCWarning(mdsLog) << "MDS publication failed:" << task->statusString();
        if (task->success() && ready()) {
            notePosition(chat, room, stanzaId, time);
            const bool alreadyKnown = states_.value(key).contains(stanzaId);
            remember(chat, room, stanzaId);
            if (alreadyKnown)
                emit stateChanged(chat, room);
        }
    });
    task->go(true);
}

