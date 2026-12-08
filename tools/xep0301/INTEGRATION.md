# Native Psi XEP-0301 integration

[Psi PR #1208](https://github.com/psi-im/psi/pull/1208) builds on the official
Iris dependency from Psi master. It includes the protocol work merged in
[Iris PR #211](https://github.com/psi-im/iris/pull/211).
[Feature request #559](https://github.com/psi-im/psi/issues/559) describes the
original use case.

## Account and chat behavior

Iris owns the typed RTT payload, XML handling, Unicode positions, sequencing and
playback. Psi owns per-chat consent, resource selection and rendering. Receiving
a peer's live text leaves the local sharing choice unchanged.

Psi processes live drafts independently of ordinary message content. An explicit
empty body ends the sender's live draft. Empty-body messages that also carry a
file reference, receipt, reaction, retraction, or subject still run through
normal account processing. A valid final body is rendered through the ordinary
message path, then retires the draft for that sender's resource. Corrections use
their ordinary message path.

The native timeline keeps at most eight remote drafts and one local draft at its
end. The drafts are absent from stored history, search results and unread counts.
Final messages follow source ordering. Archive prepend, sparse seek, deletion,
and subsequent appends continue to use MamHistorySource.

The composer, connection, contact capability and encryption signals wake the
live-text controller. Its timer runs for a scheduled edit, timed playback or
draft expiry. A remote draft expires after 30 seconds.

## Encryption and consent

Live drafts carry no-store and no-copy hints. Encrypted chats require an Iris
provider that supports full-content encryption for the target. For OMEMO this
requires OMEMO 2 support on the receiving device. When possible, outgoing RTT
reuses the contact's encryption session. Psi serializes the message and calls
the session encryption API with an explicit full-content requirement. It checks
its own authorization again before dispatching the completed stanza. Iris checks the stream remains valid after outgoing signals; no
application authorization or cancellation state enters its send API. Disabling
sharing or changing the recipient or encryption policy invalidates queued
authorization. Encryption failure pauses delivery. Received encrypted RTT is
shown only when Iris marks the full content as authenticated.

## Test procedure

Build Psi with `BUILD_TESTING=ON`, including `rtt_widget_test` and the Iris
`message_rtt_test`, `message_rttcore_test`, and `message_rttomemo_test` targets.
Also build `account_message_receipt_test` for the mixed-message account-policy
checks. For the native timeline, configure `tests/mamchat` and run the draft and
sparse-history cases in `mam_chat_widget_test`.

Enable `RTT_BUILD_INTEROP_DRIVER` with bundled Iris for the optional StanzaJS
probe. In `tests/xep0301`, run `npm ci --ignore-scripts`, then
`node interop.cjs /absolute/path/to/rtt_interop_driver`. On Windows, put the Qt
runtime on PATH and configure QT_PLUGIN_PATH.

See [the loopback fixture](../../qa/integration/rtt/README.md) for a live test
using native Psi and an independent StanzaJS peer with fictional accounts.

## Windows verification (2026-12-08)

- The complete Psi executable built with MSVC and Qt 6.12.
- Five CTest cases passed, covering the typed Iris RTT payload, the protocol core,
  authenticated OMEMO content, mixed message classification and the native RTT
  controller. The StanzaJS component probe passed 31 checks.
- Three native timeline scenarios passed, including a sparse archive with active
  drafts, prepend, seek, deletion and ordinary messages after both drafts finish.
- In the running Psi application, incoming RTT was visible with sharing off. After
  opting in, StanzaJS observed the outgoing draft before Enter and exactly one
  final message after Enter. An explicitly empty body with a subject ended an
  observed incoming draft while the subject remained visible.
- In the running Psi application, both mixed stanzas returned their matching
  delivery receipt: RTT without a body plus a receipt request, and an explicitly
  empty body plus a subject and receipt request. The fictional peer had a
  mutual presence subscription, which satisfies Psi's receipt policy.
- The live fixture has no PEP service. Authenticated OMEMO RTT, the full-content
  requirement and rejection of unauthenticated RTT were verified with the Iris
  tests.
- The full native chat widget suite reported 218 passing and four failing cases.
  The failures are the quote border, hover palette in light and dark themes,
  and delivery-check geometry. The earlier prototype history records these
  same failures before its separate DPI and hover patch. That patch is outside
  the RTT review branch.
