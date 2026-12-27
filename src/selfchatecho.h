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
            senders_.insert(id, new Entry { sender });
    }

    bool matches(const XMPP::Jid &from, const XMPP::Jid &to, const QString &id) const
    {
        const auto *entry = senders_.object(id);
        // Some servers return self-addressed messages without a to attribute.
        // The cached ID already identifies a send to our own account.
        return entry && entry->sender == from && (to.isEmpty() || entry->sender.compare(to, false));
    }

    // A synchronous transport can return the echo before the send completes.
    // Only a received carbon or direct delivery counts, never a sent carbon.
    enum class Event { ReceiptRequested, Received };
    bool confirm(const QString &id, Event event)
    {
        auto *entry = senders_.object(id);
        if (!entry || (entry->requested && entry->received))
            return false;
        if (event == Event::ReceiptRequested)
            entry->requested = true;
        else
            entry->received = true;
        return entry->requested && entry->received;
    }

    static bool isReceivedCarbon(const QDomElement &message)
    {
        const auto carbon = message.parentNode().parentNode().toElement();
        return carbon.namespaceURI() == QLatin1String("urn:xmpp:carbons:2")
            && carbon.localName() == QLatin1String("received");
    }

private:
    struct Entry {
        XMPP::Jid sender;
        bool      requested = false;
        bool      received  = false;
    };
    QCache<QString, Entry> senders_ { 256 };
};
