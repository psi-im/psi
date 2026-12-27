#!/usr/bin/env bash
set -euo pipefail
[[ "$MSYSTEM" == MINGW64 ]]
[[ "$(gcc -dumpmachine)" == x86_64-w64-mingw32 ]]
test -s /c/legacy/manifest.txt
pacman -Q mingw-w64-x86_64-qt5-base mingw-w64-x86_64-qt5-tools \
    mingw-w64-x86_64-qt5-multimedia mingw-w64-x86_64-qt5-svg \
    mingw-w64-x86_64-qt5-winextras mingw-w64-x86_64-libsrtp \
    mingw-w64-x86_64-libomemo-c mingw-w64-x86_64-protobuf-c \
    mingw-w64-x86_64-usrsctp mingw-w64-x86_64-hunspell
test "$(pacman -Q mingw-w64-x86_64-qt5-base)" = \
    'mingw-w64-x86_64-qt5-base 5.15.19+kde+r96-4'

for tool in cmake ninja ccache git python objdump zip unzip pkg-config; do
    command -v "$tool"
done
/ucrt64/bin/makensis.exe -VERSION
# Qt5 tools are sometimes suffixed in MSYS2.
test -f /mingw64/bin/windeployqt.exe || test -f /mingw64/bin/windeployqt-qt5.exe
test -f /mingw64/lib/cmake/Qt5Keychain/Qt5KeychainConfig.cmake
# Fail if an internal QCA SDK was accidentally baked into the base image.
test -z "$(find /mingw64 -iname 'Qca*-config.cmake' -o -iname 'Qca*Config.cmake' -o -iname '*qca*.dll')"
if pacman -Q | grep -E '^mingw-w64-x86_64-(qca|jdns|iris|psi)([[:space:]-]|$)'; then
    echo 'Internal project package present in base image' >&2
    exit 1
fi

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cat > "$work/CMakeLists.txt" <<'CMAKE'
cmake_minimum_required(VERSION 3.16)
project(legacy_toolchain_smoke LANGUAGES CXX)
set(CMAKE_AUTOMOC ON)
set(CMAKE_CXX_STANDARD 17)
find_package(Qt5 5.15.19 EXACT REQUIRED COMPONENTS Core Gui Widgets Network Multimedia Svg Sql WinExtras Test)
find_package(Qt5Keychain CONFIG REQUIRED)
find_package(OpenSSL REQUIRED)
add_executable(smoke main.cpp)
target_compile_definitions(smoke PRIVATE _WIN32_WINNT=0x0601 WINVER=0x0601)
target_link_libraries(smoke PRIVATE Qt5::Core Qt5::Widgets ${QTKEYCHAIN_LIBRARIES} OpenSSL::Crypto)
enable_testing()
add_test(NAME runtime COMMAND smoke)
CMAKE
cat > "$work/main.cpp" <<'CPP'
#include <QCoreApplication>
#include <QObject>
#include <qt5keychain/keychain.h>
#include <openssl/crypto.h>
#include <windows.h>
static_assert(_WIN32_WINNT == 0x0601 && WINVER == 0x0601);
class Probe : public QObject {
    Q_OBJECT
};
int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    Probe probe;
    QKeychain::ReadPasswordJob job(QStringLiteral("legacy-toolchain-smoke"));
    return job.service().isEmpty() || !OpenSSL_version_num();
}
#include "main.moc"
CPP
cmake -S "$work" -B "$work/build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_PREFIX_PATH=/mingw64
cmake --build "$work/build" --parallel 2
ctest --test-dir "$work/build" --output-on-failure --no-tests=error
