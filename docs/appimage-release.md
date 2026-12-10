# Linux AppImage releases

The AppImage workflow builds the current Qt6 application and the locked
dependencies on Ubuntu 24.04 x86_64 using the existing CPack AppImage generator
(CMake 4.2 or newer). It uses a fixed CMake, appimagetool and type-2 runtime
version, checks the extracted image and runs the packaged application with
an isolated profile.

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
Later releases build the exact tagged source. Never move a release tag.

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

## GStreamer echo cancellation

The Ubuntu 24.04 AppImage uses the independent PsiMedia GStreamer extra SDK
locked in `dependencies.lock.json`. Both binary and corresponding-source archives
are verified by pinned SHA-256 before extraction. No SDK files are installed on
the host. Set `PSI_APPIMAGE_GSTREAMER_SDK` to the staged directory when configuring
CPack. The SDK's plugin, private libraries, source archive, licensing and
provenance are installed into the AppImage; its tag and runtime archive digest
are recorded in build-info. The extracted image must resolve the private
libraries from its own library directory and pass the AEC pipeline test.

## Secure RTP runtime

The same locked SDK supplies an OpenSSL-backed libSRTP and its development
headers. AppImage builds explicitly select those files through SRTP_ROOT
and the existing PsiMedia CMake cache variables. The runtime dependency
scanner collects the shared library alongside the media plugin. The
extracted-image test verifies that the plugin resolves the SDK SONAME
inside the image, that libSRTP uses the bundled shared libcrypto.so.3
rather than NSS, and that actual SRTP context creation succeeds through
AppRun. The source archive includes libSRTP and its license. Distro builds
continue to use their normal libSRTP.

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
test exercises the real QCA provider discovery through AppRun while the
runner's fixed-prefix QCA is still installed, with deliberately injected host
paths. It requires the bundled providers and rejects paths outside the image.
Normal distro packages continue to use fixed-prefix QCA.
Wayland client graphics integration modules are included and the EGL module
is required by the extracted-image check. A real compositor/hardware rendering
test still requires a suitable Wayland session.
