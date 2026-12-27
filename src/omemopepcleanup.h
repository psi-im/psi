// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <iris/xmpp_client.h>
#include <iris/xmpp_omemo.h>
#include <iris/xmpp_task.h>
#include <QDomDocument>
#include <QSet>
#include <QStringList>

namespace PsiOmemo {
// Operate only on the authenticated user's PEP service. Legacy bundles have
// separate nodes, including bundles left behind by retired devices.
class PepCleanup final : public XMPP::Task {
    using Omemo = XMPP::OmemoEncryption;
    enum class Step { Discover, ReadLegacy, Delete };
    Step step = Step::Discover;
    XMPP::Jid owner;
    QString requestId;
    QSet<QString> bundles;
    QStringList pending;
    QStringList failures;
    bool stopped = false;
    bool incomplete = false;
    bool legacyFailed = false;

    static constexpr auto Disco = "http://jabber.org/protocol/disco#items";
    static constexpr auto PubSub = "http://jabber.org/protocol/pubsub";
    static constexpr auto Owner = "http://jabber.org/protocol/pubsub#owner";

    void addBundle(const QString &node)
    {
        bool ok = false;
        const auto id = node.section(':', -1).toUInt(&ok);
        if (ok && id && Omemo::legacyBundleNode(id) == node)
            bundles.insert(node);
    }

    void request()
    {
        if (stopped)
            return;
        if (!owner.compare(client()->jid(), false) || !client()->hasStream()) {
            stopped = true;
            setError(0, tr("Account disconnected or changed."));
            return;
        }
        auto iq = doc()->createElement("iq");
        requestId = genUniqueID();
        iq.setAttribute("id", requestId);
        iq.setAttribute("to", owner.bare());
        iq.setAttribute("type", step == Step::Delete ? "set" : "get");
        if (step == Step::Discover) {
            iq.appendChild(doc()->createElementNS(Disco, "query"));
        } else {
            const bool deleting = step == Step::Delete;
            auto pubsub = doc()->createElementNS(deleting ? Owner : PubSub, "pubsub");
            auto op = doc()->createElement(deleting ? "delete" : "items");
            op.setAttribute("node", deleting ? pending.first() : Omemo::legacyDevicesNode());
            pubsub.appendChild(op);
            iq.appendChild(pubsub);
        }
        send(iq);
    }

    void onGo() override { request(); }
    void onDisconnect() override
    {
        stopped = true;
        Task::onDisconnect();
    }
    void onTimeout() override
    {
        stopped = true;
        Task::onTimeout();
    }

public:
    explicit PepCleanup(XMPP::Client *client) : Task(client->rootTask()), owner(client->jid().bare())
    {
        setTimeout(90);
    }

    bool take(const QDomElement &iq) override
    {
        const auto type = iq.attribute("type");
        if (stopped || requestId.isEmpty() || (type != "result" && type != "error")
            || !iqVerify(iq, owner, requestId))
            return false;
        requestId.clear();
        const bool success = type == "result";
        const bool missing = !success && !iq.firstChildElement("error")
            .elementsByTagNameNS("urn:ietf:params:xml:ns:xmpp-stanzas", "item-not-found").isEmpty();
        if (step == Step::Discover) {
            const auto query = iq.firstChildElement("query");
            if (!success || query.namespaceURI() != Disco) {
                incomplete = true;
            } else {
                for (auto item = query.firstChildElement("item"); !item.isNull(); item = item.nextSiblingElement("item"))
                    addBundle(item.attribute("node"));
                const auto count = query.firstChildElement("set").firstChildElement("count");
                if (!count.isNull() && count.text().toInt() > query.elementsByTagName("item").count())
                    incomplete = true;
            }
            step = Step::ReadLegacy;
        } else if (step == Step::ReadLegacy) {
            const auto pubsub = iq.firstChildElement("pubsub");
            const auto items = pubsub.firstChildElement("items");
            if (success && pubsub.namespaceURI() == PubSub && items.attribute("node") == Omemo::legacyDevicesNode()) {
                for (auto item = items.firstChildElement("item"); !item.isNull(); item = item.nextSiblingElement("item")) {
                    const auto list = item.firstChildElement("list");
                    if (list.namespaceURI() != Omemo::legacyNamespaceUri()) {
                        incomplete = true;
                        continue;
                    }
                    for (auto d = list.firstChildElement("device"); !d.isNull(); d = d.nextSiblingElement("device")) {
                        bool ok = false;
                        const auto id = d.attribute("id").toUInt(&ok);
                        if (ok && id)
                            bundles.insert(Omemo::legacyBundleNode(id));
                        else
                            incomplete = true;
                    }
                }
            } else if (!missing) {
                incomplete = true;
            }
            pending = bundles.values();
            pending.sort();
            pending << Omemo::bundlesNode() << Omemo::devicesNode() << Omemo::legacyDevicesNode();
            step = Step::Delete;
        } else {
            const auto node = pending.takeFirst();
            if (!success && !missing) {
                failures.append(node);
                legacyFailed |= bundles.contains(node);
            }
            // Retain the list for retries on services that hide bundle nodes.
            if (legacyFailed && !pending.isEmpty() && pending.first() == Omemo::legacyDevicesNode())
                failures.append(pending.takeFirst());
            if (pending.isEmpty()) {
                stopped = true;
                if (incomplete)
                    failures.append(tr("Could not enumerate all legacy bundles"));
                if (failures.isEmpty())
                    setSuccess();
                else
                    setError(0, failures.join(", "));
                return true;
            }
        }
        request();
        return true;
    }
};
} // namespace PsiOmemo
