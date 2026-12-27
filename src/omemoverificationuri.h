// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <QUrl>

namespace PsiOmemo {
// The omemo-sid URI convention uses the Legacy fingerprint without the
// Curve25519 type byte. Never substitute the OMEMO 2 identity bytes.
inline QString verificationUri(const QString &bareJid, quint32 deviceId, const QByteArray &legacyFingerprint)
{
    if (bareJid.isEmpty() || bareJid.contains('/') || !deviceId || legacyFingerprint.size() != 32)
        return {};
    return QStringLiteral("xmpp:") + QString::fromLatin1(QUrl::toPercentEncoding(bareJid, "@"))
        + QStringLiteral("?omemo-sid-") + QString::number(deviceId) + '=' + QString::fromLatin1(legacyFingerprint.toHex());
}
} // namespace PsiOmemo
