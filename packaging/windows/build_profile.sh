#!/usr/bin/env bash
set -euo pipefail

profile=${1:?usage: build_profile.sh modern|legacy-win7 SDK_DIR OUTPUT_DIR}
sdk_dir=$(cd "${2:?SDK_DIR is required}" && pwd)
output_dir=$(mkdir -p "${3:?OUTPUT_DIR is required}" && cd "$3" && pwd)
source_dir=$(pwd)

build_testing=${BUILD_TESTING:-OFF}
package_enabled=${PACKAGE_ENABLED:-ON}

case "$build_testing" in
    ON|OFF) ;;
    *) echo "BUILD_TESTING must be ON or OFF" >&2; exit 2 ;;
esac
case "$package_enabled" in
    ON|OFF) ;;
    *) echo "PACKAGE_ENABLED must be ON or OFF" >&2; exit 2 ;;
esac

export CCACHE_DIR="$source_dir/.ccache"
export CCACHE_BASEDIR="$source_dir"
mkdir -p "$CCACHE_DIR"
ccache --max-size=1G
ccache --zero-stats

case "$profile" in
    modern)
        winver=0x0A00
        package_os=win10
        nsis_profile=()
        ;;
    legacy-win7)
        winver=0x0601
        package_os=win7
        nsis_profile=(-DLEGACY_WIN7)
        ;;
    *)
        echo "Unknown Windows package profile: $profile" >&2
        exit 2
        ;;
esac

arch=x64
crash=ON
bundled_omemo=OFF
gcc_runtime=libgcc_s_seh-1
if [[ $MSYSTEM == MINGW32 ]]; then
    [[ "$profile" == legacy-win7 && $(gcc -dumpmachine) == i686-w64-mingw32 ]]
    arch=x86
    # The crash reporter uses the x64 unwind API. MSYS2 has no i686 libomemo-c.
    crash=OFF
    bundled_omemo=ON
    # Keep the external libomemo-c checkout consistent with the Iris patch.
    export GIT_CONFIG_COUNT=1 GIT_CONFIG_KEY_0=core.autocrlf GIT_CONFIG_VALUE_0=false
    gcc_runtime=libgcc_s_dw2-1
    nsis_profile+=(-DTARGET_X86)
fi

build_dir="$source_dir/build-msys2-$profile"
stage_dir="$source_dir/package-msys2-$profile"
l10n_dir="$source_dir/.packaging-psi-l10n-$profile"
report="$output_dir/dependencies-$profile.txt"
rm -rf "$build_dir" "$stage_dir" "$l10n_dir"

# Psi translations are packaging input, not a CI compile dependency.
if [[ "$package_enabled" == ON ]]; then
    git init "$l10n_dir"
    git -C "$l10n_dir" fetch --depth 1 https://github.com/psi-im/psi-l10n.git "${PSI_L10N_REF:?}"
    git -C "$l10n_dir" sparse-checkout set translations
    git -C "$l10n_dir" checkout --detach FETCH_HEAD
    l10n_revision=$(git -C "$l10n_dir" rev-parse HEAD)
else
    mkdir -p "$l10n_dir/translations"
    l10n_revision=not-packaged
fi

test -f "$sdk_dir/lib/qca3-qt5/crypto/libqca-ossl.dll"
test -z "$(find "$sdk_dir" -iname '*qca-wincrypto*.dll' -print -quit)"
app=psi
icon=app.ico
version_args=()
if [[ "$package_enabled" == ON ]]; then
    if [[ -n "${RELEASE_VERSION:-}" ]]; then
        cmake "-DPSI_RELEASE_VERSION=$RELEASE_VERSION" -P cmake/modules/psi-release-version.cmake
        version_args=("-DPSI_VERSION=$RELEASE_VERSION")
    else
        app=psi-plus
        icon=app-plus.ico
        version_args=(-DPSI_PLUS=ON)
        nsis_profile+=(-DPSI_PLUS)
    fi
fi

