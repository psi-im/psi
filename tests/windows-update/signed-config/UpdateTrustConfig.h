// Test target only. The application continues to use its configure-time
// immutable trust policy. The harness supplies disposable loopback TLS/RSA inputs.
#pragma once
#include <QByteArray>

#define PSI_COMPILED_UPDATE_CHECKS 1

namespace PsiUpdater::UpdateTrustConfig {
inline constexpr const char* installIdentity = "2.0";
inline constexpr bool checksCompiled = true;
inline constexpr bool signaturesRequired = true;
inline const QByteArray manifestUrlStorage = qgetenv("PSI_SIGNED_SMOKE_URL");
inline const QByteArray publicKeyStorage = qgetenv("PSI_SIGNED_SMOKE_PUBLIC_KEY");
inline const char* const manifestUrl = manifestUrlStorage.constData();
inline const char* const publicKeyPem = publicKeyStorage.constData();
}
