# Building Psi from source

This guide is the reference for Psi's CMake configuration and common build profiles. See [dependency locks](docs/dependency-lock.md) for the exact dependencies used by official packages and [AppImage releases](docs/appimage-release.md) for Linux packaging and runtime checks.

## Prepare the sources and toolchain

Qt 6 is the default (Qt 6.4 or later); the maintained Windows legacy CI requires Qt 5.15. C++20 is needed for current PsiMedia. Use a recent CMake (the top-level script declares 3.12, but newer Qt and bundled dependencies may require newer versions), Git and a suitable compiler. Ninja is recommended. The official modern Windows profile uses MSVC 2022 and Qt 6.12; Linux packaging uses Ubuntu 24.04 and CMake 4.3.5.

For a Git checkout:

```sh
git clone --recursive https://github.com/psi-im/psi.git
cd psi
```

For an existing checkout run git submodule update --init --recursive. GitHub's automatically generated source archive does not contain submodule contents. Use the all-in-one archive, or initialize the submodules in a checkout.

The all-in-one source archive includes Psi, its recursive Git submodules, official Plugins, PsiMedia and translations at the selected release revisions. The archive preserves the historical merged layout (plugins/generic, plugins/unix, plugins/generic/psimedia and translations); Psi's plugin API headers are kept in plugins/include and cannot be overwritten. SOURCE-MANIFEST.json identifies the actual revisions. Git release tags are the only tracked application version source. In a normal checkout CMake infers the version and development revision from the nearest reachable release tag; shallow checkouts need the relevant tag and ancestry for an exact version. Without them, development builds warn and use `1.5.99` (with the available Git revision); production builds fail instead. An external packaging tool can supply a generated, untracked `.version` file, as in QCA and Iris. CMake never fetches history itself. Git expands the tracked `.archive-version` template through `.gitattributes` `export-subst` when exporting a tarball or ZIP. The template has no hardcoded version. All-in-one exports stamp the requested release version into the same file (including candidates not yet tagged). CMake ignores the unexpanded template in a normal checkout and reads expanded metadata in builds without Git. GitHub-generated archives still omit submodule contents; prefer the all-in-one archive for offline builds. An explicit `-DPSI_VERSION` remains a manual override. To create an archive from a checked-out release:

```sh
git submodule update --init --recursive
python3 packaging/source/create_archive.py
```

Use Python 3.12 or later for archive generation. Building an extracted archive does not require this script or Git for the included sources. The archive is not a complete compiler/Qt SDK and does not vendor every transitive library. In particular, bundled Iris dependencies and bundled QtKeychain can fetch additional sources. For distro/offline builds provide system libraries and disable those bundled choices as shown below.

## Common build profiles

All commands start at the root of Psi's source tree. Use a distinct build directory for each profile, especially when switching Qt versions or compilers.

### Standard desktop application

This builds Psi with native plugin-loading support and native OMEMO/calls support; it does not build the optional Plugins collection or media provider. External compatible plugins can be installed afterwards.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$HOME/.local" \
  -DUSE_QT6=ON -DBUILD_PLUGINS=NONE -DBUILD_PSIMEDIA=OFF \
  -DBUILD_TESTING=OFF
cmake --build build --parallel
cmake --install build --prefix "$HOME/.local"
```

Configure the intended installation prefix from the start for a real installation (-DCMAKE_INSTALL_PREFIX=...); some runtime paths are configured at build time.

### Small desktop build

Disable optional integration, encryption/calls features and spellchecking if not needed. This still installs the data required by the desktop application and retains TLS, core XMPP and the plugin loader.

```sh
cmake -S . -B build-min -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DUSE_QT6=ON \
  -DBUILD_PLUGINS=NONE -DBUILD_PSIMEDIA=OFF \
  -DENABLE_OMEMO=OFF -DENABLE_AVCALL=OFF \
  -DIRIS_ENABLE_JINGLE_SCTP=OFF -DUSE_KEYCHAIN=OFF \
  -DUSE_HUNSPELL=OFF -DUSE_ASPELL=OFF -DUSE_ENCHANT=OFF \
  -DBUILD_TESTING=OFF
