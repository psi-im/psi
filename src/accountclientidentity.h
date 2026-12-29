// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QVariantMap>
#include <iris/xmpp_caps.h>
#include <iris/xmpp_client.h>
#include <iris/xmpp_discoitem.h>

namespace AccountClientIdentity {
struct Defaults {
    QString name, version, os, osVersion, node;
};

struct Disclosure {
    bool version = true;
    bool os      = true;
};

inline void apply(XMPP::Client &client, const QVariantMap &overrides, const Defaults &defaults, Disclosure share = {})
{
    const auto value = [&overrides](const char *key, const QString &fallback) {
        const auto text = overrides.value(QLatin1String(key)).toString();
        return text.isNull() ? fallback : text;
    };

    // The disco identity and software information must describe the same client.
    auto identity = client.identity();
    identity.name = value("client-name", defaults.name);
    client.setIdentity(identity);
    client.setClientName(identity.name);
    client.setClientVersion(share.version ? value("client-version", defaults.version) : QString());
    client.setOSName(share.os ? value("os-name", defaults.os) : QString());
    client.setOSVersion(share.os ? value("os-version", defaults.osVersion) : QString());

    // Iris derives ver from the advertised disco payload. A blank custom node
    // must not disable capability publication.
    const auto node = value("caps-node", defaults.node).trimmed();
    client.setCaps(XMPP::CapsSpec(node.isEmpty() ? defaults.node : node, QCryptographicHash::Sha1));
}
} // namespace AccountClientIdentity
