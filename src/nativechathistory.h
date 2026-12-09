/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <QString>
#include <functional>
#include <optional>
#include "eventdb.h"
#include "messageview.h"
class MamChatWidget;
class PsiAccount;
class MessageView;
namespace XMPP {
class Message;
class Jid;
}

// Attach the exact live event's EDB acknowledgement to the row created by
// this delivery. The widget remains independent of account/event types.
void appendLiveHistoryMessage(MamChatWidget *, const MessageView &, const MessageEvent::Ptr & = {});

// Existing async EDB resolution supplies evicted bodies by committed event ID.
void installNativeHistoryPayloadLoader(MamChatWidget *, PsiAccount *, bool room,
                                       std::function<XMPP::Jid()> peer,
                                       std::function<QString()> ownNick,
                                       std::function<QString(bool)> nickname = {});

// The same content/extension projection is used for EDB and MAM replay.
MessageView nativeHistoryMessage(PsiAccount *, const XMPP::Jid &peer, const XMPP::Message &, bool local,
                                 bool applyPlugins = true);

// One canonical EDB projection, shared by live and detached history views.
std::optional<MessageView> nativeLocalHistoryMessage(const EDBItemPtr &, PsiAccount *, const XMPP::Jid &peer,
                                                     bool room, const QString &ownNick,
                                                     const std::function<QString(bool)> &nickname = {},
                                                     bool applyPlugins = true);

// Presentation adapter for the existing EDB, with a separate local keyset
// cursor. Local-only originals remain reachable after MAM reaches its start.
// In a conversation, `nickname` names the sender as the dialog does (its own
// nick or the contact's name); without it, the peer's address is used.
void prependLocalChatHistoryAsync(MamChatWidget *, PsiAccount *, const QString &peer, bool room,
                                  const QString &ownNick, qint64 before, bool exhausted,
                                  const std::function<void(qint64 nextBefore, bool exhausted, bool success)> &finished,
                                  const std::function<QString(bool)> &nickname = {},
                                  const std::function<bool()> &stillCurrent = {});

#include <QStringList>
class HistorySync;
struct NativeHistoryPage {
    QList<QPair<QString, MessageView>> messages;
    QStringList                        uids;
    int                                visibleMessages = 0, protocolEvents = 0;
};
// Canonical replay projection shared by cursor pages and random-seek islands.
NativeHistoryPage nativeArchivePage(PsiAccount *, HistorySync *, const XMPP::Jid &peer, bool room,
                                    const QString &ownNick, const std::function<QString(bool)> &nickname = {},
                                    bool applyPlugins = true);
