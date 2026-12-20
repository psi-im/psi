# Frozen Windows Qt5 toolchain

The Windows 7 compatibility profile uses the deprecated MSYS2 MINGW64
(MSVCRT, x86_64) environment. The modern MSVC/Qt6 build is independent.
This image captures the complete installed MSYS2 tree, including the compiler,
Qt 5.15.19 with KDE patches, archived dependency packages, transitive DLLs,
CMake, Ninja, NSIS, Python, ccache and the locked third-party QtKeychain.

It deliberately contains **no QCA, JDNS, Iris, Psi, PsiMedia or Psi plugins**.
Build those from their own source or select their exact SDK through their
existing dependency locks. Updating one of our projects does not require a
toolchain image refresh.

The workflow builds on Windows Server 2022 using Windows Docker explicitly;
the existing MSYS2 package binaries and host tools are Windows executables,
not a Linux cross-compilation sysroot. This avoids rebuilding Qt or changing
the compiler ABI. The Server Core version describes the build host, not the
minimum OS supported by the resulting PE files.

## Publish and consume

The workflow validates the prospective image on relevant pull requests, and
publishes only a successful master build (or manual run on master).
Each publication uses a unique run/attempt tag, never a mutable latest
tag. The bootstrap inputs and all installed package versions are recorded
in the manifest. A smoke test runs CMake, Ninja, Qt's host generators and a
linked Qt/QtKeychain/OpenSSL executable without network access. A separate
disposable container builds the current locked QCA from source; that build
is never committed to the environment image.

After publication, take the exact `ghcr.io/psi-im/psi-legacy-mingw64@sha256:...`
reference from the workflow summary/artifact and pin it in the consumers'
locks. Example (use the actual published digest):

```powershell
docker pull $ImageRef
docker run --rm --isolation=process --network none $ImageRef
docker run --rm --isolation=process --mount "type=bind,source=$pwd,target=C:\work" $ImageRef C:\msys64\usr\bin\bash.exe -lc 'cmake -S . -B build -G Ninja -DQT_DEFAULT_MAJOR_VERSION=5 && cmake --build build'
```

Never run pacman updates in a consumer. Docker's immutable layers keep the
installed package tree even after the rolling MSYS2 archive removes
packages. Preserve old image digests for active locks. For a deliberate
refresh, run the publishing workflow, inspect the complete manifest and test
the new image before moving any locks. The recipe is not a promise that
the same old packages can be downloaded again after upstream deletion.

The published immutable image reference is pinned in dependencies.lock.json.
The frozen container consumer workflow builds Psi and runs the existing avcall
regressions with networking disabled. It uses the exact locked dependency SDK;
the existing native CI remains the release gate until container compatibility
has been verified. The host prefetches the JDNS source at the exact commit in
Iris's lock; the container verifies that revision before building it offline. Grant
the other psi-im repositories read access to the GHCR package, or make it
public if desired; do not pass personal tokens into builds.

A Server Core smoke test is not proof of Windows 7 runtime compatibility.
Keep the existing native PE dependency audit and real Windows 7 acceptance
test. GUI tests that require an interactive desktop should run on the native
Windows runner rather than assume one exists in a Windows container.
