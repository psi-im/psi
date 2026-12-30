# First-contact OMEMO through Prosody

This test extends the existing OTR GUI probe and real-server fixture. It starts
two real Psi executables with independent disposable profiles on a fresh
Prosody instance, one for each wire-profile case. There are no seeded
contacts, identities, sessions or encryption trust decisions. Both clients
add each other through Add Contact and request presence authorization;
automatic roster authorization is enabled to keep this test focused on
manual cryptographic trust. The fixture verifies mutual subscription
before opening the chats.

Alice chooses OMEMO in the real chat menu, sends the first message and
starts a new draft. Both clients must show an identity review dialog with
the correct peer, fingerprint and protocol. The probe checks that new rows
are unchecked, verifies the no-activation flag and exercises Return, Space
and Enter without approving a device. Alice clicks Not now, then retries
the unsent message from its row. The new draft must survive and the
review must reopen with no selection. Both users explicitly select the
device and click Trust / approve selected. Bob replies, and Alice sends an
acknowledgement. Both must render the received plaintext and retain OMEMO
selection. Exactly one trust approval per client is expected. No direct
trust writes or production test hooks are used.

The test-only Prosody module rejects modern PEP nodes in the legacy
case, and checks the actual encrypted stanza namespace and absence of
test plaintext on the wire in both directions. A silent fallback to the
other profile is a failure. Logs are retained for both clients and the server.

The shared workflow runs automatically on pull requests changing the encryption
controller, GnuPG implementation or relevant runtime test infrastructure,
and never on ordinary master pushes. For Iris updates or unrelated production
changes, run it explicitly. Run Actions → Encryption Prosody runtime, choose
suite omemo or all, or build with
`ENABLE_OMEMO=ON`, `BUILD_TESTING=ON`, and
`PSI_ENABLE_SERVERLESS_UI_TEST=ON`, targets `psi` and
`serverless_ui_probe`. Start fresh Prosody using the supplied config and
module directory, set OMEMO_TEST_PROFILE to legacy or omemo2 on the
server, register user01 and user02 with ci-pass-01 and ci-pass-02, then run
`python3 tests/serverless/omemo_prosody.py --psi build/psi/psi --probe build/tests/serverless --output /tmp/omemo-ui --profile legacy`.
Use fresh server state for the other profile.

This covers the current Psi-to-Psi first-contact workflow, not yet
interoperability with the historical OMEMO plugin or other clients.

## OpenPGP scenario

The same driver also runs with `--profile openpgp --plugin /path/to/libopenpgpplugin.so`.
Use a fresh Prosody instance with OMEMO_TEST_PROFILE=openpgp. The harness
creates independent GnuPG keyrings, generates disposable signing/encryption
keys, imports only the peer public keys, and configures each account's own
secret key. The real OpenPGP plugin must import a previously unknown third
public key from an incoming chat message. Signed presence must automatically
associate the already imported peer key with each fresh contact. Both clients
select OpenPGP in the real chat menu and exchange encrypted messages; the
server verifies the legacy `jabber:x:encrypted` stanza namespace and rejects
plaintext test payloads. This is a runtime smoke test, not a test of manual
key creation, password prompts or interoperability with another implementation.
No developer keyring is used; temporary agents are stopped on cleanup.

## Encrypted history residency

For both OMEMO profiles the shared workflow enables the existing RC history diagnostics and runs the first-contact GUI scenario with `--history`. Alice sends 320 distinct messages through the real composer, and both profiles must commit every sample exactly once in EDB. The probe seeks to a known evicted incoming message by its committed stanza ID and requires its original decrypted text to be materialized again. The Prosody wire audit rejects cleartext sample bodies. The diagnostic option remains disabled in normal builds.

## Encrypted HTTP file sharing

For both OMEMO profiles `--files` exercises the actual file drop and FileShareDlg, cancelled caption restoration, encrypted publication, a separate caption and attachment, original SFS MIME (OMEMO 2) or legacy filename extension, real Prosody XEP-0363 upload over trusted HTTPS, ciphertext length, and exact authenticated PNG bytes in the other profile's media cache. Both peers send different fixture images. The server rejects visible aesgcm key material, filenames and plaintext marker bodies. TLS certificate verification is not disabled.

## Encrypted room file sharing and private messages

Run `--profile omemo2 --muc-jingle` with the `rooms.localhost` MUC
component and HTTP Upload disabled. Two owners join a members-only,
non-anonymous room advertising XEP-0421. Alice sends a message and uses
Up to correct it after both clients display the original. Both timelines
must show the revised text exactly once and drop the original.

Each client shares a distinct PNG. Alice pastes image data from the clipboard
with a separate temporary filesystem when available. Bob drops a file.
Both clients must verify an OMEMO JinglePub transfer and cache the exact
peer payload. The probe also checks the sender's clipboard copy, opens
the occupant chat from the room menu, and exchanges private messages
while the direct roster chats remain open. Prosody records the encrypted
room and private routes and checks for visible plaintext markers.

## Session-only encrypted history

`--session-only` disables logging for Bob on Alice’s otherwise logged account and disables account logging for Bob, sends the same 320 encrypted samples, requires bounded session-only rows and zero committed messages on both peers, then checks the actual EDB after clean shutdown for zero test events. Prosody checks the no-permanent-store hint on at least 320 Alice envelopes. The history case exercises Always on Alice with account logging disabled. The CI uses independent fresh Prosody/profile runs for history, session-only, and files per wire profile, sharing the same build; one failed case cannot mask the others.

EDB direction values match `HistoryEventFactory::encode`: outgoing is 1 and incoming is 2. The file-sharing cases run under the existing CI GDB setup to capture a native backtrace on an unexpected process exit. Exit status is recorded before fixture cleanup.
