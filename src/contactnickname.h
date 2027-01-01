// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <iris/xmpp_pubsubevent.h>

// Keep a contact's self-asserted PEP name separate from the roster entry.
// Group edits and roster pushes must never persist it as a local alias.
class ContactNickname {
public:
    QString displayName(const QString &rosterName, const QString &jid) const
    {
        if (!rosterName.isEmpty())
            return rosterName;
        return nick_.isEmpty() ? jid : nick_;
    }

    bool apply(const XMPP::PubSubEvent &event)
    {
        if (event.node() != QLatin1String("http://jabber.org/protocol/nick"))
            return false;
        const auto before = nick_;
        using Type = XMPP::PubSubEvent::Type;
        if (event.type() == Type::Delete || event.type() == Type::Purge) {
            *this = {};
        } else if (event.type() == Type::Items) {
            for (const auto &removed : event.retractions()) {
                if (removed.id() == id_)
                    *this = {};
            }
            for (const auto &item : event.items()) {
                const auto &payload = item.payload();
                if (payload.namespaceURI() != event.node() || payload.localName() != QLatin1String("nick")
                    || !payload.firstChildElement().isNull())
                    continue;
                id_ = item.id();
                nick_ = payload.text().trimmed();
            }
        }
        return nick_ != before;
    }

private:
    QString id_;
    QString nick_;
};
