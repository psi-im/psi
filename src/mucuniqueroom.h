// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "iris/xmpp_discoinfotask.h"
#include "iris/xmpp_jid.h"
#include "iris/xmpp_xmlcommon.h"
#include <QDomDocument>

// XEP-0307 reserves a name at the service. Only a later join creates the room.
class MucUniqueRoom final : public XMPP::Task {
public:
    inline static const QString ns = QStringLiteral("http://jabber.org/protocol/muc#unique");

    MucUniqueRoom(Task *parent, const XMPP::Jid &service) : Task(parent), service_(service) { setTimeout(20); }

    static XMPP::Jid serviceAddress(const QString &input)
    {
        const auto name = input.trimmed();
        if (name.isEmpty() || name.contains('@') || name.contains('/') || name.contains('?') || name.contains('#')
            || name.contains(':') || name.contains(' '))
            return { };
        const XMPP::Jid service(name);
        return service.isValid() && !service.domain().isEmpty() ? service : XMPP::Jid();
    }

    static QDomElement request(QDomDocument *doc, const XMPP::Jid &service, const QString &id)
    {
        auto iq = createIQ(doc, QStringLiteral("get"), service.domain(), id);
        iq.appendChild(doc->createElementNS(ns, QStringLiteral("unique")));
        return iq;
    }

    static XMPP::Jid parseResult(const QDomElement &iq, const XMPP::Jid &service)
    {
        const auto unique = iq.firstChildElement();
        if (iq.attribute("type") != QLatin1String("result") || !isElementNS(unique, ns, QStringLiteral("unique"))
            || !unique.nextSiblingElement().isNull() || !unique.firstChildElement().isNull())
            return { };
        const auto node = unique.text().trimmed();
        if (node.isEmpty() || node.contains('@') || node.contains('/'))
            return { };
        const auto room = service.withNode(node);
        return room.isValid() && !room.node().isEmpty() && room.domain() == service.domain()
                && room.resource().isEmpty()
            ? room
            : XMPP::Jid();
    }

    XMPP::Jid room() const { return room_; }
    bool      unsupported() const { return unsupported_; }

    void onGo() override
    {
        auto *info = new XMPP::DiscoInfoTask(this);
        connect(info, &Task::finished, this, [this, info] {
            if (!info->success() || !info->item().features().test(ns)) {
                unsupported_ = info->success();
                setError();
                return;
            }
            requested_ = true;
            send(request(doc(), service_, id()));
        });
        info->get(service_);
        info->go(true);
    }

    bool take(const QDomElement &iq) override
    {
        if (!requested_)
            return Task::take(iq);
        if (!iqVerify(iq, service_, id()))
            return false;
        room_ = parseResult(iq, service_);
        if (room_.isValid())
            setSuccess();
        else
            setError();
        return true;
    }

private:
    XMPP::Jid service_, room_;
    bool      requested_   = false;
    bool      unsupported_ = false;
};
