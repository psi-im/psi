# Linux AppImage releases

The AppImage workflow builds the current Qt6 application and the locked
dependencies on Ubuntu 22.04 x86_64 (glibc 2.35) using the existing CPack AppImage generator
(CMake 4.2 or newer). It uses a fixed CMake, appimagetool and type-2 runtime
version, checks the extracted image and runs the packaged application with
an isolated profile. The final artifact is also extracted and started on an
independent, clean Ubuntu 22.04 container without installed Qt, QCA, Psi or
GStreamer. The clean-container smoke test requires the packaged process to
create a visible X11 window and remain alive, then reaps it under a hard
outer timeout; it intentionally does not test graceful application shutdown.
The audit scans the ELF version requirements of every executable
and shared library in the image, rejects any GLIBC version above 2.35 (or
unknown GLIBC ABI requirement), and records the highest required version in
build-info. The release workflow requires both checks to pass.

The build and smoke tests live in `appimage-packaging.yml` (reusable workflow).
Call it with `release_version` and an exact `source_sha`; it does not need a
published release or an existing tag and cannot publish assets. The optional
`tag_sha` records the original tag commit when rebuilding an existing release;
for initial publication it defaults to the source commit. The wrapper
`appimage.yml` retains source selection, existing-release validation and the
explicit publication policy. Both paths produce the same verified
`psi-linux-x86_64-appimage` Actions artifact.

For an existing approved release, create `release-appimage/<tag>` at the
reviewed current master SHA, for example `release-appimage/1.6_b2`.
The branch creation event starts packaging and, after smoke checks, attaches
the AppImage, its checksum and source provenance to the existing release.
Manual dispatch supports a build-only run or explicit publication. Pull
requests build the image but never publish.
PR builds select the nearest reachable supported application release tag.
The root `.archive-version` template is expanded automatically by `git archive`
(including GitHub source downloads). The all-in-one archive stamps the selected
version into that same file. CMake reads it without a Git
checkout or a separate PSI_VERSION override. The actual PR merge commit is
recorded in build-info; this does not publish or change the release tag.

For 1.6_b2 only, the source is pinned to the reviewed packaging-only
revision `081cc6cc702f0a456e6df0b05699501bf41cfd83` containing the
OpenSSL-backed SRTP SDK fix. The workflow verifies the original tag,
rejects changes outside a narrow packaging/CI/documentation allowlist,
checks that the dependency lock differs only by the Linux SDK entry,
and verifies that the pinned source is an ancestor of current master.
Later application changes therefore do not enter a beta rebuild.
Later releases build the exact tagged application and dependency sources. The
current AppImage deployment CMake module is copied into the extracted source
archive to allow packaging-only corrections without modifying the release tag.
The build-info records the packaging commit separately. Never move a release tag.

For rebuilds and updates use the existing workflow's manual dispatch on master.
No new release branch is required. The inputs are `tag`, `publish` and
`replace` (both booleans default to false). For example:

```sh
gh workflow run appimage.yml --ref master -f tag=1.6_b2 -f publish=true -f replace=true
```

With publish=false the workflow only builds and tests. With publish=true
and replace=false it adds missing assets and refuses different existing bytes.
Only explicit manual dispatch with publish=true and replace=true can replace
existing Linux assets. The three names are fixed by the selected version,
the checksum is uploaded last, and the final digests and all other release
assets (including Windows SHA256SUMS.txt) are verified. Initial release
branch creation never permits replacement.
GitHub asset replacement is not atomic; if publication fails, rerun only
the failed publish job using the already verified artifact.
Check the workflow and all published asset names before reporting completion.

## Qt and media build baseline

Ubuntu 22.04's distro Qt 6.2 is below Psi's supported minimum; install the
locked Qt release with the Qt installer action instead. The Qt SDK itself
must pass the glibc audit on the build host before compiling Psi. Build the
pinned Iris submodule, QCA, QtKeychain, OMEMO and SCTP dependencies locally;
do not reuse Ubuntu 24.04 binaries.

Use Ubuntu 22.04's GStreamer runtime and its native WebRTC DSP plugin,
including the separate video conversion and scaling plugins in GStreamer
1.20. The newer Noble AEC SDK must not be copied into a Jammy image. The
existing AEC pipeline, audio/video RTP round trips, and PipeWire context
tests remain required. Audio echo cancellation quality may differ from the
previous WebRTC Audio Processing 1.3 build.

## Secure RTP runtime

Rebuild the exact OpenSSL-backed libSRTP source from the existing SDK's
corresponding-source archive locked in `dependencies.lock.json`. Verify the
archive SHA-256, build and run the upstream SRTP tests on Jammy, and stage
the private runtime and headers. The binary SDK built for Noble is not used.
The AppImage contains the corresponding libSRTP source archive, including its
license. Pass the staged files to PsiMedia via SRTP_ROOT and the existing
CMake cache variables, and explicitly deploy the private SONAME. The runtime
test verifies that the media plugin resolves this library in the image, that
it uses the bundled libcrypto.so.3 rather than NSS, and that SRTP context
creation succeeds through AppRun. Distro builds continue to use their normal
libSRTP.

## PipeWire client runtime

The AppRun wrapper points SPA_PLUGIN_DIR, PIPEWIRE_MODULE_DIR and
PIPEWIRE_CONFIG_DIR at the bundled client runtime, including the matching
client.conf. It does not launch a server or change host socket discovery.
The extracted image test initializes a real PipeWire thread loop and context
and invokes the GStreamer device provider through AppRun, with deliberately
invalid inherited lookup paths and an isolated runtime directory without a
server. This catches initialization crashes that gst-inspect alone misses.

## Relocatable crypto and Wayland

The released distro QCA package has a compiled-in absolute provider path.
For AppImage only, build the same locked QCA source with
`USE_RELATIVE_PATHS=ON` and the OpenSSL and Cyrus SASL providers in a private
prefix. CPack deploys that library and its providers together, with the
providers under the bundled Qt plugin directory. AppRun replaces inherited
Qt and QCA plugin lookup environment variables. The extracted-image smoke
test exercises the real QCA provider discovery through AppRun with deliberately
injected host paths. It requires the bundled providers and rejects paths outside the image.
Normal distro packages continue to use fixed-prefix QCA.
Wayland client graphics integration modules are included and the EGL module
is required by the extracted-image check. A real compositor/hardware rendering
test still requires a suitable Wayland session.
