#!/usr/bin/env bash
set -euo pipefail

[[ "$MSYSTEM" == MINGW64 ]]
[[ "${QTKEYCHAIN_COMMIT:-}" =~ ^[0-9a-f]{40}$ ]]
: "${QTKEYCHAIN_TAG:?QtKeychain tag required}"

# The package manager is used only when creating a new image. Consumers never
# update the toolchain or install packages from the rolling repository.
pacman --noconfirm -S --needed \
    curl git zip unzip \
    mingw-w64-x86_64-gcc \
    mingw-w64-x86_64-ccache \
    mingw-w64-x86_64-cmake \
    mingw-w64-x86_64-ninja \
    mingw-w64-ucrt-x86_64-nsis \
    mingw-w64-x86_64-pkgconf \
    mingw-w64-x86_64-python \
    mingw-w64-x86_64-minizip \
    mingw-w64-x86_64-openssl

# Reuse the signed archived Qt5 and other MINGW64 packages from Psi CI.
bash /c/legacy/install-archived.sh \
    mingw-w64-x86_64-libsrtp-2.8.0-1-any.pkg.tar.zst

# QtKeychain is a third-party dependency; compile once against this exact Qt.
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
git clone --depth 1 --branch "$QTKEYCHAIN_TAG" \
    https://github.com/frankosterfeld/qtkeychain.git "$work/qtkeychain"
test "$(git -C "$work/qtkeychain" rev-parse HEAD)" = "$QTKEYCHAIN_COMMIT"
cmake -S "$work/qtkeychain" -B "$work/build" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    "-DCMAKE_INSTALL_PREFIX=$(cygpath -am /mingw64)" \
    -DCMAKE_PREFIX_PATH=/mingw64 \
    -DCMAKE_CXX_FLAGS='-D_WIN32_WINNT=0x0601 -DWINVER=0x0601' \
    -DBUILD_WITH_QT5=ON \
    -DBUILD_SHARED_LIBS=ON \
    -DBUILD_TESTING=OFF \
    -DBUILD_TEST_APPLICATION=OFF \
    -DBUILD_QTQUICK_DEMO=OFF \
    -DBUILD_TRANSLATIONS=OFF
cmake --build "$work/build" --parallel 2
cmake --install "$work/build"

# Make the QtKeychain source and license available with the SDK.
mkdir -p /c/legacy/sources
git -C "$work/qtkeychain" archive --format=tar.gz \
    --prefix=qtkeychain/ "$QTKEYCHAIN_COMMIT" > /c/legacy/sources/qtkeychain.tar.gz

# A complete package inventory covers dependencies pulled in transitively.
{
    printf 'QtKeychain tag: %s\nQtKeychain commit: %s\n' "$QTKEYCHAIN_TAG" "$QTKEYCHAIN_COMMIT"
    printf 'MSYS2 installer SHA256: %s\n' "$MSYS2_INSTALLER_SHA256"
    printf 'MSYS2 installer URL: %s\n\n' "$MSYS2_INSTALLER_URL"
    pacman -Q
} > /c/legacy/manifest.txt
pacman --noconfirm -Scc
