#!/usr/bin/env bash
set -euo pipefail
[[ "$MSYSTEM" == MINGW64 ]]
: "${SDK_ARCHIVE:?Locked SDK archive required}"
: "${QTKEYCHAIN_TAG:?Locked QtKeychain tag required}"
: "${QTKEYCHAIN_COMMIT:?Locked QtKeychain commit required}"

# MSYS2 can inherit HOME=/ from the Windows container account. Use a fresh
# writable home inside the container, rather than writing to the mounted
# checkout or the system configuration.
home_dir=$(mktemp -d /tmp/psi-ci-home.XXXXXX)
export HOME="$home_dir"
export XDG_CONFIG_HOME="$home_dir/.config"
mkdir -p "$XDG_CONFIG_HOME"

# The source checkout belongs to the host runner, not the container user.
git config --global --add safe.directory "$PWD"
git config --global --add safe.directory "$PWD/iris"
git config --global --add safe.directory "$PWD/iris/3rdparty/jdns"
git rev-parse --verify HEAD
git -C iris rev-parse --verify HEAD

# Iris uses its existing local-source discovery for bundled JDNS. Verify the
# pre-fetched revision again inside the network-isolated container.
jdns_commit=$(python -c 'import json, re; v = json.load(open("iris/dependencies.lock.json"))["jdns"]["commit"]; assert re.fullmatch("[0-9a-f]{40}", v); print(v)')
test -f iris/3rdparty/jdns/CMakeLists.txt
test "$(git -C iris/3rdparty/jdns rev-parse HEAD)" = "$jdns_commit"

grep -Fx "QtKeychain tag: $QTKEYCHAIN_TAG" /c/legacy/manifest.txt
grep -Fx "QtKeychain commit: $QTKEYCHAIN_COMMIT" /c/legacy/manifest.txt
bash /c/legacy/smoke.sh

mkdir -p artifacts sdk
unzip -q "sdk-artifact/$SDK_ARCHIVE" -d sdk
test -f sdk/lib/cmake/Qca3-qt5/Qca3-qt5Config.cmake
test -f sdk/lib/cmake/Qt5Keychain/Qt5KeychainConfig.cmake

# The native Windows profile remains the release gate until this compatibility
# build has been validated. Packaging (including translation downloads) is not
# part of this offline experiment.
export BUILD_TESTING=ON PACKAGE_ENABLED=OFF QT_QPA_PLATFORM=offscreen
bash packaging/windows/build_profile.sh legacy-win7 "$PWD/sdk" "$PWD/artifacts" \
    2>&1 | tee artifacts/legacy-container-build.log
