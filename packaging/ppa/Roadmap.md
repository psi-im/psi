# PPA source package preparation and release publication

- [x] Verify released Iris 1.6.6 and its exact JDNS 3.1.4 / QCA 3.5.0 dependency tags.
- [x] Verify initial Noble and Resolute unsigned artifacts in PR #1245.
- [x] Support independent stable JDNS/QCA/Iris releases and a manual unsigned mode.
- [x] Add a separate protected signing/publishing job and Launchpad binary readiness gate, with unit tests.
- [x] Verify updated CI and live read-only Launchpad access to the intended archive.
- [x] Review and merge the central workflow; configure target and protected signing environment.
- [x] Wire the three successful release workflows to explicit dispatch on Psi master using a restricted credential.
- [x] Verify a real signed source upload, all enabled architecture builds and binary publication. Never bypass checks.
- [x] Replace long-running publication waits with short submission passes and scheduled reconciliation of retained requests.

## First publication follow-up

- [x] Confirm key import, signing and JDNS FTP transfer in both Ubuntu series (run 48896415116).
- [x] Independently verify signed control files and add bounded retry for the exact FTP 550 failure on the first DSC transfer; never blindly retry ambiguous partial uploads.
- [x] Maintainer confirmed Launchpad Accepted notifications for JDNS in both Ubuntu series.
- [x] Retry the remaining publications after review (48905098598: all six library builds published).

## Psi application packages

- [x] Prepare a Debian source package from the immutable published RC2 all-in-one archive, using system Iris, QCA and JDNS.
- [x] Preserve release version metadata; map 1.6_rc2 to Debian 1.6~rc2 and retain the original archive checksum.
- [x] Reuse protected signing and binary readiness checks; isolate the app PPA destination.
- [ ] Validate both Ubuntu builds and installed application smoke tests, including plugin paths and system multimedia support.
- [ ] Configure the app archive dependency on psi-plus/libs, verify both architectures and publish RC2 manually.
- [ ] Confirm automatic publication on the next release branch and update installation instructions after real binary publication.
- [ ] Review component copyright notices and potential package splitting for distribution submission.
- [x] Confirm Noble compilation and linking of all 859 targets; fix debhelper's attempt to run a disabled CMake test target.
- [x] Select the baseline amd64 PPA index on Resolute; dependency installation now succeeds.

## Non-blocking publication reconciliation

- [x] Preserve exact request manifests and ambiguous upload receipts in Actions artifacts; keep signing restricted to the existing protected environment.
- [x] Reconcile every 15 minutes and dispatch only actionable continuation requests; defer Psi preflight until its required libraries are published.
- [x] Check both configured architectures, log build states and publication counts, and distinguish pending from actual build failures.
- [x] Add unit coverage for deferred dependencies, explicit revisions, ambiguous uploads and non-blocking passes.
- [ ] Validate scheduled and manual reconciliation on master with real Launchpad publication, including a subsequent library dependency chain.
- [x] Verify exact Psi commit on continuation and check prior upload receipts under the per-series publishing lock, including normal release dispatches.
