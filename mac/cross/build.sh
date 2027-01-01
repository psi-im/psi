#!/usr/bin/env bash
# Run in the shared ci-toolkit image. All executables used here are Linux tools.
set -euo pipefail
driver=/opt/ci-toolkit/osxcross
target=$MACOSX_DEPLOYMENT_TARGET
qca=$PWD/qca-sdk
openssl=$PWD/openssl-sdk
srtp=$PWD/srtp-sdk
gst=/Library/Frameworks/GStreamer.framework/Versions/1.0
ccache --zero-stats
trap 'ccache --show-stats || true' EXIT

for lib in libssl.3.dylib libcrypto.3.dylib; do
    lipo "$openssl/lib/$lib" -verify_arch "$ARCH"
    lipo "$qca/lib/$lib" -verify_arch "$ARCH"
done
python3 "$driver/macos_macho.py" "$ARCH" "$target" "$qca/lib/libqca3-qt6.3.dylib" \
    "$qca/lib/libssl.3.dylib" "$qca/lib/libcrypto.3.dylib" "$qca/lib/qca3-qt6/crypto/libqca-ossl.dylib"

export OSXCROSS_EXTRA_ROOTS="$qca;$openssl;$PWD/pqomemo-sdk"
export PKG_CONFIG_LIBDIR="$openssl/lib/pkgconfig"
source_dir=$PWD
args=()
if [[ $PACKAGE == true ]]; then
    source_dir=$PWD/archive
    test "$(cat "$source_dir/.archive-version")" = "$VERSION"
    OSXCROSS_SOURCE_DIR="$PWD/libsrtp" OSXCROSS_BUILD_DIR=build-srtp \
        bash "$driver/configure.sh" "$ARCH" "$target" \
        -DCMAKE_INSTALL_PREFIX="$srtp" -DCMAKE_INSTALL_NAME_DIR=@rpath \
        -DOPENSSL_ROOT_DIR="$openssl" -DOPENSSL_USE_STATIC_LIBS=OFF \
        -DOPENSSL_CRYPTO_LIBRARY="$openssl/lib/libcrypto.3.dylib" \
        -DOPENSSL_SSL_LIBRARY="$openssl/lib/libssl.3.dylib" -DOPENSSL_INCLUDE_DIR="$openssl/include" \
        -DBUILD_SHARED_LIBS=ON -DENABLE_OPENSSL=ON -DENABLE_NSS=OFF \
        -DENABLE_MBEDTLS=OFF -DLIBSRTP_TEST_APPS=OFF
    cmake --build build-srtp --parallel 3
    cmake --install build-srtp
    otool -L "$srtp/lib/libsrtp2.dylib" | grep -F libcrypto.3.dylib
    export OSXCROSS_EXTRA_ROOTS="$OSXCROSS_EXTRA_ROOTS;$srtp;$gst"
    export PKG_CONFIG_LIBDIR="$gst/lib/pkgconfig:$PKG_CONFIG_LIBDIR"
    test "$(pkg-config --modversion gstreamer-1.0)" = "$(python3 -c 'import json; print(json.load(open("dependencies.lock.json"))["macos_sdks"]["gstreamer"]["version"])')"
    args+=(-DBUILD_PLUGINS=ALL -DBUILD_PSIMEDIA=ON -DBUILD_DEMO=OFF
        -DPSIMEDIA_ENABLE_SRTP=ON -DSRTP_ROOT="$srtp"
        -DPSIMEDIA_SRTP_LIBRARY="$srtp/lib/libsrtp2.dylib"
        -DPSIMEDIA_SRTP_INCLUDE_DIR="$srtp/include"
        -DPSI_FETCH_MISSING_SOURCES=OFF -DPLUGINS_ROOT_DIR="$source_dir/plugins")
fi
export OSXCROSS_SOURCE_DIR=$source_dir OSXCROSS_BUILD_DIR=build-cross
bash "$driver/configure.sh" "$ARCH" "$target" \
    -DCMAKE_INSTALL_PREFIX="$PWD/stage" -DOPENSSL_ROOT_DIR="$openssl" \
    -DPKG_CONFIG_EXECUTABLE=/usr/bin/pkg-config -DPKG_CONFIG_USE_CMAKE_PREFIX_PATH=FALSE \
    -DQca3-qt6_DIR="$qca/lib/cmake/Qca3-qt6" -DUSE_CCACHE=OFF \
    -DPSI_REQUIRE_PQOMEMO=ON "-DPQOmemo_DIR=$PWD/pqomemo-sdk/lib/cmake/PQOmemo" \
    -DOPENSSL_CRYPTO_LIBRARY="$openssl/lib/libcrypto.3.dylib" -DOPENSSL_INCLUDE_DIR="$openssl/include" \
    -DUSE_QT6=ON -DQT_DEFAULT_MAJOR_VERSION=6 -DBUNDLED_IRIS=ON \
    -DIRIS_BUNDLED_QCA=OFF -DIRIS_SYSTEM_QCA=3 -DIRIS_BUNDLED_USRSCTP=ON \
    -DIRIS_BUNDLED_OMEMO_C=ON -DENABLE_PLUGINS=OFF -DUSE_KEYCHAIN=OFF \
    -DUSE_HUNSPELL=OFF -DBUILD_TESTING=OFF "${args[@]}"
cmake --build build-cross --parallel 3
binary=$(find build-cross -path '*/Psi.app/Contents/MacOS/Psi' -print -quit)
test -x "$binary"
python3 .github/scripts/pqomemo.py --verify "$binary"
python3 - "$(dirname "$binary")/../Info.plist" <<'PYTHON'
import plistlib, sys
with open(sys.argv[1], 'rb') as f:
    types = plistlib.load(f).get('CFBundleURLTypes', [])
if not any('xmpp' in item.get('CFBundleURLSchemes', []) for item in types):
    sys.exit("Psi.app does not declare the xmpp URL scheme")
PYTHON
python3 "$driver/macos_macho.py" "$ARCH" "$target" "$binary"
[[ $PACKAGE == true ]] || exit 0

cmake --install build-cross
app="$PWD/stage/Psi.app"
tool=$(sed -n 's/^CMAKE_INSTALL_NAME_TOOL:FILEPATH=//p' build-cross/CMakeCache.txt)
test -x "$tool"
export PYTHONPATH="$driver"
deploy=(python3 mac/cross/stage.py "$app" /opt/qt-target/current "$ARCH" "$target" "$tool" "$VERSION")
"${deploy[@]}"
mkdir -p "$app/Contents/Resources/licenses"
cp pqomemo-sdk/LICENSE "$app/Contents/Resources/licenses/PQOmemo-LICENSE.txt"
rcodesign sign "$app"
"${deploy[@]}" --verify-only
python3 .github/scripts/pqomemo.py --verify "$app/Contents/MacOS/Psi"
mkdir release-assets
dmg="$PWD/release-assets/psi-$VERSION-macos-$ARCH.dmg"
zapp dmg --no-config --app "$app" --title Psi --format udzo --out "$dmg"
test "$(tail -c 512 "$dmg" | head -c 4)" = koly
