// Ported from MatterLeast Windows auto-update (with author permission).
#pragma once

#include <QByteArray>
#include <QString>

namespace PsiUpdater {
enum class UpdateChannel { Stable, Preview };

// These values are build-time fixed: corporate URL/key cannot be overridden
// by network content or a local untrusted preference.
bool updateChecksCompiled();
// Build-specific default; only used when the user has not chosen a channel.
QString defaultUpdateChannelName();
bool updateManifestSignatureRequired();
QString updateManifestUrl(UpdateChannel channel);

// Verify the detached <manifest>.sig signature over the raw manifest bytes.
// Returns false if checks are compiled out, no trust key is configured,
// the signature is malformed, or verification fails.
bool authenticateUpdateManifest(const QByteArray& manifest,
                                const QByteArray& detachedSignature);
} // namespace PsiUpdater
