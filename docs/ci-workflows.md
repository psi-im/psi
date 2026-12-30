# CI workflow inventory

Ordinary CI is the release gate, not the live integration or packaging
suite. Keep manual dispatch independent from automatic concurrency groups.
A superseded automatic run may be cancelled for the same PR or branch.

## Ordinary release-gating CI

Run on pull requests, every push to master (even documentation-only changes),
and manual dispatch:

- `ubuntu.yml`, `fedora.yml`: Linux Qt6 BASIC.
- `macos-intel.yml`: macOS Intel (x86_64) Qt6 BASIC using osxcross on `ubuntu-24.04`.
- `windows-msvc-qt6.yml`: Windows 10/11 Qt6.
- `check-mingw32-archives.yml` tests the restored x86 toolchain on changes to its action, consumers or check. The SDK and application share the installed MSYS2 cache keyed by architecture and image digest. Update both GHCR digests in the local legacy-qt5 action after the CI Toolkit image workflow publishes them. Keep its action revision in sync with windows-legacy-image.yml.
- `windows-msys2-qt5.yml` checks Windows 7/8 Qt5 compatibility on x64 for pull requests and master. Automatic runs compile, test and verify deployment even when the dependency lock or packaging files change. A missing x64 SDK on a PR is tested from a read-only artifact. Master validates a missing x86 SDK the same way before uploading it. Only manual dispatch requests installers in this workflow.
- `windows-win7-x86.yml` builds 32-bit packages for releases, nightlies and manual runs regardless of SDK availability. Only master CI can append a verified SDK to the locked SDK release.
- `dependency-lock.yml`: lightweight lock and CI contract checks (PRs to
  master). No additional AI-branch push run. The release gate requires a
  successful result for the exact master commit, so a master path filter
  is not appropriate.

## Targeted regression and integration CI

| Workflow | Automatic trigger | Manual |
| --- | --- | --- |
| `encryption-prosody.yml` | PR: encryption controller, GnuPG implementation or relevant test infrastructure | All or individual suite |
| `mam-native-widgets.yml` | PR and master: native widgets/history and listed tests | Yes |
| `wayland-idle.yml` | PR: idle monitoring and its integration tests on nested KWin, Sway and Mutter | Yes |
| `overlay-widget-qt5.yml` | PR: overlay, tabs, SQLite/history regression paths | Yes |
| `avatar-vcard-foundation.yml` | PR: avatar/vCard implementation and tests | Yes |
| `avatar-cache-benchmark-qt5.yml` | PR: avatar/cache/discovery and benchmark paths | Yes |
| `screen-sharing.yml` | PR and master: screen picker and capture paths | Yes |
| `windows-legacy-container.yml` | None | Yes |
| `mam-native-integration.yml` | None | Yes |
| `mam-prosody-runtime.yml` | None | Yes |
| `psimedia-integration.yml` | None | Yes |
| `ai-jmi-prosody.yml` | None | Yes |

OTR, OMEMO and OpenPGP share one real Psi/Qt6/bundled-QCA build and
GUI probe. Automatic PR runs execute all three suites, each scenario
against a fresh Prosody server and independent profile/key state.
The build also runs the RTT widget and consent persistence checks.
Changes to `src/psiencryptioncontroller.*`, the RTT controller or its tests, the GnuPG implementation,
or relevant test infrastructure trigger the workflow. General account
and chat changes, unrelated serverless tests, Iris and dependency lock
updates do not automatically trigger it. Run the relevant suite manually
for suspected regressions, including Iris/QCA updates. Manual dispatch
can select all, otr, omemo or openpgp; it builds only the selected
extra plugin/peer targets. Plugins use the exact source commit from the dependency
lock unless a manual revision override is supplied.

## Packaging and release

The unified release builds both Win7 packages before tag creation. The validated
release version reaches CMake as `-DPSI_VERSION` through `RELEASE_VERSION`.
The publication job checks the version, revision and architecture in both ZIPs
and publishes the same ZIP and NSIS files without rebuilding. Nightlies keep
their separate Psi+ versioning.

| Workflow | Entry points |
| --- | --- |
| `psi-release.yml` | Release branch creation or manual dispatch; targeted PR smoke packaging for macOS packaging/profile or startup changes |
| `appimage.yml` | Supplemental release-appimage branch creation, targeted packaging PRs, manual dispatch |
| `ppa-libs-source.yml` | PPA helper PRs or manual dispatch; unsigned dependency source uploads only |
| `ppa-psi-plus.yml` | Daily Psi+ snapshots from master, manual dispatch and build-only packaging PRs. Only scheduled and explicitly published master builds can sign sources. |
| `ppa-psi-source.yml` | Targeted PPA PR build/install tests, explicit dispatch, or successful unified release branch completion; protected signing only on master |
| `source-packaging.yml` | Source packaging/lock PRs, dispatch or release call |
| `macos-packaging.yml` | Dispatch or reusable release call |
| `windows-msvc-qt6-packaging.yml` | Windows packaging/profile PRs (build-only), dispatch or reusable release call; artifact `psi-windows-msvc-qt612-x64` |
| `windows-nightly.yml` | Scheduled checks and manual dispatch on master. Publish a separate Win7 NSIS installer and signed modern Psi+ updates for new revisions at most once per 24 hours after packaging and smoke tests. |
| `appimage-packaging.yml` | Reusable call only |
| `macos-profile.yml`, `windows-msvc-qt6-profile.yml`, `windows-msys2-qt5-profile.yml` | Reusable calls only |
| `windows-sdk-preflight.yml` | Read-only reusable preflight shared by the two Windows CI workflows; PRs require the locked SDK asset to exist |
| `windows-sdk-msvc-qt6.yml`, `windows-sdk-msys2-qt5.yml` | Manual SDK rebuild or reusable call from master/manual CI when SDK is missing; only the separate publish job has write permissions. The read-only `windows-sdk-msys2-qt5-build.yml` also serves PRs |
| `psi-1.6-beta1-release.yml`, `psi-1.6-beta2-release.yml` | Historical beta release branches and dispatch; retained for historical release entry points |

GitHub's create event cannot be filtered by branch in the event declaration;
release workflows use job conditions to skip unrelated branch/tag creation.
Do not remove release checks or change asset publishing as a CI optimization.
Ubuntu and Fedora BASIC and AppImage use the same Linux Qt6 configure/build
script. The workflows select their own locked dependencies, source directory,
CMake profile flags and tests; the AppImage caller retains the all-in-one source
archive, relocatable dependencies, CPack and runtime smoke checks. Changes to the
shared build script trigger AppImage PR packaging as well as ordinary CI.
Ordinary macOS CI uses Intel only; the release matrix still builds and verifies
separate arm64 and x86_64 DMGs on Ubuntu using the shared ci-toolkit image.
The Linux jobs validate Mach-O slices, deployment targets, relocated libraries,
ad-hoc signatures and disk image metadata. To mount and execute a DMG on a
matching Mac, dispatch `macos-packaging.yml` with `native_smoke` enabled.
This additionally exercises GStreamer factories, Apple signature verification
and Qt TLS. The screen picker runs on Windows automatically. Its optional
macOS test requires a manual `screen-sharing.yml` dispatch with `native_macos`.

The former one-off stale-run sweep targeted fixed historical PR numbers and
is removed. Branch-aware concurrency handles superseded automatic builds.

The modern Windows profile also builds and runs the native version-switch
and ZIP extraction regressions. The unified release and supplemental Windows
publication jobs share the update-channel promotion lock and publish verified
immutable update ZIPs before changing the stable pointer (final releases from 2.0). See
[Windows auto-update](windows-auto-update.md).