plugins=(-DBUILD_PLUGINS=NONE -DBUILD_PSIMEDIA=OFF)
if [[ "$profile" == legacy-win7 && "$package_enabled" == ON ]]; then
    # Build all C++ modules with Psi's MinGW toolchain. Only the GStreamer
    # C API and runtime come from the verified Windows 7 SDK.
    gst_var=GSTREAMER_1_0_ROOT_MSVC_X86_64
    if [[ $arch == x86 ]]; then gst_var=GSTREAMER_1_0_ROOT_MSVC_X86; fi
    gst=$(cygpath -am "${!gst_var:?Win7 GStreamer SDK required}")
    # The SDK ships an older MinGW runtime alongside its import libraries.
    # Resolve libstdc++ and the CRT from our compiler before those directories.
    gcc_lib=$(cygpath -am "$(dirname "$(g++ -print-file-name=libstdc++.dll.a)")")
    crt_lib=$(cygpath -am "$(dirname "$(gcc -print-file-name=libmingw32.a)")")
    # Exclude WinRT-dependent optional providers before PsiMedia computes
    # its dependency closure and manifest. Keep WASAPI, WDM and GDI.
    gst_plugins="$build_dir/gst-win7"
    mkdir -p "$gst_plugins"
    for dll in "$gst"/lib/gstreamer-1.0/gst*.dll; do
        case "${dll##*/}" in
            gstwasapi2.dll|gstmediafoundation.dll|gstd3d11.dll) continue ;;
        esac
        cp "$dll" "$gst_plugins/"
    done

    # The archived MSYS2 libSRTP imports OpenSSL 3 even on OpenSSL 4
    # runners. Rebuild the same source revision as macOS with this SDK.
    srtp="$build_dir/srtp"
    ref=$(python -c 'import json; print(json.load(open("dependencies.lock.json"))["macos_sdks"]["libsrtp"]["commit"])')
    [[ "$ref" =~ ^[0-9a-f]{40}$ ]]
    git init -q "$srtp/src"
    git -C "$srtp/src" fetch --depth 1 https://github.com/cisco/libsrtp.git "$ref"
    test "$(git -C "$srtp/src" rev-parse FETCH_HEAD)" = "$ref"
    git -C "$srtp/src" checkout --detach FETCH_HEAD
    cmake -S "$srtp/src" -B "$srtp/build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        "-DCMAKE_C_FLAGS=-D_WIN32_WINNT=$winver -DWINVER=$winver" \
        -DCMAKE_INSTALL_PREFIX="$srtp" -DLIBSRTP_TEST_APPS=OFF -DENABLE_WARNINGS_AS_ERRORS=OFF \
        -DBUILD_SHARED_LIBS=ON -DENABLE_OPENSSL=ON
    cmake --build "$srtp/build" --parallel 4
    cmake --install "$srtp/build"
    plugins=(
        "-DCMAKE_MODULE_LINKER_FLAGS=-L$gcc_lib -L$crt_lib"
        -DBUILD_PLUGINS=ALL -DBUILD_PSIMEDIA=ON -DBUILD_DEMO=OFF
        -DPSIMEDIA_ENABLE_SRTP=ON "-DSRTP_ROOT=$srtp"
        "-DPSIMEDIA_SRTP_LIBRARY=$srtp/lib/libsrtp2.dll.a"
        "-DPSIMEDIA_SRTP_INCLUDE_DIR=$srtp/include"
        "-DBIN_INSTALL_DIR=$stage_dir"
        -DPSIMEDIA_WINDOWS_VIDEO_SOURCE=ksvideosrc
        "-DPSIMEDIA_GSTREAMER_RUNTIME_PLUGIN_DIR=$gst_plugins"
        -DPSIMEDIA_INSTALL_GSTREAMER_RUNTIME=ON
        "-DGST_SDK_PATH=$gst" "-DGST_SDK=$gst"
        -DPKG_CONFIG_ARGN=--define-prefix
        "-DPLUGINS_INSTALL_PATH=$stage_dir/plugins"
    )
fi

