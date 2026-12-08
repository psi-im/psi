# RTT encryption and timed playback

## Full-content encryption through the existing stack

An encrypted final body does not protect a sibling RTT element. XEP-0301 section
11.2 therefore requires protecting the draft too. Psi permits encrypted RTT
when the selected provider advertises FullContent and reports support for the
destination resource. Normal RTT capability and consent checks still apply.
OMEMO 2 is one supported provider; legacy OMEMO, XEP-0027 OpenPGP and OTRv3
are body-only and pause sharing rather than leak drafts.
The plugin interface version 0.4 exposes the same capability, per-operation
requireFullContent, authenticated-content metadata and ciphertext fingerprints.
Existing encryption plugins must be rebuilt against the new headers.

Psi serializes the RTT message and explicitly sets `requireFullContent` in the
operation context before calling the existing `EncryptedSession::encrypt` API.
SCE places the entire RTT extension inside the encrypted envelope, using the
existing keys, trust storage, padding and cryptographic implementation. No new
cipher or private protocol is introduced. Iris rejects legacy encryption of an
RTT-bearing stanza and disables its usual legacy fallback for these stanzas.
That policy is expressed through the common `requireFullContent` context, not
RTT-specific branches inside the OMEMO sender. Other extensions can request the
same requirement. Receive-side metadata distinguishes authenticated extension
content from a decrypted body; legacy and protocol-only outer RTT is removed.

Unlike an ordinary final message, an asynchronous draft must not be sent after
its consent has expired. Psi serializes draft encryption operations and checks a
revocable consent epoch, contact/resource, current conversation mode and encryption
policy immediately before sending the completed ciphertext. Encryption does not
send anything; Psi explicitly dispatches the finished stanza. Iris checks that
the original stream remains valid after outgoing signals. Unchecking sharing,
committing, disconnecting, switching peers or changing the transport policy
invalidates pending delivery. Re-enabling sharing cannot revive an old draft.
At most eight requests wait behind one encryption operation; drafts older than
two seconds are discarded. Failure pauses sharing until the user checks setup/
trust and switches sharing off and on. There is no plaintext retry or per-keypress
trust dialog.

Authenticated, live encrypted RTT follows the existing transient message route and
does not enter history, notifications or unread counts. The account passes the
authenticated profile metadata to the chat. Outer, unauthenticated RTT injected
beside an encrypted envelope is discarded by SCE restoration. Plaintext RTT cannot
populate a preview while the local conversation is encrypted. RTT reception does
not opt the local user into sharing or change the chosen encryption method.

The new encrypted round-trip regression exposed a whitespace bug in envelope
parsing: QDomDocument discarded a whitespace-only `<t> </t>` action. The decrypted
SCE reader now preserves text tokens and namespace declarations on Qt 5 and Qt 6,
and rejects DTDs/entities and malformed documents without retaining a partial DOM.
The shared `XmlStreamDom` builder also serves the incremental Iris stream parser;
Psi has no independent XML reader for RTT. The consistent token path retains the
Qt 5 / Qt 6.4 restricted-XML checks even though Qt >= 6.5 also offers a native
whitespace-preserving DOM option.

## Incoming playback

Packet validation and sequence handling run in Iris immediately against a logical draft.
Presentation uses a separate queue and a monotonic millisecond clock. Insert and
erase operations following `<w n='…'/>` become visible at their scheduled times;
later packets cannot overtake them. The controller advances playback from its
existing 100 ms timer without blocking the GUI thread.

XEP-0301 permits shortening waits to avoid congestion lag. Playback is limited to
one 700 ms transmission interval ahead of arrival, 4,096 queued actions and 32,768
queued inserted code points. On queue pressure, the validated result is coalesced.
Negative waits are clipped to zero; excessively large waits cannot overflow by
adding their raw value. A sequence gap freezes the visible draft and discards
pending edits until new/reset. New/reset, cancel, expiry, disconnect and the final
body remove obsolete playback. A final message cannot be followed by a resurrected
typing bubble.

Outgoing drafts still use the existing 700 ms coalesced diff sender. It does not
record or transmit individual keypress intervals. Incoming timed playback should
not be described as exact bidirectional preservation of typing rhythm.

## Validation scope

Deterministic tests cover wait boundaries, Unicode erasure, cross-packet ordering,
gap/reset recovery, transactional rejection, queue limits and cleanup. The
StanzaJS 12.22.1 codec supplies independent timed packets through the actual Iris
stream parser into Controller. Deferred transport tests cover serialization,
consent revocation, expiry, failure and owner destruction.

`message_rttomemo` uses two Iris clients and the real OMEMO 2 backend with separate
in-memory key/trust stores. It checks both directions, bodyless delivery,
authenticated profile metadata, hidden RTT payloads, Unicode, waits, spaces,
outer-element injection and legacy rejection. This is cryptographic integration
coverage, not a third-party encrypted-client interoperability claim. A build
without an OMEMO 2 backend explicitly skips this test (CTest exit code 77).

The account regression suite also exercises the real plugin-to-Iris adapter
with a test-only AES-GCM provider, including both directions, ciphertext
identity, body-only rejection and ordinary body compatibility. This is not
an additional production XMPP encryption protocol. The existing Prosody
suites also enable sharing with real OpenPGP and OTR plugins and verify that
body-only encryption pauses RTT, including checking the wire at the server
or peer. Ordinary encrypted messages must still complete.

Full Psi platform builds, a complete live encrypted/multi-device matrix and an
accessibility audit remain open. The standalone StanzaJS/Prosody demonstration
fixture is unencrypted and has no PEP service. The researched slixmpp-omemo client
currently documents legacy namespace support with OMEMO 2 waiting on SCE support;
it is not treated as an independent OMEMO 2 verification.

## Sources

- [XEP-0301 wait intervals and encryption](https://xmpp.org/extensions/xep-0301.html)
- [XEP-0384 OMEMO 2 SCE profile](https://xmpp.org/extensions/xep-0384.html#usecases-sending)
- [XEP-0420 Stanza Content Encryption, experimental](https://xmpp.org/extensions/xep-0420.html)
- [Original Psi request #559](https://github.com/psi-im/psi/issues/559)
- [slixmpp-omemo's documented protocol support](https://github.com/Syndace/slixmpp-omemo#omemo-protocol-version-support)
