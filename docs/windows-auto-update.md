# Windows auto-update

The official Windows 10+ x64 MSVC/Qt6 all-in-one installer and ZIP use
MatterLeast's version-switching updater, ported with the author's permission
from Ri0n/matterleast (master d9b22df21953f918923d39f748cffac5d027618b).
The old Windows updater and its obsolete build integration are removed.
Optional macOS Sparkle and the Windows 7 Qt5 profile are unaffected. Portable-suffix and ordinary
unversioned builds cannot consume the modern update payload.

## Psi+ nightlies

The Windows 10+ x64 Psi+ installer uses %LOCALAPPDATA%\Programs\Psi+,
its own PsiLauncher.exe, HKCU entries and org.psi-im.PsiPlus taskbar ID.
Replace an old Program Files installation manually once. Launch through the new shortcut.
The Windows nightly workflow checks master every six hours. It publishes at most
once per 24 hours and only for a new revision after installer smoke tests.
The updates-nightly prerelease contains psi-plus-nightly-setup.exe, the signed
manifest and digest-addressed ZIPs. The build ID combines the full Git history
commit count with the complete SHA. Stable and nightly clients reject each other's
manifests and layouts. Ordinary PR and manual packaging jobs do not publish.

## Install and restart

The new NSIS installer needs no elevation and defaults to
`%LOCALAPPDATA%\Programs\Psi`. It creates per-user Start menu, optional
desktop and autostart shortcuts to the permanent `PsiLauncher.exe`. Its
uninstaller removes downloaded version directories and staging, but not
profile data. Existing HKLM/Program Files installations are not silently
removed or modified; install the new package separately and uninstall the
old application manually. Both use the existing AppData profile directory.

The ZIP is a complete versioned installation too (extract the outer Psi
directory and run PsiLauncher.exe). Update downloads never overwrite the
running executable or its dependencies:

```
Psi/
    PsiLauncher.exe
    current.version
    previous.version
    versions/<release-tag>/Psi/bin/psi.exe
    versions/<release-tag>/Psi/bin/PsiUpdater.exe
    staging/
```

Checks run in the background after startup and every six hours, respecting
the existing Application "Check for updates on startup" option. Help has a
manual check. A non-modal banner below the roster displays download progress
and prompts for a restart; clicking it during staging queues the restart.
Use the adjacent arrow or right-click the banner to restart, hide the offer
until next launch, or skip this build across launches. Manual checks bypass
both dismissals. Disable automatic downloads in Application settings to see
offers before transferring a package. Clicking the offer then downloads,
verifies and restarts. Signing, verification and rollback apply to both channels.
The controller belongs to the current PsiCon, with one installer lock across
profiles. The restart goes through PsiCon's normal graceful shutdown and
preserves the selected profile. The native switcher waits for the old
process, records previous/pending pointers, atomically selects the prepared
runtime, waits for a 120-second startup health marker and rolls back on
failure or interrupted transaction. The initial launcher and the previous
runtime stay on disk. A failed version is not automatically retried. Profiles
already running in separate processes are not forcibly terminated.

The stable AppUserModelID `org.psi-im.Psi` and launcher-targeted ShellLink
are the same across versions. The application installs the process ID
before QApplication and stamps pinnable top-level HWNDs with the launcher
relaunch command, icon and app ID on Show/WinIdChange. Stale versioned runtime
shortcuts route to the current launcher. Existing legacy pins must be
unpinned and re-pinned once; we do not touch Explorer's pin store.

## Trust and releases

The Windows package must contain precisely the selected install identity.
The controller checks release/channel, HTTPS, size, SHA-256, launcher
protocol and downgrade policy; central ZIP validation plus bounded minizip
extraction refuses traversal, duplicate paths, symlinks and invalid CRCs.
The official build requires a detached RSA/SHA-256 manifest signature in
addition to GitHub HTTPS. Its permanent public key is committed at
`packaging/windows/keys/update-public.pem` and embedded in the Windows package.
A custom manifest URL requires an explicitly configured
`PSI_UPDATE_VERIFY_KEY_FILE`. Missing or invalid signatures fail closed.

Release packages remain in the existing version-tagged releases, with the
ordinary filenames and checksum contracts. After verifying the regular
published assets, the publisher creates an immutable content-addressed
`psi-<tag>-win10-x64-update-<sha256>.zip` asset, verifies the GitHub digest
and byte size, and only then replaces `windows-x64.json` in the dedicated
`updates-stable` metadata release (marked as a GitHub prerelease only so
it does not become the latest application release). Only final numeric
versions starting with 2.0 participate in stable self-update. Historical 1.x
packages can still be rebuilt manually, but cannot publish or consume
updates. The stable pointer cannot move backwards or replace a previously
promoted version, even if a supplemental build replaces the ordinary ZIP.
The original immutable update asset remains available to prior clients.

The repository secret `PSI_UPDATE_SIGNING_PRIVATE_KEY_PEM` is required for
both stable and nightly update publication. The release gate compares the derived public key
to the committed key and signs a verification probe before packaging; the
publication jobs recheck it before modifying releases. The publisher verifies
the detached signature against the committed key and downloads both published
metadata files to verify them again. Private key material is never embedded
in packages or printed. Keep a protected backup of the private key: changing
the pinned public key requires a deliberate client trust migration.
No release is published from a pull request or build-only run.

## Verification and limitations

The nightly packaging job stages the generated ZIP with the production
archive installer and checks nightly ordering. Ordinary MSVC CI
and stable packaging run the version policy and
ZIP validation test and a native launcher/switcher smoke: a synthetic
runtime is started through a real stamped ShellLink, then the unchanged
shortcut starts the next runtime; tests verify HWND identity/relaunch
properties, stale runtime redirection, rollback and recovery after an
interrupted pointer transaction. The full packaging smoke launches the
actual installed Psi. Python dependency-lock tests cover staging, version
ordering and content-addressed manifest creation. The ZIP audit fixtures also
cover Windows reserved names, case-insensitive collisions, links, encrypted
entries, oversized and truncated directories, CRC failures, and incorrect
version identities. A separate smoke target links the production controller,
RSA verifier and ZIP installer with disposable loopback HTTPS credentials.
It runs the native switch and unchanged ShellLink after a signed download,
and verifies that modified, bad or missing signatures, wrong channels and
same-version offers never download a ZIP. A bad ZIP hash cannot stage a
version. The update banner and manual-check feedback also have regressions.

The native tests do not simulate actual Explorer pin/unpin UI. Interactive
Windows 10/11 verification remains necessary, as does testing an actual
published update over HTTPS. Old runtime directories are retained for
rollback/stale shortcuts; uninstall removes them. Old runtimes are not automatically pruned.