cmake --build build-min --parallel
```

### All-in-one application (Linux)

Build the official plugins and media provider with Psi, using local sources when present. Missing requested sources are fetched into the build directory, using the plugin release tag and PsiMedia commit in dependencies.lock.json. Nothing is downloaded for optional extensions that were not selected.

```sh
cmake -S . -B build-full -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr \
  -DUSE_QT6=ON -DBUILD_PLUGINS=ALL -DBUILD_PSIMEDIA=ON \
  -DENABLE_AVCALL=ON -DENABLE_OMEMO=ON \
  -DIRIS_BUNDLED_QCA=OFF -DIRIS_SYSTEM_QCA=3 \
  -DBUILD_TESTING=OFF
cmake --build build-full --parallel
DESTDIR="$PWD/stage-full" cmake --install build-full
```

Install the additional plugin, GStreamer and SRTP development dependencies before configuring. The official Windows binaries instead combine separately released, verified plugins and PsiMedia with Psi; see the Windows profile below. Use a shared QCA when supported by the platform, so the application and plugins do not accidentally load incompatible crypto implementations.

### Offline distro build / selected plugins

Use an extracted all-in-one archive or supply the source directories yourself. The following example assumes compatible Iris, QCA3, QtKeychain and other development packages are already installed:

```sh
cmake -S . -B build-distro -G Ninja \
  -DCMAKE_INSTALL_PREFIX=/usr -DCMAKE_BUILD_TYPE=Release \
  -DUSE_QT6=ON -DBUNDLED_IRIS=OFF -DIRIS_SYSTEM_QCA=3 \
  -DBUNDLED_KEYCHAIN=OFF -DPSI_FETCH_MISSING_SOURCES=OFF \
  -DBUILD_PLUGINS="otrplugin;chessplugin" -DBUILD_PSIMEDIA=ON \
  -DINSTALL_PLUGINS_SDK=ON -DBUILD_TESTING=OFF
cmake --build build-distro --parallel
DESTDIR="$PWD/pkg" cmake --install build-distro
```

For a distro with only a system QCA3/JDNS/OMEMO/SCTP installation, select bundled Iris but disable its bundled dependencies. PSI_FETCH_MISSING_SOURCES controls only Plugins and PsiMedia, not the nested Iris/QtKeychain download mechanisms. An entirely network-isolated build must supply those dependencies as well.

## Platform-specific builds

### GNU/Linux and BSD

For Ubuntu 24.04 install a C++ toolchain, Qt6 development modules (Base, Multimedia, SVG, Tools/Linguist), Qt SQLite driver and the development libraries used by the selected configuration. The [Ubuntu CI workflow](.github/workflows/ubuntu.yml) is the maintained package list, including the pinned QCA3 SDK; the [Fedora workflow](.github/workflows/fedora.yml) shows the corresponding Fedora configuration. QCA2 is a separate ABI and is not a replacement for QCA3. On BSD, use the native packages/ports for the same libraries; those configurations are not currently part of official package CI.

For AppImage, use the [AppImage packaging workflow](.github/workflows/appimage-packaging.yml) as the complete reference: it installs and verifies the locked GStreamer SDK (AEC and OpenSSL-backed SRTP), QCA3, plugins, media, QtKeychain, translations, appimagetool and type-2 runtime. After preparing the same dependencies and tools locally, the main commands are:

```sh
cmake -S . -B build-appimage -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr \
  -DCMAKE_INSTALL_LIBDIR=lib/x86_64-linux-gnu \
  -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
  -DUSE_QT6=ON -DIRIS_BUNDLED_QCA=OFF -DIRIS_SYSTEM_QCA=3 \
  -DBUILD_PLUGINS=ALL -DBUILD_PSIMEDIA=ON -DBUILD_TESTING=OFF \
  -DUSE_CPACK=ON \
  -DPSI_APPIMAGE_GSTREAMER_SDK="$GSTREAMER_EXTRA_SDK" \
  -DPSIMEDIA_SRTP_INCLUDE_DIR="$GSTREAMER_EXTRA_SDK/srtp/include" \
  -DPSIMEDIA_SRTP_LIBRARY="$GSTREAMER_EXTRA_SDK/srtp/lib/libsrtp2.so" \
  -DCPACK_APPIMAGE_TOOL_EXECUTABLE="$APPIMAGETOOL" \
  -DCPACK_APPIMAGE_RUNTIME_FILE="$APPIMAGE_RUNTIME"
