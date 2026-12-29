# Windows packaging

Releases ship a ZIP and an NSIS installer for each target. The Psi+ nightly
publishes `psi-plus-win7-x86-setup.exe` and `psi-plus-win7-x64-setup.exe`
alongside the modern x64 installer.

* Windows 10/11 uses MSVC and Qt 6. Only this profile consumes the signed
  Windows update manifests.
* Windows 7 SP1 and 8.x use the MinGW Qt 5.15 profile (`legacy-win7`).
  The SDK builds the QCA revision pinned by Iris with OpenSSL and Windows
  SSPI. WinCrypto is forbidden. The installer uses CI Toolkit's MSYS2 NSIS
  compiler. Packaging builds all official plugins and PsiMedia from the
  locked sources with the same MinGW compiler and Qt 5 as the application.
  The Win7 GStreamer SDK comes from PsiMedia's verified installer. Set
  `GSTREAMER_1_0_ROOT_MSVC_X86_64` to the extracted SDK for local packaging.
  For 32-bit builds use MINGW32 and `GSTREAMER_1_0_ROOT_MSVC_X86`.
  The standalone `windows-win7-x86.yml` workflow uses a separate SDK.
  If missing, it builds the SDK from locked sources. Only a successful
  master push appends it to the existing SDK release. The build restores
  Qt 5.15.16 and GCC 15.2 from signed i686 archives and uses Iris's bundled
  libomemo-c and protobuf-c. ICU 76 requires the GCC 15 TLS exports, so
  update the compiler, runtime, CMake, ccache and OpenAL together.
  The crash reporter and symbol maps are available only on x64.
  CI verifies both archives and tests the GStreamer elements in isolation.

Jump Lists do not require a modern-only build: Psi currently uses the Windows 7
shell interfaces (`ITaskbarList3`, `ICustomDestinationList`, `IShellLink`). New
Windows-specific features can nevertheless target the modern profile without
forcing the whole project to remain on the Windows 7 SDK/API baseline forever.

For each profile one canonical staging tree feeds both deliverables:

* `psi-<version>-<profile>-<arch>.zip` — portable archive;
* `psi-<version>-<profile>-<arch>-setup.exe` — NSIS installer.

The staging tree is first populated with `cmake --install`, then completed by
`windeployqt`. `prepare_package.py` copies the QCA3/Qt5Keychain SDK runtimes and
walks every PE file recursively with MinGW `objdump` to copy all non-system DLL
dependencies from the SDK or the active MinGW prefix. New plugin DLLs and
configuration-specific dependencies therefore join the same dependency closure
without a hand-maintained runtime DLL list.

Every PE payload is checked against the target architecture. The legacy profile additionally rejects
a conservative list of DLL/API-set imports known to require a post-Windows-7
system. This is a useful guardrail, not a replacement for a real Windows 7 SP1
smoke test; imports of newer functions from DLLs that already existed on Windows
7 need deeper API analysis or an actual legacy test VM.

`generate_nsis_manifest.py` generates uninstall commands from the exact final
staging tree. The installer removes only packaged files and then removes empty
directories, so user-created data inside the install directory is not deleted
recursively.

## Visual C++ Redistributable

The MSYS2 build normally has no MSVC runtime dependency, so a VC
Redistributable is not bundled unconditionally. The PE scan records imports of
`vcruntime*.dll`, `msvcp*.dll`, and `concrt*.dll`. Only when such an import is
present does `build_profile.sh` download a Microsoft-hosted redistributable over
TLS and embed it in NSIS:

* modern: Microsoft's current `https://aka.ms/vc14/vc_redist.x64.exe` permalink;
* legacy Win7: the Visual Studio 2022 `https://aka.ms/vs/17/release/vc_redist.x64.exe` or its `x86` counterpart
  line instead of the Visual Studio 2026 runtime, whose current system
  requirements no longer include Windows 7.

No checksum is pinned for these Microsoft redirect URLs; their purpose is to
track Microsoft's serviced redistributable for the selected runtime line.

## Windows x64 crash diagnostics

For unhandled exceptions after startup, Psi attempts to save up to 64 frames
of the faulting thread in `%TEMP%\psi-crash-<pid>-<tick>.txt`. The file contains
an exception code, build metadata and module offsets. No memory dump is taken.
`PsiCrashReporter.exe` opens the trace in a separate process. Use **Copy stack
trace** to share it manually.

The reporter checks the last cached symbol map first. On a cache miss it
requests the matching `psi-symbols-<sha256>.sym` from the version tag or
`updates-nightly` on GitHub over HTTPS. GitHub can see the IP and requested
build. No report is uploaded. The SHA-256 must match the descriptor copied
from `psi-crash.id` into the report. Unresolved frames retain their offsets.
For CI builds without public assets use **Open symbol map** with the file
from the same packaging job.

* Set `PSI_CRASH_OFFLINE=1` to disable the automatic download.
* Set `PSI_CRASH_TRACE=raw` to save only the local file.
* Set `PSI_CRASH_TRACE=0` to disable the handler.

Reopen a saved report with `PsiCrashReporter.exe <report.txt>` or run the
following from the source root (Python 3.9 or later).

```sh
python packaging/windows/crash_symbols.py decode report.txt --map matching.sym
```

Omitting `--map` requests the matching map from GitHub. The companion
`psi-symbols-<sha256>.zip` contains the MSVC PDB or MinGW separate debug files
for use with a debugger. Keep the matching executable and descriptor together.
Maps cover Psi and any Win7 plugins built with line information. Prebuilt
dependencies may have no symbols. Optimization and inlining can affect lines.
Older builds without a descriptor cannot be decoded automatically.