cmake -S . "${version_args[@]}" -B "$build_dir" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DUSE_CRASH="$crash" \
    -DCMAKE_INSTALL_PREFIX="$stage_dir" \
    "-DCMAKE_PREFIX_PATH=$sdk_dir;$MINGW_PREFIX" \
    "-DQca3-qt5_DIR=$sdk_dir/lib/cmake/Qca3-qt5" \
    "-DQt5Keychain_DIR=$sdk_dir/lib/cmake/Qt5Keychain" \
    "-DTRANSLATIONS_DIR=$l10n_dir/translations" \
    "-DCMAKE_C_FLAGS=-D_WIN32_WINNT=$winver -DWINVER=$winver" \
    "-DCMAKE_CXX_FLAGS=-D_WIN32_WINNT=$winver -DWINVER=$winver -g1" \
    -DQT_DEFAULT_MAJOR_VERSION=5 \
    -DUSE_QT6=OFF \
    -DUSE_MXE=OFF \
    -DUSE_CCACHE=ON \
    -DBUNDLED_IRIS=ON \
    -DBUNDLED_IRIS_ALL=OFF \
    -DIRIS_BUNDLED_QCA=OFF \
    -DIRIS_SYSTEM_QCA=3 \
    -DIRIS_BUNDLED_USRSCTP=OFF \
    -DIRIS_BUNDLED_OMEMO_C="$bundled_omemo" \
    -DENABLE_OMEMO=ON \
    -DUSRSCTP_INCLUDE_DIR=$MINGW_PREFIX/include \
    -DUSRSCTP_LIB_DIR=$MINGW_PREFIX/lib \
    -DHUNSPELL_INCLUDE_DIR=$MINGW_PREFIX/include/hunspell \
    -DUSE_HUNSPELL=ON \
    -DUSE_KEYCHAIN=ON \
    -DBUILD_TESTING="$build_testing" \
    "${plugins[@]}" \
    -DONLY_BINARY=OFF \
    -DINSTALL_EXTRA_FILES=ON \
    2>&1 | tee "$output_dir/configure-$profile.log"

configure_log="$output_dir/configure-$profile.log"
grep -F 'QCA: selected system QCA 3' "$configure_log"
grep -F 'Found UsrSCTP' "$configure_log"
if [[ $bundled_omemo == OFF ]]; then
    grep -Eq 'Found (PkgConfig::)?OmemoC|libomemo-c' "$configure_log"
fi
if [[ -z "${RELEASE_VERSION:-}" ]]; then
    grep -Eq '^-- Git Version [0-9]' "$configure_log"
fi
! grep -F 'Git Version windows-sdk-' "$configure_log"
grep -Eq '^BUNDLED_IRIS:BOOL=ON$' "$build_dir/CMakeCache.txt"
grep -Eq '^IRIS_BUNDLED_QCA:BOOL=OFF$' "$build_dir/CMakeCache.txt"
grep -Eq '^IRIS_BUNDLED_USRSCTP:BOOL=OFF$' "$build_dir/CMakeCache.txt"
grep -Eq "^IRIS_BUNDLED_OMEMO_C:BOOL=$bundled_omemo$" "$build_dir/CMakeCache.txt"
grep -Eq '^HUNSPELL_LIBRARY:FILEPATH=.*libhunspell' "$build_dir/CMakeCache.txt"
grep -Eq '^MINIZIP_LIBRARY:FILEPATH=.*libminizip' "$build_dir/CMakeCache.txt"
grep -F 'Found ccache at ' "$configure_log"

cmake --build "$build_dir" --parallel 4
if [[ $crash == ON ]]; then
    cmake --build "$build_dir" --target PsiCrashProbe --parallel 4
    python packaging/windows/test_crash_symbols.py "$build_dir/psi"
