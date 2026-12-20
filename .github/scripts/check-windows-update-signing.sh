#!/usr/bin/env bash
# Validate the release signing identity without printing or persisting a private key.
set -euo pipefail
: "${VERSION:?}"
if [[ ! "$VERSION" =~ ^[1-9][0-9]*\.(0|[1-9][0-9]*)(\.(0|[1-9][0-9]*))?$ ]] \
    || [[ "${VERSION%%.*}" -lt 2 ]]; then
    echo "Skipping update signing check for $VERSION (final releases from 2.0 only)"
    exit 0
fi
if [[ -z "${PSI_UPDATE_SIGNING_PRIVATE_KEY_PEM:-}" ]]; then
    echo "::error::Missing PSI_UPDATE_SIGNING_PRIVATE_KEY_PEM for the stable update channel"
    exit 1
fi
root=$(cd "$(dirname "$0")/../.." && pwd)
public_key="$root/packaging/windows/keys/update-public.pem"
umask 077
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
# Compare canonical SubjectPublicKeyInfo DER, not PEM formatting.
openssl rsa -pubin -in "$public_key" -noout
openssl pkey -pubin -in "$public_key" -pubcheck -noout
openssl pkey -pubin -in "$public_key" -outform DER > "$tmp/expected.der"
if ! printf '%s\n' "$PSI_UPDATE_SIGNING_PRIVATE_KEY_PEM" | \
    openssl pkey -pubout -outform DER > "$tmp/actual.der"; then
    echo "::error::The update signing secret could not be parsed"
    exit 1
fi
if [[ ! -s "$tmp/expected.der" || ! -s "$tmp/actual.der" ]] \
    || ! cmp -s "$tmp/expected.der" "$tmp/actual.der"; then
    echo "::error::The update signing secret does not match the pinned public key"
    exit 1
fi
printf '%s\n' 'Psi stable update signing preflight' > "$tmp/probe"
printf '%s\n' "$PSI_UPDATE_SIGNING_PRIVATE_KEY_PEM" | \
    openssl dgst -sha256 -sign /dev/stdin -out "$tmp/probe.sig" "$tmp/probe"
openssl dgst -sha256 -verify "$public_key" -signature "$tmp/probe.sig" "$tmp/probe"
echo "Stable update signing key matches the pinned public key"
