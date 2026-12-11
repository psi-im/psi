# PPA source package preparation and release publication

- [x] Verify released Iris 1.6.6 and its exact JDNS 3.1.4 / QCA 3.5.0 dependency tags.
- [x] Verify initial Noble and Resolute unsigned artifacts in PR #1245.
- [x] Support independent stable JDNS/QCA/Iris releases and a manual unsigned mode.
- [x] Add a separate protected signing/publishing job and Launchpad binary readiness gate, with unit tests.
- [ ] Verify updated CI and live read-only Launchpad access to the intended archive.
- [ ] Review and merge the central workflow; configure target and protected signing environment.
- [ ] Wire the three successful release workflows to explicit dispatch on Psi master using a restricted credential.
- [ ] Verify a real signed source upload, all enabled architecture builds and binary publication. Never bypass checks.
- [ ] Consider a durable dispatch queue if overlapping release jobs become frequent; no recurring polling or nightly uploads.
