#!/usr/bin/env bash
# Rebuild the exact locked SRTP source for the AppImage's target glibc.
# Never copy an SDK binary built for a newer distribution.
set -euo pipefail
lock=${1:?dependency lock required}
work=${2:?work directory required}
prefix="$work/install"
entry=.linux_sdks.gstreamer_extra_ubuntu_2404_x86_64
read_lock() { jq -er "$entry.$1" "$lock"; }
repo=$(read_lock repository)
tag=$(read_lock tag)
archive=$(read_lock sources_archive)
digest=$(read_lock sources_sha256)
test "$repo" = psi-im/psimedia
[[ "$tag" =~ ^gstreamer-sdk-linux-v[0-9]+$ ]]
test "$archive" = gstreamer-extra-ubuntu-24.04-x86_64-sources.tar.xz
[[ "$digest" =~ ^[0-9a-f]{64}$ ]]
mkdir -p "$work/src"
gh release download "$tag" -R "$repo" -p "$archive" -D "$work"
printf '%s  %s\n' "$digest" "$work/$archive" | sha256sum --check -
# The archive contains upstream libSRTP and the accompanying build lock.
tar -xJf "$work/$archive" -C "$work" ./libsrtp.tar.xz ./gstreamer-extra.lock.json
jq -e --arg tag "$tag" '.sdk_tag == $tag and .libsrtp.crypto_backend == "openssl"' \
    "$work/gstreamer-extra.lock.json"
tar -xJf "$work/libsrtp.tar.xz" -C "$work/src"
cmake -S "$work/src" -B "$work/build" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$prefix" -DCMAKE_INSTALL_LIBDIR=lib \
    -DBUILD_SHARED_LIBS=ON -DENABLE_OPENSSL=ON -DENABLE_NSS=OFF \
    -DENABLE_MBEDTLS=OFF -DOPENSSL_USE_STATIC_LIBS=FALSE -DLIBSRTP_TEST_APPS=ON
cmake --build "$work/build" --parallel 4
ctest --test-dir "$work/build" --output-on-failure --timeout 60
cmake --install "$work/build"
test -s "$prefix/include/srtp2/srtp.h"
test -s "$prefix/lib/libsrtp2.so"
soname=$(readelf -d "$prefix/lib/libsrtp2.so" | sed -n 's/.*(SONAME).*\[\(.*\)\].*/\1/p')
printf 'SRTP SONAME: %s\n' "$soname"
# libSRTP releases may encode the full major.minor.patch in DT_SONAME.
if ! [[ "$soname" =~ ^libsrtp2\.so(\.[0-9]+)+$ ]]; then
    echo "Unexpected libSRTP SONAME: $soname" >&2
    exit 1
fi
test -s "$prefix/lib/$soname"
deps=$(ldd "$prefix/lib/$soname")
printf '%s\n' "$deps"
grep -Eq 'libcrypto\.so\.3[[:space:]]+=>' <<< "$deps"
if grep -Eq 'not found|lib(nss3|nssutil3|nspr4|softokn3|freebl3)\.so' <<< "$deps"; then exit 1; fi
printf 'SRTP_APPIMAGE_PREFIX=%s\nSRTP_APPIMAGE_SONAME=%s\nSRTP_APPIMAGE_SOURCES=%s\nSRTP_SOURCE_COMMIT=%s\nSRTP_SOURCE_SHA256=%s\n' \
    "$prefix" "$soname" "$work/libsrtp.tar.xz" "$(jq -er .libsrtp.commit "$work/gstreamer-extra.lock.json")" "$digest" >> "$GITHUB_ENV"
