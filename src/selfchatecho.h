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

    // A sibling resource can send to our bare JID. Direct delivery may
    // omit "to", but a carbon for another conversation must never match.
    static bool sibling(const XMPP::Jid &owner, const XMPP::Jid &from, const XMPP::Jid &to, bool direct)
    {
        return !from.resource().isEmpty() && from != owner && from.compare(owner, false)
            && ((direct && to.isEmpty()) || to.compare(owner, false));
    }

    static QString siblingKey(const XMPP::Jid &from, const QString &origin, const QString &id)
    {
        if (origin.isEmpty() && id.isEmpty())
            return {};
        return from.full() + QChar(0) + (origin.isEmpty() ? id : origin);
    }

    // A second encrypted envelope may reach Iris while the first copy
    // is waiting for local history. Record delivery, never acceptance,
    // until a decoded message has passed the history check.
    void noteEnvelope(const QString &key)
    {
        if (!key.isEmpty())
            received_.insert(key, new bool(true));
    }
    bool consumeEnvelope(const QString &key) { return received_.remove(key); }

    bool seen(const QString &key) const { return siblings_.contains(key); }
    void rememberSibling(const QString &key, const QString &id)
    {
        if (!key.isEmpty())
            siblings_.insert(key, new QString(id));
    }

    // Keep the key for replay suppression after consuming the receipt.
    QString takeDelivery(const QString &key)
    {
        auto *id = siblings_.object(key);
        if (!id)
            return {};
        QString result;
        result.swap(*id);
        return result;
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
    QCache<QString, bool> received_ { 256 };
    QCache<QString, QString> siblings_ { 256 };
    QCache<QString, Entry> senders_ { 256 };
};
