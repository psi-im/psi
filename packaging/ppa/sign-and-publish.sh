#!/usr/bin/env bash
# Only the protected, master-only publishing job invokes this script.
set -euo pipefail
: "${PPA_TARGET:?Configure the exact PPA destination}"
: "${PPA_GPG_PRIVATE_KEY:?Configure the dedicated signing key}"
: "${PPA_GPG_FINGERPRINT:?Configure its fingerprint}"
[[ "$PPA_GPG_FINGERPRINT" =~ ^[A-Fa-f0-9]{40}$ ]]
[[ "$PPA_TARGET" =~ ^ppa:[a-z0-9][a-z0-9+.-]*/[a-z0-9][a-z0-9+.-]*$ ]]
umask 077
export GNUPGHOME
GNUPGHOME=$(mktemp -d)
trap 'gpgconf --kill all || true; rm -rf "$GNUPGHOME"' EXIT
printf '%s\n' "$PPA_GPG_PRIVATE_KEY" | gpg --batch --import
unset PPA_GPG_PRIVATE_KEY
fingerprint=$(gpg --batch --with-colons --list-secret-keys | awk -F: '$1=="sec"{primary=1;next} $1=="fpr" && primary{print $10;primary=0}')
test "$fingerprint" = "${PPA_GPG_FINGERPRINT^^}"
printf '%s' "${PPA_GPG_PASSPHRASE:-}" > "$GNUPGHOME/passphrase"
unset PPA_GPG_PASSPHRASE
cat > "$GNUPGHOME/sign-gpg" <<'EOF'
#!/usr/bin/env bash
exec gpg --batch --pinentry-mode loopback --passphrase-file "$GNUPGHOME/passphrase" "$@"
EOF
chmod 700 "$GNUPGHOME/sign-gpg"
python3 packaging/ppa/publish_ppa.py "$1" --target "$PPA_TARGET" --fingerprint "$fingerprint" \
    --gpg-command "$GNUPGHOME/sign-gpg" "${@:2}"
