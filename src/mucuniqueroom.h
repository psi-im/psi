// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include "iris/xmpp_discoinfotask.h"
#include "iris/xmpp_jid.h"
#include "iris/xmpp_xmlcommon.h"
#include <QDomDocument>
#include <QUuid>

// Prefer a service-provided name. A local UUID is only a suggestion until the user joins.
class MucUniqueRoom final : public XMPP::Task {
public:
    inline static const QString ns = QStringLiteral("http://jabber.org/protocol/muc#unique");

    MucUniqueRoom(Task *parent, const XMPP::Jid &service) : Task(parent), service_(service) { setTimeout(8); }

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

    void onGo() override
    {
        auto *info = new XMPP::DiscoInfoTask(this);
        connect(info, &Task::finished, this, [this, info] {
            if (room_.isValid())
                return;
            if (!info->success() || !info->item().features().test(ns)) {
                useLocalName();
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
        if (room_.isValid())
            return false;
        if (!requested_)
            return Task::take(iq);
        if (!iqVerify(iq, service_, id()))
            return false;
        room_ = parseResult(iq, service_);
        if (room_.isValid())
            setSuccess();
        else
            useLocalName();
        return true;
    }

private:
    void onTimeout() override { useLocalName(); }

    void useLocalName()
    {
        room_ = service_.withNode(QUuid::createUuid().toString(QUuid::WithoutBraces));
        setSuccess();
    }

    XMPP::Jid service_, room_;
    bool      requested_   = false;
};