cmake --build build-appimage --parallel
ARCH=x86_64 cpack --config build-appimage/CPackConfig.cmake -G AppImage
```

CMake 4.2+ and patchelf are required for the CPack AppImage generator. The environment variables above must point to the already prepared tools and SDK, not arbitrary system GStreamer libraries. An image built on another distribution is not necessarily binary-compatible with the official Ubuntu 24.04 profile. Test the extracted AppRun and media runtime as the CI does.

### macOS (Apple Silicon or Intel)

Install Xcode command-line tools and the build dependencies:

```sh
xcode-select --install
brew install cmake ninja ccache pkgconf openssl@3 aqtinstall
bash admin/psibuild-macos.sh
```

The script uses the Qt version from dependencies.lock.json, installs it with
aqt if needed, builds Psi with bundled Iris and creates a DMG in build/dist
using CPack DragNDrop. Set QT_ROOT_DIR to an existing compatible Qt6 installation
or PSI_BUILD_ONLY=true for a compile-only run. Set PSI_RELEASE_VERSION to
override the public version; additional arguments are passed to CMake.
Use native architecture dependencies (arm64 or x86_64), not a mixed Homebrew
installation.

The [macOS packaging workflow](.github/workflows/macos-packaging.yml) uses the
same script, mounts the DMG, checks its architecture, code signature and
runtime dependencies, and launches the packaged application with --version.
It supports manual builds for either architecture and reusable workflow calls.
The packaging workflow builds official Plugins from the same all-in-one source archive as AppImage, with one shared locked QCA3 SDK. PsiMedia and its GStreamer runtime are not yet included. The app is ad-hoc signed; Developer ID and notarization are not required for Psi 1.6. Gatekeeper may require manual approval on first launch of the downloaded app.

### Windows

Use the Developer PowerShell for Visual Studio 2022, Qt 6 MSVC x64, Ninja, the locked Windows dependency SDK and Python. The [MSVC profile](.github/workflows/windows-msvc-qt6-profile.yml) installs the exact toolchain, downloads the SDK and sets the required Windows 10 compile baseline. The supported all-in-one binary package is produced by the [Windows packaging workflow](.github/workflows/windows-msvc-qt6-packaging.yml), not by a plain CMake install. To compile the application alone with an unpacked compatible SDK:

```powershell
cmake -S . -B build-win -G Ninja -DCMAKE_BUILD_TYPE=Release -DUSE_QT6=ON "-DCMAKE_PREFIX_PATH=$env:QT_ROOT_DIR;$pwd/sdk" "-DSDK_PATH=$pwd/sdk" -DBUNDLED_IRIS=ON -DIRIS_BUNDLED_QCA=OFF -DIRIS_BUNDLED_USRSCTP=ON -DIRIS_BUNDLED_OMEMO_C=ON -DBUILD_PLUGINS=NONE -DBUILD_PSIMEDIA=OFF -DBUILD_TESTING=OFF
cmake --build build-win --parallel
```

For local packaging use packaging/windows/build_profile_msvc.ps1 with the prepared SDK, pinned translations and staged released extensions as in the workflow. The Windows 7/Qt5 MSYS2 compatibility compile is separate; see [.github/workflows/windows-msys2-qt5.yml](.github/workflows/windows-msys2-qt5.yml). It is not the modern release package. MXE remains an optional cross-compilation configuration.

## CMake option reference

Boolean values are ON/OFF unless noted. Platform-specific options are available only on their platform. The tables cover Psi's top-level options and the most relevant dependency/package inputs; each bundled project also exposes its own CMake cache. Run cmake -LAH -N build to inspect the configured cache, including the actual defaults on the chosen platform.

### Application and optional extensions

| Option | Default | Purpose |
| --- | --- | --- |
| PSI_PLUS | OFF | Build the Psi+ variant. |
| PRODUCTION | OFF | Use the release-style application version instead of development metadata. |
| PSI_VERSION | generated `.version`, expanded `.archive-version`, then Git | Explicit manual override of the public version. Untagged development fallback: `1.5.99`. |
| BUILD_PLUGINS | AUTO | NONE, ALL, a semicolon-separated plugin allowlist, or a list of names prefixed by minus for exclusions. AUTO preserves the legacy ENABLE_PLUGINS behavior. |
| ENABLE_PLUGINS | OFF | Compatibility switch selecting ALL when BUILD_PLUGINS=AUTO; not a runtime plugin-loader switch. |
| BUILD_PSIMEDIA | OFF | Build PsiMedia independently of the other plugins. |
| PSI_FETCH_MISSING_SOURCES | ON | Fetch missing requested Plugins/PsiMedia sources into the build tree. |
| ONLY_PLUGINS | OFF | Build selected plugins without the Psi executable (AUTO selects ALL). |
| BUILD_DEV_PLUGINS | OFF | Include the Plugins repository's development directory, when supplied. |
| PLUGINS_ROOT_DIR | Psi plugins directory | Plugin API root for source builds. |
| PLUGINS_PATH | platform-specific | Plugin installation suffix; match the application's lookup paths. |
| PLUGINS_NO_DEBUG | OFF | Disable plugin debug output via PLUGINS_NO_DEBUG. |
| INSTALL_PLUGINS_SDK | OFF | Install plugin API headers and build metadata for separately built plugins. |
| ENABLE_AVCALL | ON | Native secure audio/video calls; actual calls also require the media provider. |
| ENABLE_OMEMO | ON | Native OMEMO via Iris. |
| ENABLE_PQOMEMO | ON | Use experimental PQ-OMEMO when available. Set OFF to disable it. Bundled Iris detects PQOmemo (AGPLv3, `libpqomemo-dev`) and OpenSSL 3 Crypto at configure time. A system Iris must already provide PQ-OMEMO. |
| PSI_REQUIRE_PQOMEMO | OFF | Fail configuration if PQ-OMEMO cannot be enabled. Used by CI and release builds. |
| USE_PSI | variant-dependent | Select Psi versus Psi+ when compiling PsiMedia. |
| BUILD_DEMO | OFF (integrated) | Build PsiMedia demo. |
| PSIMEDIA_ENABLE_SRTP | ON | Enable direct SRTP packet protection in PsiMedia. |

Plugin names come from the selected [Plugins repository](https://github.com/psi-im/plugins) generic/unix/dev CMake lists. Do not mix allowlists and exclusions. BUILD_PSIMEDIA is independent, so do not put psimedia into BUILD_PLUGINS. Use the historical layout: plugin sources under plugins/ (alongside the API) and PsiMedia under plugins/generic/psimedia. The transitional external/ layout is still accepted for existing archives. Explicit plugin exclusion lists can exclude psimedia as in earlier Psi builds.

### Dependencies and Qt

| Option | Default | Purpose |
| --- | --- | --- |
| USE_QT6 | ON | Select Qt6; OFF selects Qt5 where supported. |
| QT_DEFAULT_MAJOR_VERSION | 6 | Derived from USE_QT6 by Psi; do not set conflicting values. |
| BUNDLED_IRIS | ON | Build checked-out Iris; OFF uses a compatible installed Iris on Linux. |
| BUNDLED_IRIS_ALL | OFF | Enable bundled Iris/QCA/UsrSCTP/OMEMO dependencies. |
| IRIS_BUNDLED_QCA | platform-dependent | Build bundled QCA instead of using a system library. |
| IRIS_SYSTEM_QCA | Iris default | Select compatible system QCA ABI, use 3 for current official builds. |
| IRIS_BUNDLED_USRSCTP | platform-dependent | Build bundled SCTP dependency. |
| IRIS_ENABLE_JINGLE_SCTP | ON | SCTP/ICE data channels. |
| IRIS_ENABLE_JDNS | ON | JDNS remote DNS/SRV and link-local discovery. |
| IRIS_BUNDLED_OMEMO_C | platform-dependent | Build bundled libomemo-c/protobuf-c. |
| IRIS_ENABLE_OMEMO | follows ENABLE_OMEMO | Set via the top-level option. |
| USE_KEYCHAIN | ON | Enable QtKeychain credential storage. |
| BUNDLED_KEYCHAIN | OFF | Build QtKeychain via ExternalProject. |
| USE_HUNSPELL | ON | Hunspell spellchecker. |
| USE_ENCHANT | OFF | Enchant spellchecker. |
| USE_ASPELL | OFF | Aspell spellchecker. |

Select at most one spellchecker. macOS/MXE normally bundle QCA; macOS/MSVC/MXE normally bundle UsrSCTP and libomemo-c. BUNDLED_IRIS_ALL overrides those choices. Qt, OpenSSL and system library search locations are selected through CMAKE_PREFIX_PATH, package-specific *_DIR and *_ROOT inputs, and the toolchain. On Windows SDK_PATH selects the SDK layout; QCA_DIR, Qca3-qt6_DIR, HUNSPELL_ROOT, ZLIB_DIR, MINIZIP_ROOT, OPENSSL_ROOT_DIR and GST_SDK/GST_SDK_PATH may be used as appropriate.

### Installation, packaging and development

| Option | Default | Purpose |
| --- | --- | --- |
| CMAKE_BUILD_TYPE | Release | Debug, Release, RelWithDebInfo or MinSizeRel for single-config generators. |
| CMAKE_INSTALL_PREFIX | CMake default | Install prefix; configure it before compiling. |
| CMAKE_INSTALL_LIBDIR / LIB_SUFFIX | platform-dependent | Library layout; match package and application paths. |
| PSI_DATADIR / PSI_LIBDIR | platform-dependent | Application runtime data and plugin/library lookup paths. |
| TRANSLATIONS_DIR | translations/ or archive directory | Source directory containing Psi TS files. |
| ONLY_BINARY | OFF | Build/install only the executable; incompatible with INSTALL_EXTRA_FILES=ON. |
| INSTALL_EXTRA_FILES | ON | Runtime data, sounds, icons, certificates, translations and documentation. |
| USE_CPACK | OFF | Enable platform package generators. |
| ENABLE_PORTABLE | OFF | Windows portable executable/profile. |
| USE_MXE | auto-detected | Windows cross-compilation using MXE. |
| DEV_MODE | OFF | Developer runtime layout and Windows prepare-bin-libs target. |
| USE_CCACHE | ON | Use ccache if found. |
| BUILD_TESTING | ON (CTest) | Compile Psi tests. |
| ENABLE_ASAN | OFF | AddressSanitizer in Unix Debug builds. |
| USE_CRASH | OFF | Built-in SIGSEGV handling. |
| ENABLE_AVATAR_CACHE_BENCHMARK | OFF | Compile opt-in AvatarCache microbenchmark. |
| PSI_ENABLE_SERVERLESS_UI_TEST | OFF | Linux real serverless UI regression. |
| PLUGIN_INSTALL_PATH_DEBUG | OFF | Debug-build plugin path diagnostic. |
| CHATVIEW_CORRECTION_DEBUG | OFF | Debug-build chat correction diagnostic. |
| NO_DEBUG_OPTIMIZATION | OFF | Disable Windows debug optimization. |
| USE_TASKBARNOTIFIER | ON | Taskbar notification/count integration. |
| USE_DBUS | ON | Linux D-Bus integration. |
| USE_X11 | ON | X11 features on Linux-like systems. |
| USE_XSS | ON | XScreenSaver support. |
| LIMIT_X11_USAGE | OFF | Disable unsafe X11 features, including XSS. |
| USE_SPARKLE | OFF | macOS Sparkle integration. |
| USE_GROWL | OFF | macOS Growl integration. |
| USE_MAC_DOC | OFF | macOS dock integration option. |

For a developer build, cmake --build build --target prepare-bin prepares the runtime data; use DEV_MODE for a suitable local plugin layout. Run ctest --test-dir build --output-on-failure for configured tests. Build/installation is distinct from packaging: a running executable is not proof that an installer or relocatable image contains every required runtime library.

## Further references

- [Source installation](INSTALL.md)
- [Dependency lock and release profiles](docs/dependency-lock.md)
- [AppImage packaging details](docs/appimage-release.md)
- [Developer CMake structure](Readme-dev-cmake.txt)
- [Iris build options](https://github.com/psi-im/iris)
- [QCA3](https://psi-im.github.io/qca/)
