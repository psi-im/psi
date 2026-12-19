// Ported from MatterLeast Windows auto-update (with author permission).
#include "UpdateTrustPolicy.h"
#include "UpdateTrustConfig.h"

#include <QtCrypto>

namespace PsiUpdater {

QString defaultUpdateChannelName()
{
    return QString::fromLatin1(UpdateTrustConfig::defaultChannel);
}

bool updateChecksCompiled()
{
    return UpdateTrustConfig::checksCompiled;
}

bool updateManifestSignatureRequired()
{
    return UpdateTrustConfig::checksCompiled && UpdateTrustConfig::signaturesRequired;
}

QString updateManifestUrl(UpdateChannel channel)
{
    if (!UpdateTrustConfig::checksCompiled)
        return {};
    return QString::fromUtf8(channel == UpdateChannel::Stable
        ? UpdateTrustConfig::stableManifestUrl
        : UpdateTrustConfig::previewManifestUrl);
}

bool authenticateUpdateManifest(const QByteArray& manifest,
                                const QByteArray& detachedSignature)
{
#if PSI_COMPILED_UPDATE_CHECKS
    if (!UpdateTrustConfig::signaturesRequired)
        return false;
    QCA::ConvertResult result = QCA::ConvertGood;
    const auto key = QCA::PublicKey::fromPEM(QString::fromUtf8(UpdateTrustConfig::publicKeyPem), &result);
    if (result != QCA::ConvertGood || key.isNull() || !key.isRSA() || !key.canVerify()
        || key.bitSize() < 2048 || key.bitSize() > 8192
        || detachedSignature.size() != (key.bitSize() + 7) / 8)
        return false;
    return key.verifyMessage(manifest, detachedSignature, QCA::EMSA3_SHA256);
#else
    Q_UNUSED(manifest)
    Q_UNUSED(detachedSignature)
    return false;
#endif
}

} // namespace PsiUpdater
