# Unified Psi releases

The `psi-release.yml` workflow builds the same reviewed commit for
Windows 10/11 x64 (ZIP and NSIS), Linux x86_64 (AppImage), macOS arm64
and x86_64 (separate DMGs), and the all-in-one source archive.

Create `release/<version>` at the exact reviewed master SHA only after
the required master CI and dependency releases are green. For example,
`release/1.6_rc1` starts initial prerelease publication. Alternatively:

```sh
gh workflow run psi-release.yml --ref master -f release_version=1.6_rc1 -f publish=true
```

Manual dispatch defaults to build-only. Publication requires every packaging
job to succeed, validates artifact names, versions, provenance and checksums,
and creates a single release at the verified commit. Beta and RC versions
are prereleases; stable versions are not. Existing release tags and assets
are not replaced by this workflow. The original beta1 and beta2 entry
points remain unchanged. Platform-specific rebuilds are separate from
initial release publication.

A pull request changing the unified workflow or macOS packaging validates
version selection and runs both macOS packaging jobs without publishing.
The unified workflow is the only automatic PR entry point for DMG packaging;
the platform-specific workflow remains available for manual dispatch and
reusable calls. This avoids two ARM64 builds for the same PR revision. The other platforms retain
their existing packaging entry points; a build-only manual unified run
exercises all platforms together and runs the same final asset-set, version,
provenance and checksum checks as publication, without creating a tag or release.

```sh
gh workflow run psi-release.yml --ref master -f release_version=1.6_rc1 -f publish=false
```

The RC1 publication uses the reviewed [release notes](release-notes/1.6_rc1.md).
Windows 7 / Qt5 remains covered by ordinary compatibility CI; the current
unified package matrix produces Windows 10/11 Qt6 packages only. A separate
legacy package requires a maintainer decision and independent verification.

## RC1 preparation checklist

- [x] Reuse the existing Windows, AppImage, DMG and all-in-one source jobs.
- [x] Gate publication on exact source and required published dependency assets.
- [x] Verify arm64 and x86_64 DMG jobs in the unified workflow.
- [ ] Verify publication of Iris v1.6.6 at the pinned gitlink and Plugins 1.6.3 at the locked commit (release branches requested).
- [x] Publish the matching PsiMedia Windows SDK and set its release tag in
  the dependency lock (v1.2.3).
- [ ] Verify all-platform build-only run and the exact master CI.
- [ ] Obtain release authorization and create the release branch.
- [ ] Verify the final release and its asset digests.

macOS packages are ad-hoc signed, not Developer ID signed/notarized.
