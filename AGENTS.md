# Repository agent workflow

These rules apply to automated/AI-assisted changes in this repository.

- Treat `master` as release-quality. Do not merge into `master` without an explicit instruction to merge.
- Write all repository documentation in **English**, including Markdown under `docs/`, READMEs, design plans, audits, and agent instructions. Translate non-English source material before committing it, including text supplied by users or other models; preserve technical meaning, examples, links, tables, figures, and benchmark results. Do not commit an untranslated original alongside the translation. Other languages are acceptable only when required for intentional localization files or multilingual test fixtures.
- Branches under `ai/**` are development branches. It is fine to use multiple small, reviewable commits while iterating.
- On `ai/**`, intermediate commits may skip targeted development CI when CI evidence is not useful yet, but do not use GitHub's standard `[skip ci]` / `[ci skip]` markers. Those strings can survive into a squash commit and suppress the required CI run on `master`. Use only repository-specific skip conditions/markers that cannot disable GitHub Actions globally.
- On ordinary (non-`ai/**`) branches, prefer preparing the complete logical change first and committing it once, unless there is a specific reason to split the history.
- Do not make a series of temporary commits on an ordinary branch merely to squash them afterwards.
- When squash-merging a development PR, write an explicit final squash commit title and body that summarize the PR as one coherent change. Prefer the PR title and a concise PR-style summary of the resulting behavior, tests, and important compatibility notes. Do not let GitHub concatenate the intermediate commit messages into the squash commit body.
- Before merging, ensure the final squash commit message does not accidentally contain CI control tokens such as `[skip ci]` or `[ci skip]`.
- For XMPP protocol work, check the current XEP/RFC text before encoding protocol assumptions. Keep parsing/signaling policy separated from UI/application policy.
- Prefer extending the existing architecture over creating a parallel signaling/media stack.
- Preserve build compatibility with the supported Qt baseline: Qt 5.15 and Qt 6.4. Guard APIs introduced in newer Qt releases with `QT_VERSION` checks and keep the older code path buildable.

## Shared long-list sources

Keep these six MIT-licensed files byte-for-byte identical under `Ri0n/matterleast:sources/` and `psi-im/psi:src/`. This includes comments, license notices and line endings.

- `long-list/LongListCore.h`, `long-list/LongListCore.cpp`, `long-list/ScrollMomentum.h`
- `widgets/LongListWidget.h`, `widgets/LongListWidget.cpp`, `widgets/LongListWidgetLayout.cpp`

Before editing or removing an API, inspect both current branches, application callers, tests and optional benchmarks. Local reachability alone cannot establish that shared code is unused. Psi uses viewport residency, center anchoring, cached row estimates and hover surface colors. MatterLeast uses stable-neighbor remapping, message stepping, a leading spacer and row-specific hover bounds. Keep product policy in the consuming widgets.

Reconcile changes in both directions and prepare paired PRs. Run both projects' long-list tests and affected chat regressions. Verify all six file pairs on the proposed revisions with `cmp` or Git blob IDs. Report any missing checkout, mismatch or untested path before claiming synchronization.

## CMake and build configuration

- Use non-deprecated CMake commands and policies compatible with the repository's
  declared minimum CMake version. Do not keep an obsolete code path or set a
  policy to OLD merely to suppress a deprecation diagnostic. If compatibility
  truly requires a fallback, document the affected version and reason.
- Use `execute_process(COMMAND "${executable}" arg1 arg2 ...)` instead of
  `exec_program()`. Pass the executable and each argument separately, quote
  paths, strip trailing output whitespace when reading values, and check
  `RESULT_VARIABLE` (including failure to start). Report useful diagnostics;
  never treat failed command output as a valid configuration value.
- Detect optional SDK/API capabilities with the relevant compile/link checks
  instead of inferring them solely from the OS or compiler ID. Keep probe and
  dependency settings scoped, use imported targets where available, and never
  run target binaries during cross-compilation.
- Preserve the supported toolchains and Qt versions. Exercise changed
  configuration logic with focused tests (including paths containing spaces and
  failure cases when relevant) without adding redundant full builds.

## CI workflow policy

- Keep the five ordinary platform builds and the lightweight dependency lock check on pull requests and every master commit required by the release gate. Do not filter master release-gate checks by path.
- Run live OTR, OMEMO and OpenPGP in one shared Psi build on pull requests changing `src/psiencryptioncontroller.*`, the OpenPGP/GnuPG implementation, or the relevant test infrastructure, and on manual dispatch. Do not trigger them for general account/chat changes or every dependency update. Other expensive live integration suites are manual unless there is an explicitly reviewed narrower policy.
- Cancel superseded automatic builds for the same PR or branch, not unrelated PRs or explicit manual runs. Keep manual runs independent from automatic builds.
- See [CI workflow inventory](docs/ci-workflows.md) for the trigger policy and release/packaging entry points.

## Releases

- After explicit release authorization, prepare and merge any required changes to the unified release workflow and dependency pins. Verify all required master CI workflows and published locked dependencies at the exact reviewed master SHA.
- Create `release/<tag>` at that SHA (for example `release/1.6_b2`) using GitHub branch creation; do not ask for manual tag creation or workflow dispatch when the branch entry point is available. The unified `psi-release.yml` workflow (or the historical beta1/beta2 workflow for those versions) handles the create event, checks the master SHA and release gate, builds the all-in-one package, runs the installed-app smoke test, and only then creates the tag and publishes the verified release.
- Check the workflow's supported version before starting a future release; use the unified workflow for new releases and do not assume a historical beta-specific workflow accepts arbitrary versions. Keep existing manual dispatch available. Never retarget a release branch or move an existing tag. Diagnose failures and retry the existing workflow; verify published assets and checksums before reporting completion.

- Release branches are a convenience entry point for initial publication, including automation clients without workflow-dispatch support. Every release/packaging workflow must also expose a manual dispatch entry point. For rebuilds, asset updates and supplemental publication, use manual dispatch with the existing release version, applicable platform selection and an explicit replacement opt-in (default false); do not introduce new branch types or version-specific recovery workflows just to work around client limitations. Build-only runs must not publish. Preserve the existing release tag and unrelated platform assets. Reuse the same packaging and verification jobs for initial publication and rebuilds.