fi
if [[ "$build_testing" == ON ]]; then
    test_path="$sdk_dir/bin:$MINGW_PREFIX/bin:$PATH"
    echo "CTest runtime PATH: $sdk_dir/bin;$MINGW_PREFIX/bin"
    # Relocatable QCA no longer searches the SDK's original install prefix.
    # Tests execute outside the deployed application tree.
    export QCA_PLUGIN_PATH="$(cygpath -w "$sdk_dir/lib/qca3-qt5")"
    export PSI_TEST_REQUIRE_DTLS=1
    export PSI_TEST_DTLS_PROVIDER=qca-ossl
    echo "CTest QCA_PLUGIN_PATH: $QCA_PLUGIN_PATH"


    for test_exe in \
        "$build_dir"/src/avcall/unittest/*.exe \
        "$build_dir"/psi/avcall*_test.exe \
        "$build_dir"/tests/avcall/backend-lifecycle/*.exe; do
        [[ -f "$test_exe" ]] || continue
        echo "Runtime imports for $test_exe:"
        objdump -p "$test_exe" | sed -n 's/^[[:space:]]*DLL Name: /  /p'
    done

    if ! PATH="$test_path" ctest --test-dir "$build_dir" --output-on-failure --no-tests=error -V -R '^(avcall|console_output$)'; then
        # A Windows process that aborts loses its pipe-buffered QTest output.
        # Run each QTest function separately to report where it terminates.
        for test_exe in "$build_dir"/psi/avcall*_test.exe; do
            functions=$(PATH="$test_path" QT_QPA_PLATFORM=offscreen "$test_exe" -functions 2>/dev/null \
                | tr -d '\r' | sed -n 's/()$//p') || true
            [[ -n "$functions" ]] || continue
            for function in $functions; do
                status=0
                PATH="$test_path" QT_QPA_PLATFORM=offscreen "$test_exe" "$function" \
                    > "$build_dir/qtest-function.log" 2>&1 || status=$?
                if [[ $status -ne 0 ]]; then
                    echo "$(basename "$test_exe") $function exited with $status"
                    cat "$build_dir/qtest-function.log"
                fi
            done
        done
        exit 8
    fi
fi
ccache --show-stats

if [[ "$package_enabled" != ON ]]; then
    echo "CI-only profile completed; packaging disabled."
    exit 0
fi

cmake --install "$build_dir"
test -f "$stage_dir/$app.exe"
if [[ "$profile" == legacy-win7 ]]; then
    test -f "$stage_dir/gstreamer-runtime.txt"
    cp "$srtp"/lib/*srtp2*.dll "$stage_dir/"
    # PsiMedia also finds the GCC runtimes shipped in the GStreamer SDK.
    # All modules in this process must use the compiler's runtime instead.
    cp $MINGW_PREFIX/bin/{libstdc++-6,$gcc_runtime,libwinpthread-1}.dll "$stage_dir/"
fi

if [[ $crash == ON ]]; then
    test -s "$stage_dir/PsiCrashReporter.exe"
    python packaging/windows/crash_symbols.py package "$stage_dir/$app.exe" "$output_dir" --tag "${RELEASE_VERSION:-updates-nightly}"
    strip --strip-debug "$stage_dir/PsiCrashReporter.exe"
else
    strip --strip-debug "$stage_dir/$app.exe"
fi
! objdump -h "$stage_dir/$app.exe" | grep -Eq '[.]debug(_|$)'

test -n "$(find "$stage_dir/translations" -maxdepth 1 -type f -name 'psi_*.qm' -print -quit)"

# Keep the portable tree useful on its own. The NSIS installer consumes exactly
# the same tree, so these files are automatically present there as well.
cp "$source_dir/COPYING" "$stage_dir/COPYING"
cp "$source_dir/README.html" "$stage_dir/README.html"

# MSYS2 suffixes Qt5 host tools to allow Qt5 and Qt6 to coexist. The packaging
# helper also supports the upstream unsuffixed name; provide that alias for the
# current MSYS2 Qt5 package without maintaining another Qt deployment path.
if [[ ! -f $MINGW_PREFIX/bin/windeployqt.exe ]]; then
    if [[ -f $MINGW_PREFIX/bin/windeployqt-qt5.exe ]]; then
        cp $MINGW_PREFIX/bin/windeployqt-qt5.exe $MINGW_PREFIX/bin/windeployqt.exe
    else
        echo "Neither windeployqt.exe nor windeployqt-qt5.exe was found" >&2
        exit 1
    fi
fi

python packaging/windows/prepare_package.py \
    --executable "$app.exe" \
    --profile "$profile" \
    --root "$stage_dir" \
    --sdk "$sdk_dir" \
    --arch "$arch" --mingw-prefix $MINGW_PREFIX \
    --source-root "$source_dir" \
    --qt-conf "$source_dir/win32/qt.conf" \
    --report "$report"

app_version=$(python - "$build_dir/src/psi_win.rc" <<'PY'
import re
import sys
from pathlib import Path

text = Path(sys.argv[1]).read_text(encoding="utf-8")
match = re.search(r'VALUE "ProductVersion", "([^"\\]+)\\0"', text)
if not match:
    raise SystemExit("Could not read ProductVersion from generated psi_win.rc")
print(match.group(1))
PY
)

# Reuse the numeric metadata generated by CMake for the PE resource.
numeric_version=$(python - "$build_dir/src/psi_win.rc" <<'PY'
import re
import sys
from pathlib import Path

text = Path(sys.argv[1]).read_text(encoding="utf-8")
match = re.search(r'^FILEVERSION ([0-9]+,[0-9]+,[0-9]+,[0-9]+)$', text, re.M)
if not match:
    raise SystemExit("Could not read FILEVERSION from generated psi_win.rc")
print(match.group(1).replace(",", "."))
PY
)

psi_revision=$(git rev-parse HEAD)
cat > "$stage_dir/BUILD-INFO.txt" <<EOF
Psi Windows package
===================
Psi version: $app_version
Psi revision: $psi_revision
Windows profile: $profile ($arch)
Compiler baseline: _WIN32_WINNT=$winver, WINVER=$winver
Translations: psi-im/psi-l10n $l10n_revision
EOF

if [[ -n "${RELEASE_VERSION:-}" ]]; then
    [[ "$app_version" == "$RELEASE_VERSION" ]]
fi
package_base="$app-${app_version}-${package_os}-$arch"
zip_file="$output_dir/${package_base}.zip"
setup_file="$output_dir/${package_base}-setup.exe"
manifest="$output_dir/uninstall-$profile.nsh"

python packaging/windows/generate_nsis_manifest.py \
    --root "$stage_dir" \
    --output "$manifest"

needs_vcredist=$(python - "$report" <<'PY'
import sys
from pathlib import Path

lines = Path(sys.argv[1]).read_text(encoding="utf-8").splitlines()
try:
    start = lines.index("MSVC runtime imports:") + 1
except ValueError:
    raise SystemExit("dependency report has no MSVC runtime section")
values = []
for line in lines[start:]:
    if not line.strip():
        break
    values.append(line.strip())
print("true" if values and values != ["none"] else "false")
PY
)

nsis_vcredist=()
if [[ "$needs_vcredist" == true ]]; then
    redist="$output_dir/vc_redist-$profile.$arch.exe"
    if [[ "$profile" == modern ]]; then
        redist_url="https://aka.ms/vc14/vc_redist.$arch.exe"
    else
        redist_url="https://aka.ms/vs/17/release/vc_redist.$arch.exe"
    fi
    echo "Downloading Microsoft Visual C++ Redistributable: $redist_url"
    curl --fail --location --retry 3 --output "$redist" "$redist_url"
    test -s "$redist"
    nsis_vcredist=(-DVC_REDIST="$(cygpath -aw "$redist")")
fi

rm -f "$zip_file" "$setup_file"
(
    cd "$stage_dir"
    zip -9 -r "$zip_file" .
)
unzip -t "$zip_file"

# Use the host compiler without adding UCRT64 DLLs to the MINGW64 search path.
# Older images and local builds may still provide makensis on PATH.
nsis_compiler=${MAKENSIS:-makensis}
if [[ -z "${MAKENSIS:-}" && -x /ucrt64/bin/makensis.exe ]]; then
    nsis_compiler=/ucrt64/bin/makensis.exe
fi
"$nsis_compiler" \
    "${nsis_profile[@]}" \
    "${nsis_vcredist[@]}" \
    -DAPP_VERSION="$app_version" \
    -DAPP_VERSION_NUMERIC="$numeric_version" \
    -DSOURCE_DIR="$(cygpath -aw "$stage_dir")" \
    -DUNINSTALL_MANIFEST="$(cygpath -aw "$manifest")" \
    -DOUTPUT_FILE="$(cygpath -aw "$setup_file")" \
    -DAPP_ICON="$(cygpath -aw "$source_dir/win32/$icon")" \
    -DLICENSE_FILE="$(cygpath -aw "$source_dir/COPYING")" \
    packaging/windows/psi.nsi

test -s "$setup_file"
if [[ "$profile" == legacy-win7 ]]; then
    # Run only after packaging so the probe cannot enter either deliverable.
    # Resolve DLLs from the application directory and Windows alone.
    (
        probe="$stage_dir/check_plugin_load.exe"
        launcher="$stage_dir/gst-launch-1.0.exe"
        trap 'rm -f "$probe" "$launcher" "$stage_dir/avatar-test.jpg"' EXIT
        cp "$gst/bin/gst-launch-1.0.exe" "$launcher"
        g++ -std=c++17 packaging/windows/check_plugin_load.cpp -o "$probe" $(pkg-config --cflags --libs Qt5Gui)
        cd "$stage_dir"
        system_path="$(cygpath -u "$WINDIR")/System32"
        PATH="$system_path" "$probe"
        # Loading gstjpeg alone does not exercise the codec ABI.
        GST_PLUGIN_SYSTEM_PATH_1_0="$(cygpath -am "$stage_dir/gstreamer-1.0")" \
            GST_REGISTRY_1_0="$(cygpath -am "$build_dir/jpeg-registry.bin")" \
            GST_REGISTRY_FORK=no PATH="$system_path" "$launcher" -q \
            filesrc location=avatar-test.jpg ! jpegdec ! fakesink
        echo "GStreamer JPEG decode passed"
    )
fi
echo "$app_version" > "$output_dir/version-$profile.txt"
echo "Created $zip_file"
echo "Created $setup_file"
