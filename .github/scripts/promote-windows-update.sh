#!/usr/bin/env bash
# Publish after package verification, never from a PR/build-only run.
set -euo pipefail
: "${VERSION:?}" "${GITHUB_REPOSITORY:?}" "${GITHUB_SHA:?}"
[[ "$GITHUB_REPOSITORY" == psi-im/psi ]]
source_zip=$(realpath "$1")
script_root=$(cd "$(dirname "$0")/../.." && pwd)
[[ "$(basename "$source_zip")" == "psi-$VERSION-win10-x64.zip" ]]
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"
release=$(gh api "repos/$GITHUB_REPOSITORY/releases/tags/$VERSION")
sha=$(sha256sum "$source_zip" | cut -d' ' -f1)
jq -e --arg name "$(basename "$source_zip")" --arg sha "sha256:$sha" \
    '.draft == false and any(.assets[]; .name == $name and .digest == $sha)' <<< "$release" >/dev/null
asset="psi-$VERSION-win10-x64-update-$sha.zip"
channels=(preview)
[[ "$VERSION" == *_* ]] || channels+=(stable)
for channel in "${channels[@]}"; do
    pointer="updates-$channel"
    previous=()
    rm -f previous.json
    # List releases first: distinguish an absent tag from an API/network failure.
    tags=$(gh api --paginate "repos/$GITHUB_REPOSITORY/releases?per_page=100" --jq '.[].tag_name')
    if grep -Fxq "$pointer" <<< "$tags"; then
        existing=$(gh api "repos/$GITHUB_REPOSITORY/releases/tags/$pointer")
        jq -e '.draft == false and .prerelease == true' <<< "$existing" >/dev/null
        if jq -e 'any(.assets[]; .name == "windows-x64.json")' <<< "$existing" >/dev/null; then
            gh release download "$pointer" --repo "$GITHUB_REPOSITORY" --pattern windows-x64.json --dir "$tmp"
            mv windows-x64.json previous.json
            previous=(--previous previous.json)
        fi
    else
        existing=''
    fi
    rm -f windows-x64.json windows-x64.json.sig
    python3 "$script_root/packaging/windows/make_update_manifest.py" --channel "$channel" \
        --version "$VERSION" --asset "$source_zip" --output windows-x64.json "${previous[@]}"
    [[ -s windows-x64.json ]] || continue

    # Upload a content-addressed immutable payload. This also keeps old
    # manifests and in-flight downloads valid when the ordinary ZIP is rebuilt.
    cp "$source_zip" "$asset"
    found=$(gh api "repos/$GITHUB_REPOSITORY/releases/tags/$VERSION" |
        jq -r --arg name "$asset" '.assets[] | select(.name == $name) | .digest')
    if [[ -z "$found" ]]; then
        gh release upload "$VERSION" "$asset" --repo "$GITHUB_REPOSITORY"
    fi
    gh api "repos/$GITHUB_REPOSITORY/releases/tags/$VERSION" |
        jq -e --arg name "$asset" --arg digest "sha256:$sha" --argjson size "$(stat -c %s "$asset")" \
        'any(.assets[]; .name == $name and .digest == $digest and .size == $size)' >/dev/null
    rm "$asset"

    # Public builds rely on GitHub HTTPS. A pinned-key deployment may opt
    # into detached signatures; once signed, do not silently downgrade.
    if [[ -n "${PSI_UPDATE_SIGNING_PRIVATE_KEY_PEM:-}" ]]; then
        printf '%s\n' "$PSI_UPDATE_SIGNING_PRIVATE_KEY_PEM" > private.pem
        chmod 600 private.pem
        openssl dgst -sha256 -sign private.pem -out windows-x64.json.sig windows-x64.json
        openssl pkey -in private.pem -pubout -out public.pem
        openssl dgst -sha256 -verify public.pem -signature windows-x64.json.sig windows-x64.json
        rm private.pem public.pem
    elif [[ -n "$existing" ]] && jq -e 'any(.assets[]; .name == "windows-x64.json.sig")' <<< "$existing" >/dev/null; then
        echo "Refusing to replace signed update channel without signing key" >&2
        exit 1
    fi
    if [[ -z "$existing" ]]; then
        gh release create "$pointer" --repo "$GITHUB_REPOSITORY" --target "$GITHUB_SHA" \
            --prerelease --title "Psi Windows $channel update channel" \
            --notes "Mutable Windows update manifest; packages are in versioned releases."
    fi
    if [[ -f windows-x64.json.sig ]]; then
        gh release upload "$pointer" windows-x64.json.sig --repo "$GITHUB_REPOSITORY" --clobber
    fi
    gh release upload "$pointer" windows-x64.json --repo "$GITHUB_REPOSITORY" --clobber
    mkdir -p published
    gh release download "$pointer" --repo "$GITHUB_REPOSITORY" --pattern windows-x64.json --dir published
    cmp windows-x64.json published/windows-x64.json
    rm -rf published
    rm -f previous.json
done
