// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <QDomElement>

namespace HistoryHints {
// Apply to the final envelope so encryption and plugin wrappers cannot
// reintroduce <store/>. Keep offline delivery, carbons and stronger hints.
inline void avoidArchiving(QDomElement &message)
{
    const QString ns = QStringLiteral("urn:xmpp:hints");
    bool protectedAlready = false;
    for (auto child = message.firstChildElement(); !child.isNull();) {
        const auto next = child.nextSiblingElement();
        if ((child.namespaceURI().isEmpty() ? child.attribute(QStringLiteral("xmlns")) : child.namespaceURI()) == ns) {
            const auto name = child.localName().isEmpty() ? child.tagName() : child.localName();
            if (name == QLatin1String("store"))
                message.removeChild(child);
            else if (name == QLatin1String("no-store") || name == QLatin1String("no-permanent-store"))
                protectedAlready = true;
        }
        child = next;
    }
    if (!protectedAlready)
        message.appendChild(message.ownerDocument().createElementNS(ns, QStringLiteral("no-permanent-store")));
}
}
