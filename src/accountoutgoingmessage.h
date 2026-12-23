// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <iris/xmpp_message.h>
#include <QDomElement>
#include <QSet>

// Mediated MUC invitations are addressed to the room service, not to an
// encryption peer. The service must be able to read the MUC user extension.
// Groupchat payloads use their own explicit encryption path.
inline bool usesAutomaticContactEncryption(const XMPP::Message &message)
{
    return message.xencrypted().isEmpty() && message.type() != XMPP::Message::Type::Groupchat
        && message.mucInvites().isEmpty();
}

// SM tracks all stanzas, including presence, receipts and typing notifications.
// Report uncertainty once per affected conversation without storing its text.
inline QSet<QString> unconfirmedMessageRecipients(const QList<QDomElement> &stanzas)
{
    QSet<QString> recipients;
    for (const auto &stanza : stanzas) {
        const auto to = stanza.attribute(QStringLiteral("to"));
        if (to.isEmpty() || stanza.tagName() != QLatin1String("message")
            || stanza.attribute(QStringLiteral("type")) == QLatin1String("error"))
            continue;
        for (auto child = stanza.firstChildElement(); !child.isNull(); child = child.nextSiblingElement()) {
            const auto name = child.tagName();
            if (name == QLatin1String("body") || name == QLatin1String("encrypted")
                || name == QLatin1String("openpgp") || name == QLatin1String("file-sharing")
                || name == QLatin1String("retract") || name == QLatin1String("reactions")) {
                recipients.insert(to);
                break;
            }
        }
    }
    return recipients;
}
