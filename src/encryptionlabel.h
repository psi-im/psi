// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QString>

// Archived messages may outlive the method that encrypted them.
inline QString encryptionLabel(const QString &protocol)
{
    if (protocol == QLatin1String("urn:monocles:omemo-pq:1"))
        return QStringLiteral("PQ-OMEMO");
    if (protocol == QLatin1String("urn:xmpp:omemo:2"))
        return QStringLiteral("OMEMO 2");
    if (protocol == QLatin1String("eu.siacs.conversations.axolotl"))
        return QStringLiteral("Legacy OMEMO");
    if (protocol == QLatin1String("omemo"))
        return QStringLiteral("OMEMO");
    if (protocol == QLatin1String("urn:xmpp:openpgp:0") || protocol == QLatin1String("openpgp"))
        return QStringLiteral("OpenPGP");
    if (protocol == QLatin1String("otr"))
        return QStringLiteral("OTR");
    // Preserve human-readable names from older clients.
    return protocol.contains(QLatin1Char(':')) ? QString() : protocol;
}
