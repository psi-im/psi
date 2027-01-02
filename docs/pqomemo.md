# Experimental PQ-OMEMO in Psi

This opt-in method uses the Monocles profile `urn:monocles:omemo-pq:1` for direct messages.
It has separate device identities, PEP nodes and trust decisions. External
Monocles interoperability still needs validation. Use disposable test accounts.
Room encryption, automatic session recovery and remote device removal are outside this integration.

## Build

With bundled Iris, install the matching PQOmemo development package and OpenSSL 3,
then configure Psi with `-DBUNDLED_IRIS=ON -DENABLE_OMEMO=ON -DIRIS_ENABLE_PQOMEMO=ON`.
With system Iris, use an Iris package built with PQ support. Psi detects the feature
on the Iris target. Psi does not invoke Cargo. See the
[PQOmemo distribution and licensing notes](https://github.com/psi-im/pqomemo)
before redistributing a build with PQ enabled.

## Two-account check

1. Connect both accounts. On each, open **Options → Security → Devices and fingerprints → Set up PQ-OMEMO**.
   Confirm device creation and wait for publication.
   The device list and public bundle are published with open access on the server.
2. Select **PQ-OMEMO** in the chat and send a draft. Psi loads the contact's
   devices and prompts for unknown identities, including your other devices.
   Choose **Not now** and check that nothing was sent and the draft remains.
3. Press Send again. Check each address and compare every full fingerprint
   with its owner over an independent trusted channel. Check the verified
   devices and choose **Trust and send**. Confirm that the original draft
   arrives once. Repeat in the opposite direction. To revoke trust, open
   **Devices and fingerprints**, select the device and press **Do not trust**.
4. Restart Psi and reconnect. Check that the device ID, fingerprint and trust
   decisions are unchanged and exchange messages without opening settings.

## Device names

Select this device in the PQ-OMEMO row and choose **Rename device** to change
the public name (initially the application name). Clear it to stop publishing a name.
Psi uses the OMEMO 2 device list attributes `label` and `labelsig` in the separate
PQ node, signed with the EC part of the PQ identity. This is a compatibility
convention. Other clients may omit or discard these attributes. A valid signature
does not verify ownership or replace the full PQ fingerprint check.

**Local name** assigns a private alias to another device, including an unnamed
one. It stays in this account's contact settings, bound to the contact and
fingerprint. Clearing the alias restores the published name when available.

## Publication

The device dialog shows the current operation and seconds waiting for the
server. The first login after upgrading publishes once to establish a local
record of the confirmed public keys. Later logins check PEP for the device
item. Servers without item discovery may require a full bundle download.
Changing the name of a synchronized device updates only the list.

Use **Republish PQ-OMEMO keys** to force a full upload, for example after a
server backup restore that retained the same item ID. Changed keys are
published automatically, including after consuming a one-time key.

## Local storage

Psi creates a device only after confirmation. It opens existing devices automatically.
The profile's `pqomemo-*` file contains private keys, session state and verified
fingerprints without a separate password. Protect the profile and its backups
like private SSH keys. Anyone who can read the file can access the device secrets.

Psi writes the file atomically with owner read/write permissions (0600 on Unix).
On Windows, access relies on the user profile's inherited ACLs. A lock prevents
concurrent writers. A checksum bound to the account ID and bare JID detects
accidental corruption. It cannot prevent deliberate modification or rollback.
Do not clone a device or restore an older copy of its session state.

## Official binaries

Official desktop builds set `PSI_REQUIRE_PQOMEMO=ON`. A missing PQ-enabled
Iris then stops configuration. Ubuntu CI and Launchpad consume shared packages.
The Linux release SDK probe falls back to bundled Iris when the SDK lacks PQ.
AppImage, Fedora CI, Windows (including both Win7 targets) and macOS use static
archives. The Windows profiles are shared by nightly and release jobs.

To stage a static SDK, run `python3 .github/scripts/pqomemo.py --install linux-x64`
from the checkout with Iris initialized. Choose the target from
`pqomemo_sdks.targets` in `dependencies.lock.json`. Configure with
`-DBUNDLED_IRIS=ON -DPSI_REQUIRE_PQOMEMO=ON -DPQOmemo_DIR="$PWD/pqomemo-sdk/lib/cmake/PQOmemo"`.
The script checks the Iris pin and archive SHA-256 before extracting build inputs.
When updating the SDK, review every platform digest against the released assets.
Cross builds inspect packaged executables without running them. Native CI also
exercises `account_pqomemo`. No Rust toolchain is needed in these jobs.
