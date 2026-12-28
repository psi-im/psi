#!/usr/bin/env bash
set -euo pipefail
[[ "$GITHUB_REPOSITORY" == psi-im/psi && "$GITHUB_REF" == refs/heads/master ]]
[[ "$(git rev-parse HEAD)" == "$GITHUB_SHA" ]]
tag=updates-nightly
api="repos/$GITHUB_REPOSITORY/releases"
key=packaging/windows/keys/update-public.pem
manifest=windows-x64.json
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
tags=$(gh api --paginate "$api?per_page=100" --jq '.[].tag_name')
existing=false
if grep -Fxq "$tag" <<< "$tags"; then
    existing=true
    release=$(gh api "$api/tags/$tag")
    jq -e '.draft == false and .prerelease == true' <<< "$release" >/dev/null
    updated=$(jq -r '.assets[] | select(.name=="windows-x64.json") | .updated_at' <<< "$release")
    if [[ -n "$updated" ]]; then
        gh release download "$tag" -R "$GITHUB_REPOSITORY" -p "$manifest" -D "$tmp"
        previous=$(jq -er 'select(.channel=="nightly") | .commit' "$tmp/$manifest")
        if [[ "$previous" == "$GITHUB_SHA" ]] || (( $(date +%s) - $(date -d "$updated" +%s) < 86400 )); then
            echo "Already published this revision or another build in the last 24 hours"
            exit 0
        fi
        if [[ "$1" == publish ]]; then
            [[ "$previous" =~ ^[0-9a-f]{40}$ ]]
            git merge-base --is-ancestor "$previous" HEAD
        fi
    fi
fi
if [[ "$1" == plan ]]; then
    echo "build=true" >> "$GITHUB_OUTPUT"
    exit 0
fi
[[ "$1" == publish && "$(git rev-parse --is-shallow-repository)" == false ]]
identity="$(git rev-list --count HEAD)-$GITHUB_SHA"
zips=(artifacts/psi-plus-*-win10-x64.zip)
[[ ${#zips[@]} == 1 && -f "${zips[0]}" ]]
setup="${zips[0]%.zip}-setup.exe"
[[ -s "$setup" ]]
legacy=(win7/psi-plus-*-win7-x64-setup.exe)
[[ ${#legacy[@]} == 1 && -s "${legacy[0]}" ]]
cp "${legacy[0]}" psi-plus-win7-x64-setup.exe
legacy=(win7-x86/psi-plus-*-win7-x86-setup.exe)
[[ ${#legacy[@]} == 1 && -s "${legacy[0]}" ]]
cp "${legacy[0]}" psi-plus-win7-x86-setup.exe
python3 packaging/windows/make_update_manifest.py --version "$identity" --nightly-commit "$GITHUB_SHA" \
    --asset "${zips[0]}" --output "$manifest"
printf '%s\n' "${PSI_UPDATE_SIGNING_PRIVATE_KEY_PEM:?}" | openssl dgst -sha256 -sign /dev/stdin -out "$manifest.sig" "$manifest"
unset PSI_UPDATE_SIGNING_PRIVATE_KEY_PEM
openssl dgst -sha256 -verify "$key" -signature "$manifest.sig" "$manifest"
asset=$(basename "$(jq -r .package.url "$manifest")")
cp "${zips[0]}" "$asset"
if [[ "$existing" == false ]]; then
    gh release create "$tag" -R "$GITHUB_REPOSITORY" --target "$GITHUB_SHA" --prerelease \
        --title 'Psi+ Windows nightly' --notes 'Install psi-plus-nightly-setup.exe to follow signed Windows x64 nightlies.'
fi
if [[ "$existing" == false ]] || ! jq -e --arg name "$asset" 'any(.assets[]; .name==$name)' <<< "$release" >/dev/null; then
    gh release upload "$tag" "$asset" -R "$GITHUB_REPOSITORY"
fi
gh api "$api/tags/$tag" | jq -e --arg name "$asset" --arg digest "sha256:$(jq -r .package.sha256 "$manifest")" \
    --argjson size "$(stat -c %s "$asset")" 'any(.assets[]; .name==$name and .digest==$digest and .size==$size)' >/dev/null
# Content-addressed maps remain available when the rolling installers change.
for directory in artifacts win7; do
    maps=("$directory"/psi-symbols-*.sym)
    [[ ${#maps[@]} == 1 && -s "${maps[0]}" ]]
    [[ $(basename "${maps[0]}") == "psi-symbols-$(sha256sum "${maps[0]}" | cut -d' ' -f1).sym" ]]
    for file in "${maps[0]}" "${maps[0]%.sym}.zip"; do
        test -s "$file"
        name=$(basename "$file")
        if [[ "$existing" == false ]] || ! jq -e --arg name "$name" 'any(.assets[]; .name==$name)' <<< "$release" >/dev/null; then
            gh release upload "$tag" "$file" -R "$GITHUB_REPOSITORY"
        fi
        gh api "$api/tags/$tag" | jq -e --arg name "$name" --arg digest "sha256:$(sha256sum "$file" | cut -d' ' -f1)" \
            'any(.assets[]; .name==$name and .digest==$digest)' >/dev/null
    done
done
cp "$setup" psi-plus-nightly-setup.exe
for file in psi-plus-win7-x86-setup.exe psi-plus-win7-x64-setup.exe psi-plus-nightly-setup.exe "$manifest.sig" "$manifest"; do
    gh release upload "$tag" "$file" -R "$GITHUB_REPOSITORY" --clobber
done
gh release download "$tag" -R "$GITHUB_REPOSITORY" -p "$manifest" -p "$manifest.sig" -D "$tmp/check"
cmp "$manifest" "$tmp/check/$manifest"
openssl dgst -sha256 -verify "$key" -signature "$tmp/check/$manifest.sig" "$tmp/check/$manifest"
