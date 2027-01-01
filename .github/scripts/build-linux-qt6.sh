#!/usr/bin/env bash
# Shared Linux Qt6 configure/build implementation for BASIC and AppImage.
# Callers own dependency setup, profile-specific flags, tests and packaging.
set -euo pipefail
if (( $# < 3 )); then
    echo "Usage: $0 <source-dir> <build-dir> <prefix-path> [profile CMake arguments...]" >&2
    exit 2
fi
source_dir=$1
build_dir=$2
prefix_path=$3
shift 3
: "${IRIS_BUNDLED:?Select the locked Iris SDK or gitlink before building}"
case "$IRIS_BUNDLED" in
    ON|OFF) ;;
    *) echo "Invalid IRIS_BUNDLED: $IRIS_BUNDLED" >&2; exit 2 ;;
esac
cmake -S "$source_dir" -B "$build_dir" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    "-DCMAKE_PREFIX_PATH=$prefix_path" \
    -DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
    -DPSI_REQUIRE_PQOMEMO=ON -DUSE_QT6=ON -DQT_DEFAULT_MAJOR_VERSION=6 \
    -DBUNDLED_IRIS="$IRIS_BUNDLED" \
    -DIRIS_BUNDLED_QCA=OFF -DIRIS_SYSTEM_QCA=3 \
    -DIRIS_BUNDLED_USRSCTP=OFF -DIRIS_BUNDLED_OMEMO_C=OFF \
    "$@"
cmake --build "$build_dir" --parallel 4
