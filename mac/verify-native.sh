#!/usr/bin/env bash
# Only run on an explicitly requested native macOS runner.
set -euo pipefail
image=$1
test "$(uname -m)" = "$ARCH"
hdiutil verify "$image"
mount=$(mktemp -d)
trap 'hdiutil detach "$mount" >/dev/null 2>&1 || true; rmdir "$mount" || true' EXIT
hdiutil attach -readonly -nobrowse -mountpoint "$mount" "$image"
apps=("$mount"/*.app)
test "${#apps[@]}" = 1
app="${apps[0]}"
test -d "$app/Contents/Frameworks"
test -f "$app/Contents/PlugIns/platforms/libqcocoa.dylib"
test -f "$app/Contents/PlugIns/sqldrivers/libqsqlite.dylib"
test -f "$app/Contents/PlugIns/psi/libotrplugin.dylib"
test -f "$app/Contents/PlugIns/psi/libmediaplugin.dylib"
test -x "$app/Contents/MacOS/gst-plugin-scanner"
test -x "$app/Contents/MacOS/gst-inspect-1.0"
test -f "$app/Contents/PlugIns/tls/libqopensslbackend.dylib"
test -f "$app/Contents/Frameworks/libssl.3.dylib"
test -f "$app/Contents/Frameworks/libcrypto.3.dylib"
test -f "$app/Contents/Resources/licenses/OpenSSL-LICENSE.txt"
test "$(find "$app/Contents" -name 'libssl*.dylib' -o -name 'libcrypto*.dylib' | wc -l | tr -d ' ')" = 2
test -f "$app/Contents/PlugIns/crypto/libqca-ossl.dylib"
otool -arch "$ARCH" -L "$app/Contents/PlugIns/crypto/libqca-ossl.dylib" | grep -F libssl.3.dylib
otool -arch "$ARCH" -L "$app/Contents/PlugIns/crypto/libqca-ossl.dylib" | grep -F libcrypto.3.dylib
test -f "$app/Contents/Frameworks/libqca3-qt6.3.dylib"
executable=$(/usr/libexec/PlistBuddy -c 'Print CFBundleExecutable' "$app/Contents/Info.plist")
binary="$app/Contents/MacOS/$executable"
test -x "$binary"
lipo "$binary" -verify_arch "$ARCH"
otool -arch "$ARCH" -L "$binary" | grep -F libqca3-qt6
otool -arch "$ARCH" -L "$app/Contents/PlugIns/psi/libotrplugin.dylib" | grep -F libqca3-qt6
codesign --verify --deep --strict "$app"
while IFS= read -r -d '' entry; do
  if file -b "$entry" | grep -q 'Mach-O'; then
    # otool prints a filename header for each slice of a universal
    # binary. Read only actual dependency records, not those headers.
    dependencies=$(otool -arch "$ARCH" -L "$entry")
    if printf '%s\n' "$dependencies" | awk '
      /^[[:space:]]/ && /\(compatibility version / {
        path = $0
        sub(/^[[:space:]]+/, "", path)
        sub(/ \(compatibility version .*/, "", path)
        if (path ~ /^\// && path !~ /^\/usr\/lib\// && path !~ /^\/System\/Library\//) {
          print path
          bad = 1
        }
      }
      END { exit !bad }
    '; then
      echo "::error::Build-host dependency in $entry"
      exit 1
    fi
  fi
done < <(find "$app" -type f -print0)
# Use a fresh registry and only the mounted bundle's plugins and scanner.
registry=$(mktemp -d)
while IFS= read -r element; do
  case "$element" in ''|\#*) continue ;; esac
  env -u DYLD_LIBRARY_PATH -u DYLD_FRAMEWORK_PATH \
    GST_PLUGIN_SYSTEM_PATH_1_0="$app/Contents/PlugIns/gstreamer" \
    GST_PLUGIN_PATH_1_0= GST_PLUGIN_SCANNER_1_0="$app/Contents/MacOS/gst-plugin-scanner" \
    GST_REGISTRY="$registry/registry.bin" \
    "$app/Contents/MacOS/gst-inspect-1.0" "$element" >/dev/null
done < "$app/Contents/Resources/gstreamer-elements.txt"
rm -rf "$registry"
profile=$(mktemp -d)
env -u QT_PLUGIN_PATH -u QT_QPA_PLATFORM_PLUGIN_PATH -u DYLD_LIBRARY_PATH \
  -u DYLD_FRAMEWORK_PATH HOME="$profile" "$binary" --version 2>&1 | tee version.txt
grep -F "$VERSION" version.txt
grep -Fx "Qt TLS backend: openssl" version.txt
grep -F "Qt TLS runtime: OpenSSL $(jq -er '.macos_sdks.openssl.version' dependencies.lock.json) " version.txt
grep -Fx "Qt TLS 1.3 supported: yes" version.txt
