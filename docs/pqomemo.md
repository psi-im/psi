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

1. Connect both accounts. On each, open **Options → Security → PQ-OMEMO**.
   Create a device with a strong, unique passphrase. Wait for publication.
   The device list and public bundle are published with open access on the server.
2. In each chat, open **PQ-OMEMO devices** from the encryption menu.
   Check the bare address and compare the entire fingerprint of each device with
   its owner over a trusted independent channel. Tick only verified devices and
   save. For additional devices on your account, load your own bare address and
   verify the other devices as well.
3. Select **PQ-OMEMO** in the encryption menu and exchange messages in both
   directions. An unknown or changed device blocks sending until verified.
   To revoke trust, clear the relevant checkbox and save.
4. Lock one device. Sending with that method should fail. Unlock with the same
   passphrase, check that its ID and fingerprint are unchanged and send again.

After each restart unlock before receiving PQ messages, ideally before connecting.
Locking does not remove the device from PEP. Senders may still target a locked
device. Messages received while locked may be unreadable.

The profile's `pqomemo-*` file binds the account ID and bare JID to an encrypted
snapshot containing the private device state, sessions and verified fingerprints.
Version PSIPQ01 uses PBKDF2-HMAC-SHA256 with 600,000 iterations and a random
16-byte salt, then AES-256-GCM with a fresh 12-byte nonce for each atomic write.
There is no passphrase recovery or protection against replacement with an older
valid snapshot. Do not clone a device or roll back its ratchet state.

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
