/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef MUCALERTPOLICY_H
#define MUCALERTPOLICY_H

#include "chatreply.h"

// Shared MUC highlight policy: a verified reply reference is authoritative;
// id-less plain-text quotes can only be matched by the quoted nickname.
namespace MucAlertPolicy {
// Some Openfire versions report a failed ping as an ordinary kick (307).
// Only filter the exact default reason without a named actor. This is a
// display preference, never a reason to rejoin a room automatically.
inline bool isOpenfirePingTimeout(const QString &reason, bool hasActor)
{
    return !hasActor && reason == QLatin1String("User seems to be unreachable (didn't respond to a ping request).");
}

inline bool quotesSelf(const ChatReply &reply, const QString &ownNick, bool addressedToSelf,
                       bool referencesOwnMessage)
{
    if (ownNick.isEmpty() || !reply.isValid())
        return false;
    if (referencesOwnMessage || (reply.hasReference() && addressedToSelf))
        return true;
    // Never trust the displayed author when a structured reference points
    // elsewhere: that is not evidence that the message quotes us.
    return !reply.hasReference() && reply.to.isEmpty() && !reply.text.isEmpty()
        && reply.author.compare(ownNick, Qt::CaseInsensitive) == 0;
}
}
#endif // MUCALERTPOLICY_H
