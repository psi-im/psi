// SPDX-License-Identifier: GPL-2.0-or-later
#include "omemodevicedecision.h"

#ifdef IRIS_ENABLE_OMEMO
#include <algorithm>

namespace PsiOmemo {
QString trustText(XMPP::EncryptionTrustLevel level)
{
    switch (level) {
    case XMPP::EncryptionTrustLevel::Distrusted:
        return QObject::tr("Distrusted");
    case XMPP::EncryptionTrustLevel::Undecided:
    case XMPP::EncryptionTrustLevel::AutomaticallyTrusted:
        return QObject::tr("Undecided");
    default:
        return QObject::tr("Trusted");
    }
}

QString formatFingerprint(const QByteArray &fingerprint)
{
    const auto hex = fingerprint.toHex();
    QString    out;
    out.reserve(hex.size() + hex.size() / 8);
    for (qsizetype i = 0; i < hex.size(); i += 8) {
        if (!out.isEmpty())
            out += QLatin1Char(' ');
        out += QString::fromLatin1(hex.mid(i, 8));
    }
    return out;
}

QString legacyFingerprintTooltip(const XMPP::OmemoEncryption *omemo, const QByteArray &identity)
{
    const auto legacy = omemo->legacyFingerprint(identity);
    return legacy.isEmpty() ? QString()
                            : QObject::tr("Legacy fingerprint (Curve25519): %1").arg(formatFingerprint(legacy).toUpper());
}

bool needsManualTrustDecision(XMPP::EncryptionTrustLevel level)
{
    return level == XMPP::EncryptionTrustLevel::Undecided || level == XMPP::EncryptionTrustLevel::AutomaticallyTrusted;
}

QList<XMPP::OmemoDeviceInfo> devicesForDecision(const QList<XMPP::OmemoDeviceInfo> &devices, quint32 deviceId,
                                                std::optional<XMPP::OmemoProtocol> profile, DeviceDecision purpose,
                                                const XMPP::Jid &localOwner, quint32 localDeviceId)
{
    QList<XMPP::OmemoDeviceInfo> result;
    for (const auto &device : devices) {
        // The current local device never needs a ratchet or a trust decision
        // with itself. Other devices of the same account remain independent.
        if (localDeviceId && device.id == localDeviceId && device.owner.bare() == localOwner.bare())
            continue;
        if ((deviceId && device.id != deviceId) || (profile && device.protocol != *profile)
            || device.identityKey.isEmpty() || !device.active)
            continue;
        const bool pending = purpose == DeviceDecision::RepairSession
            ? device.trust != XMPP::EncryptionTrustLevel::Distrusted
            : needsManualTrustDecision(device.trust);
        if (!pending)
            continue;
        auto existing = std::find_if(result.begin(), result.end(), [&device](const auto &candidate) {
            return candidate.owner.bare() == device.owner.bare() && candidate.id == device.id
                && candidate.identityKey == device.identityKey;
        });
        if (existing == result.end()) {
            result.append(device);
        } else {
            existing->protocols |= device.protocols;
            existing->hasSession = existing->hasSession || device.hasSession;
            if (existing->label.isEmpty())
                existing->label = device.label;
        }
    }
    return result;
}
} // namespace PsiOmemo
#endif
