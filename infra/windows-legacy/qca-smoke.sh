#!/usr/bin/env bash
set -euo pipefail
# The host verifies the tag and commit before mounting the checkout.
: "${QCA_VERSION:?Missing locked QCA version}"
cmake -S /c/qca-src -B /c/work/qca-build -G Ninja \
  -DQCA_VERSION="$QCA_VERSION" \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=C:/work/qca-sdk \
  -DCMAKE_C_FLAGS="-D_WIN32_WINNT=0x0601 -DWINVER=0x0601" \
  -DCMAKE_CXX_FLAGS="-D_WIN32_WINNT=0x0601 -DWINVER=0x0601" \
  -DBUILD_WITH_QT6=OFF -DBUILD_SHARED_LIBS=ON \
  -DBUILD_TESTS=OFF -DBUILD_TOOLS=OFF "-DBUILD_PLUGINS=wincrypto;wingss" \
  -DCMAKE_DISABLE_FIND_PACKAGE_OpenSSL=TRUE -DLOAD_SHARED_PLUGINS=ON \
  -DQCA_SUFFIX=qt5 -DUSE_RELATIVE_PATHS=ON
cmake --build /c/work/qca-build --parallel 2
cmake --install /c/work/qca-build
test -f /c/work/qca-sdk/lib/cmake/Qca3-qt5/Qca3-qt5Config.cmake
test -n "$(find /c/work/qca-sdk/bin -iname '*qca3-qt5*.dll' -print -quit)"
