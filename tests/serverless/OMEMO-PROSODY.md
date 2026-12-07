# First-contact OMEMO through Prosody

This test extends the existing OTR GUI probe and real-server fixture. It starts
two real Psi executables with independent disposable profiles on a fresh
Prosody instance, one for each wire-profile case. There are no seeded
contacts, identities, sessions or encryption trust decisions. Both clients
add each other through Add Contact and request presence authorization;
automatic roster authorization is enabled to keep this test focused on
manual cryptographic trust. The fixture verifies mutual subscription
before opening the chats.

Alice chooses OMEMO in the real chat menu and sends the first message.
Both clients must show the real identity review dialog with the correct
peer, fingerprint and expected protocol; the probe checks the rows and
clicks Trust / approve selected. Bob replies, and Alice sends an
acknowledgement. Both must render the received plaintext and retain OMEMO
selection. Exactly one trust approval per client is expected. No direct
trust writes or production test hooks are used.

The test-only Prosody module rejects modern PEP nodes in the legacy
case, and checks the actual encrypted stanza namespace and absence of
test plaintext on the wire in both directions. A silent fallback to the
other profile is a failure. Logs are retained for both clients and the server.

The workflow runs automatically on pull requests changing the encryption
controller or its own/shared runtime test infrastructure, and never on
ordinary master pushes. For Iris updates or unrelated production changes,
run it explicitly. Run Actions → OMEMO first-contact UI, or build with
`ENABLE_OMEMO=ON`, `BUILD_TESTING=ON`, and
`PSI_ENABLE_SERVERLESS_UI_TEST=ON`, targets `psi` and
`serverless_ui_probe`. Start fresh Prosody using the supplied config and
module directory, set OMEMO_TEST_PROFILE to legacy or omemo2 on the
server, register user01 and user02 with ci-pass-01 and ci-pass-02, then run
`python3 tests/serverless/omemo_prosody.py --psi build/psi/psi --probe build/tests/serverless --output /tmp/omemo-ui --profile legacy`.
Use fresh server state for the other profile.

This covers the current Psi-to-Psi first-contact workflow, not yet
interoperability with the historical OMEMO plugin or other clients.
