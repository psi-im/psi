# Live OTR through Prosody

Opt-in only: Actions → OTR Prosody runtime → Run workflow. Select the plugins
commit to test (default pinned to the current QCA-OTR plugin). Ordinary CI
does not build or run this test.

The real Psi executable loads the real plugin. Alice uses a disposable
profile and the existing GUI probe. Bob is an independent Iris XMPP
connection with either the existing QCA-OTR peer or a libotr 4.1.1 peer
(using libotr's public messaging API and independently generated keys).
Both initiation directions run against fresh loopback-only Prosody servers.
Two queued sends, authenticated replies, absence of plaintext on the wire
at the peer, and UI rendering/selection are asserted. Logs are retained
on failure. The legacy peer is libotr itself, not a historical Psi binary.

This is a first smoke suite, not a full replay, reconnect, multi-resource,
SMP, or cross-platform interoperability suite. No production code hooks.
