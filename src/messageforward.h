// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "chatreply.h"
#include "messagefileshares.h"
#include <iris/xmpp_forwarding.h>
#include <iris/xmpp_htmlelement.h>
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

inline bool restricted(const XMPP::Message &message)
{
    return message.processingHints().testFlag(XMPP::Message::NoCopy)
        || message.decryptionFailure() != XMPP::Message::DecryptionFailure::None
        || MessageFileShares::requiresEncryption(message)
        || MessageFileShares::containsKey(message.body(message.lang()))
        || (message.containsHTML() && MessageFileShares::containsKey(message.html().toString("span")))
        || (MessageFileShares::hasFileShares(message) && !MessageFileShares::collect(message).files.isEmpty());
}

// Null asks the renderer for visible text only. A non-null empty value
// explicitly forbids forwarding, including any nested preview.
inline QString sourceText(const XMPP::Message &message, bool filtered, bool rich)
{
    if (filtered || restricted(message) || (hasQuote(message) && restricted(message.forwarded().message())))
        return QStringLiteral("");
    if (rich)
        return {};
    return hasQuote(message) ? plainText(message) : messageReplyBody(message);
}

inline XMPP::Message compose(const XMPP::Jid &to, const XMPP::Jid &from, const QString &originalId,
                             const QString &text, const QDateTime &timestamp, bool structured)
{
    if (text.trimmed().isEmpty() || MessageFileShares::containsKey(text))
        return {};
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
