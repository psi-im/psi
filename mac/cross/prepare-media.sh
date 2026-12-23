#!/usr/bin/env bash
# Extract the verified universal SDK on Ubuntu without running package scripts.
set -euo pipefail
lock=dependencies.lock.json
version=$(jq -er .macos_sdks.gstreamer.version "$lock")
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir "$work/tree"
for package in gstreamer-1.0 gstreamer-1.0-devel; do
    asset="$package-$version-universal.pkg"
    digest=$(jq -er --arg package "$package" '.macos_sdks.gstreamer.sha256[$package]' "$lock")
    curl -fsSL --retry 3 "https://gstreamer.freedesktop.org/data/pkg/osx/$version/$asset" -o "$work/$asset"
    printf '%s  %s\n' "$digest" "$work/$asset" | sha256sum -c -
    mkdir "$work/$package"
    bsdtar -xf "$work/$asset" -C "$work/$package"
    while IFS= read -r -d '' payload; do
        echo "Extracting $payload"
        if [[ $(head -c4 "$payload") == pbzx ]]; then
            python3 mac/cross/pbzx.py < "$payload" | bsdtar -xf - -C "$work/tree"
        else
            bsdtar -xf "$payload" -C "$work/tree"
        fi
    done < <(find "$work/$package" -name Payload -type f -print0)
done
pc=$(find "$work/tree" -name gstreamer-1.0.pc -print -quit)
test -n "$pc" || { find "$work/tree" -maxdepth 4 | head -80; exit 1; }
mv "${pc%/lib/pkgconfig/gstreamer-1.0.pc}" gst-sdk
test -x gst-sdk/bin/gst-inspect-1.0
test -x gst-sdk/libexec/gstreamer-1.0/gst-plugin-scanner
# Keep pkg-config independent of the macOS framework's absolute install prefix.
sed -i -e 's|^prefix=.*|prefix=/src/gst-sdk|' \
    -e 's|/Library/Frameworks/GStreamer.framework/Versions/1.0|/src/gst-sdk|g' gst-sdk/lib/pkgconfig/*.pc

ref=$(jq -er .macos_sdks.libsrtp.commit "$lock")
repo=$(jq -er .macos_sdks.libsrtp.repository "$lock")
[[ "$ref" =~ ^[0-9a-f]{40}$ && "$repo" == https://github.com/cisco/libsrtp.git ]]
git init -q libsrtp
git -C libsrtp fetch --depth 1 "$repo" "$ref"
test "$(git -C libsrtp rev-parse FETCH_HEAD)" = "$ref"
git -C libsrtp checkout --detach FETCH_HEAD
