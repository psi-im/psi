// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <iris/xmpp_jid.h>
#include <QCache>
#include <QDomElement>

// A self-addressed chat may come back both directly and inside a carbon.
// Keep only recent IDs and the exact sending resource, never message content.
class SelfChatEcho {
public:
    static bool isDirectMessage(const QDomElement &stanza)
    {
        if (stanza.tagName() != QLatin1String("message"))
            return false;
        const auto type = stanza.attribute(QStringLiteral("type"));
        return type.isEmpty() || type == QLatin1String("normal") || type == QLatin1String("chat");
    }

    void remember(const XMPP::Jid &sender, const XMPP::Jid &recipient, const QString &id)
    {
        if (!id.isEmpty() && !sender.resource().isEmpty() && sender.compare(recipient, false))
            senders_.insert(id, new XMPP::Jid(sender));
    }

    bool matches(const XMPP::Jid &from, const XMPP::Jid &to, const QString &id) const
    {
        const auto *sender = senders_.object(id);
        return sender && *sender == from && sender->compare(to, false);
    }

private:
    QCache<QString, XMPP::Jid> senders_ { 256 };
};
