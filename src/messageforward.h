// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "chatreply.h"
#include <iris/xmpp_forwarding.h>
#include <QCoreApplication>

namespace MessageForward {
inline bool hasQuote(const XMPP::Message &message)
{
    return !message.isNull() && message.forwarded().type() == XMPP::Forwarding::ForwardedMessage
        && !message.forwarded().message().body().isEmpty();
}

// Quoted authors and IDs are supplied by the forwarding party. Keep the
// reference fields empty so this can never resolve to another local message.
inline ChatReply quote(const XMPP::Message &message)
{
    ChatReply result;
    if (!hasQuote(message))
        return result;
    const auto &forward = message.forwarded();
    const auto  source  = forward.message();
    result.author = source.from().isValid() && !source.from().isEmpty()
        ? QCoreApplication::translate("MessageForward", "Forwarded from %1").arg(source.from().full())
        : QCoreApplication::translate("MessageForward", "Forwarded message");
    result.text      = source.body();
    result.timestamp = forward.timeStamp().toLocalTime();
    return result;
}

inline QString plainText(const XMPP::Message &message)
{
    auto quoted = quote(message);
    if (!quoted.isValid())
        return message.body();
    quoted.text.replace(QLatin1Char('\n'), QStringLiteral("\n> "));
    auto text = quoted.author + QStringLiteral("\n> ") + quoted.text;
    if (!message.body().isEmpty())
        text += QLatin1Char('\n') + message.body();
    return text;
}

inline XMPP::Message compose(const XMPP::Jid &to, const XMPP::Jid &from, const QString &originalId,
                             const QString &text, const QDateTime &timestamp, bool structured)
{
    XMPP::Message original;
    original.setFrom(from);
    original.setId(originalId);
    original.setOriginId({});
    original.setBody(text);
    XMPP::Forwarding forward;
    forward.setType(XMPP::Forwarding::ForwardedMessage);
    forward.setTimeStamp(timestamp);
    forward.setMessage(original);

    XMPP::Message message(to);
    message.setType(XMPP::Message::Type::Chat);
    message.setForwarded(forward);
    if (!structured) {
        message.setBody(plainText(message));
        message.setForwarded({});
    }
    return message;
}
} // namespace MessageForward
