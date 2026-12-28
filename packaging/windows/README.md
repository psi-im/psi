# Windows packaging

Both Windows packages are x64. Releases ship a ZIP and an NSIS installer
per profile. The Psi+ nightly publishes a separate
`psi-plus-win7-x64-setup.exe` alongside the modern installer.

* Windows 10/11 uses MSVC and Qt 6. Only this profile consumes the signed
  Windows update manifests.
* Windows 7 SP1 and 8.x use the MinGW Qt 5.15 profile (`legacy-win7`).
  The SDK builds the QCA revision pinned by Iris with OpenSSL and Windows
  SSPI. WinCrypto is forbidden. The installer uses CI Toolkit's MSYS2 NSIS
  compiler. Packaging builds all official plugins and PsiMedia from the
  locked sources with the same MinGW compiler and Qt 5 as the application.
  The Win7 GStreamer SDK comes from PsiMedia's verified installer. Set
  `GSTREAMER_1_0_ROOT_MSVC_X86_64` to the extracted SDK for local packaging.
  CI verifies both archives and tests the GStreamer elements in isolation.

Jump Lists do not require a modern-only build: Psi currently uses the Windows 7
shell interfaces (`ITaskbarList3`, `ICustomDestinationList`, `IShellLink`). New
Windows-specific features can nevertheless target the modern profile without
forcing the whole project to remain on the Windows 7 SDK/API baseline forever.

For each profile one canonical staging tree feeds both deliverables:

* `psi-<version>-<profile>-x64.zip` — portable archive;
* `psi-<version>-<profile>-x64-setup.exe` — NSIS installer.

The staging tree is first populated with `cmake --install`, then completed by
`windeployqt`. `prepare_package.py` copies the QCA3/Qt5Keychain SDK runtimes and
walks every PE file recursively with MinGW `objdump` to copy all non-system DLL
dependencies from the SDK or MSYS2 MINGW64. New plugin DLLs and
configuration-specific dependencies therefore join the same dependency closure
without a hand-maintained runtime DLL list.

Every PE payload is required to be x64. The legacy profile additionally rejects
a conservative list of DLL/API-set imports known to require a post-Windows-7
system. This is a useful guardrail, not a replacement for a real Windows 7 SP1
smoke test; imports of newer functions from DLLs that already existed on Windows
7 need deeper API analysis or an actual legacy test VM.

`generate_nsis_manifest.py` generates uninstall commands from the exact final
staging tree. The installer removes only packaged files and then removes empty
directories, so user-created data inside the install directory is not deleted
recursively.

## Visual C++ Redistributable

The current MSYS2 MINGW64 build normally has no MSVC runtime dependency, so a VC
Redistributable is not bundled unconditionally. The PE scan records imports of
`vcruntime*.dll`, `msvcp*.dll`, and `concrt*.dll`. Only when such an import is
present does `build_profile.sh` download a Microsoft-hosted redistributable over
TLS and embed it in NSIS:

* modern: Microsoft's current `https://aka.ms/vc14/vc_redist.x64.exe` permalink;
* legacy Win7: the Visual Studio 2022 `https://aka.ms/vs/17/release/vc_redist.x64.exe`
  line instead of the Visual Studio 2026 runtime, whose current system
  requirements no longer include Windows 7.

No checksum is pinned for these Microsoft redirect URLs; their purpose is to
track Microsoft's serviced redistributable for the selected runtime line.
