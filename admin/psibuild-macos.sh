#!/usr/bin/env bash

set -euo pipefail

# Must be run from the Psi repository root.
if [[ ! -f CMakeLists.txt || ! -f dependencies.lock.json ]]; then
    echo "Run this script from the Psi repository root."
    exit 1
fi

if [[ "$(uname -s)" != "Darwin" ]]; then
    echo "This script is for macOS."
    exit 1
fi

# Install required dependencies using brew
# $ brew install cmake-app ninja ccache pkgconf openssl@3 aqtinstall

OPENSSL_ROOT_DIR="$(brew --prefix openssl@3)"

# Qt version used by the current macOS CI.
QT_VERSION="$(python3 -c 'import json; print(json.load(open("dependencies.lock.json"))["qt"]["windows_msvc_qt6"])')"

QT_ROOT_DIR="$HOME/Qt/${QT_VERSION}/macos"

# Install Qt if it is not already present.
if [[ ! -x "$QT_ROOT_DIR/bin/qmake" ]]; then
    echo "Installing Qt ${QT_VERSION}..."

    "aqt" install-qt mac desktop "$QT_VERSION" clang_64 \
        -m qtmultimedia qtimageformats \
        -O "$HOME/Qt"
fi

export QT_ROOT_DIR
export OPENSSL_ROOT_DIR
export PATH="$QT_ROOT_DIR/bin:$PATH"

# Initialize the submodules used by CI.
git submodule update --init --depth 1 \
    iris \
    3rdparty/http-parser \
    3rdparty/qhttp \
    3rdparty/qite \
    3rdparty/qsourcehighlite

# Build
ccache --max-size=1G

cmake -S . -B build -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_PREFIX_PATH="$QT_ROOT_DIR;$OPENSSL_ROOT_DIR" \
    -DOPENSSL_ROOT_DIR="$OPENSSL_ROOT_DIR" \
    -DCMAKE_C_COMPILER_LAUNCHER=ccache \
    -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
    -DCMAKE_CXX_FLAGS="-DALLOW_QT_PLUGINS_DIR" \
    -DUSE_QT6=ON \
    -DQT_DEFAULT_MAJOR_VERSION=6 \
    -DBUNDLED_IRIS=ON \
    -DIRIS_BUNDLED_QCA=ON \
    -DIRIS_BUNDLED_USRSCTP=ON \
    -DIRIS_BUNDLED_OMEMO_C=ON \
    -DENABLE_PLUGINS=OFF \
    -DBUILD_PSIMEDIA=OFF \
    -DUSE_KEYCHAIN=OFF \
    -DUSE_HUNSPELL=OFF \
    -DCPACK_BINARY_DRAGNDROP=ON \
    -DBUILD_TESTING=OFF

cmake --build build --parallel 3

echo
echo "Build completed."
echo "Output directory: $(pwd)/build"

echo "Packaging"

mkdir -p "$(pwd)/build/dist"
cpack \
    --config "$(pwd)/build/CPackConfig.cmake" \
    -G DragNDrop \
    -B build/dist \
    --verbose
