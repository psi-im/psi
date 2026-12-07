# CI workflow inventory

Ordinary CI is the release gate, not the live integration or packaging
suite. Keep manual dispatch independent from automatic concurrency groups.
A superseded automatic run may be cancelled for the same PR or branch.

## Ordinary release-gating CI

Run on pull requests, every push to master (even documentation-only changes),
and manual dispatch:

- `ubuntu.yml`, `fedora.yml`: Linux Qt6 BASIC.
- `macos-arm64.yml`: macOS arm64 Qt6 BASIC.
- `windows-msvc-qt6.yml`: Windows 10/11 Qt6 BASIC.
- `windows-msys2-qt5.yml`: Windows 7 Qt5 compatibility.
- `dependency-lock.yml`: lightweight lock and CI contract checks (PRs to
  master). No additional AI-branch push run. The release gate requires a
  successful result for the exact master commit, so a master path filter
  is not appropriate.

## Targeted regression and integration CI

| Workflow | Automatic trigger | Manual |
| --- | --- | --- |
| `omemo-first-contact.yml` | PR: encryption controller or relevant test infrastructure | Yes |
| `otr-prosody.yml` | PR: encryption controller or relevant test infrastructure | Yes |
| `mam-native-widgets.yml` | PR and master: native widgets/history and listed tests | Yes |
| `overlay-widget-qt5.yml` | PR: overlay, tabs, SQLite/history regression paths | Yes |
| `avatar-vcard-foundation.yml` | PR: avatar/vCard implementation and tests | Yes |
| `avatar-cache-benchmark-qt5.yml` | PR: avatar/cache/discovery and benchmark paths | Yes |
| `screen-sharing.yml` | PR and master: screen picker and capture paths | Yes |
| `mam-native-integration.yml` | None | Yes |
| `mam-prosody-runtime.yml` | None | Yes |
| `psimedia-integration.yml` | None | Yes |
| `ai-jmi-prosody.yml` | None | Yes |

OTR and OMEMO are full real-Psi builds, not ordinary unit tests. Both
automatically run when `src/psiencryptioncontroller.*` changes. Their own
workflow and test files also trigger them so test maintenance is validated.
Shared GUI probe/fixture changes legitimately trigger both. General changes to
PsiAccount, ChatDlg, unrelated serverless tests, Iris or dependency locks
do not automatically trigger either live suite. Run the relevant suite
manually for suspected regressions in these areas, including updates to Iris
or QCA. OTR uses its pinned plugins commit automatically, with an optional
manual override. Both suites run independently; they have different build
targets and are not a shared build job.

## Packaging and release

| Workflow | Entry points |
| --- | --- |
| `psi-release.yml` | Release branch creation or manual dispatch; targeted PR smoke packaging for macOS packaging/profile or startup changes |
| `appimage.yml` | Supplemental release-appimage branch creation, targeted packaging PRs, manual dispatch |
| `source-packaging.yml` | Source packaging/lock PRs, dispatch or release call |
| `macos-packaging.yml`, `windows-msvc-qt6-packaging.yml` | Dispatch or reusable release call |
| `appimage-packaging.yml` | Reusable call only |
| `macos-profile.yml`, `windows-msvc-qt6-profile.yml`, `windows-msys2-qt5-profile.yml` | Reusable calls only |
| `windows-sdk-msvc-qt6.yml`, `windows-sdk-msys2-qt5.yml` | Manual SDK rebuild or reusable call when SDK is missing |
| `psi-1.6-beta1-release.yml`, `psi-1.6-beta2-release.yml` | Historical beta release branches and dispatch; retained for historical release entry points |

GitHub's create event cannot be filtered by branch in the event declaration;
release workflows use job conditions to skip unrelated branch/tag creation.
Do not remove release checks or change asset publishing as a CI optimization.

The former one-off stale-run sweep targeted fixed historical PR numbers and
is removed. Branch-aware concurrency handles superseded automatic builds.
