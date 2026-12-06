# Native Psi XEP-0301 integration

The development branch contains a native integration, successfully built and
exercised as a logged-in Psi client against an independent StanzaJS client.
This remains a prototype, not a release or complete XEP conformance claim.
All testing used fictional accounts on an isolated loopback Prosody server.

## Review dependency

The native Psi implementation is published in [psi-im/psi#1208](https://github.com/psi-im/psi/pull/1208),
linked to [feature request #559](https://github.com/psi-im/psi/issues/559).
The Iris changes are published in [psi-im/iris#207](https://github.com/psi-im/iris/pull/207).
This review branch temporarily uses the public `edwtie/iris` submodule URL so a
fresh recursive checkout can fetch the pinned dependency before it is merged
upstream. Before merging Psi, merge the Iris prerequisite, restore the
`psi-im/iris` URL and pin the accepted upstream commit. That dependency and the
remaining platform validation must be resolved before merging.

## Why RTT and two pull requests

RTT lets a participant follow a message while it is being composed instead of
waiting for a complete body. Sharing is a separate choice for each participant;
receiving a peer's live text never opts the local user in. Stable draft-to-final
bubbles retain conversational continuity without storing unfinished text as
message history. This implements the requested text-first interaction without
making a complete accessibility or XEP conformance claim.

Iris owns XMPP Message parsing/serialization, so it must preserve the RTT payload
and distinguish absent from explicitly empty bodies. Iris also owns RTT XML,
Unicode edits, sequencing, diff generation, recovery and timed playback. Psi
owns consent, editor integration, resource selection and presentation. Separate
PRs keep that library/application boundary
reviewable and let the existing account/transport and theme renderer be reused.

## Implementation

Iris Message stores a self-contained `Rtt::Packet` and rejects duplicate children.
`setRtt(event, sequence, actions, optionalId)`, `rtt()` and `clearRtt()` expose
values, not XML. Source documents and stanzas may be destroyed before Message
access or serialization. `hasBody()` distinguishes absent and empty final bodies;
Message copies retain Iris's explicitly shared semantics.

The implementation lives in Iris's `xmpp_rtt.cpp` and internal XML codec. The Psi
`rttsession.h` adapter aliases those types; it contains no protocol implementation.
RTT XML and decrypted SCE documents use the same token-to-DOM builder as Iris's
incremental stream parser, preserving whitespace and namespace declarations.

The generic `EncryptionContext::requireFullContent` requirement prevents body-only
profiles and fallback. Iris applies it automatically to RTT at the common stanza
encryption boundary. OMEMO no longer makes outgoing RTT-specific decisions.
Incoming legacy/protocol-only output drops unauthenticated outer RTT, and only
SCE-authenticated extension content sets `fullContentAuthenticated`. Psi checks
that contract before showing an encrypted live draft. Carbons-private remains
visible to the server alongside processing hints.

Psi advertises urn:xmpp:rtt:0. Existing direct chats have a transient preview and
an unchecked sharing checkbox. Incoming RTT never enables sharing. Bare-JID
conversations can learn a full resource from an incoming RTT event.

Bodyless RTT bypasses history/event queues and cannot change encryption selection.
Ignore-contact policy applies. Archived, delayed, forwarded, MUC and self traffic
are excluded. Sending uses the guarded account path with no-store/no-copy and
carbons-private hints. Corrections and command composition block RTT. Encrypted
RTT uses the existing OMEMO 2 / SCE implementation; legacy OMEMO, OpenPGP and
unsupported encryption methods pause RTT, with no plaintext fallback.

Up to eight incoming resources retain separate sequence state. Drafts expire after
30 seconds; final bodies clear their resource's draft. Disconnect clears transient
state. The checkbox retains the user's choice for this contact while unavailable;
sending pauses during unsupported encryption/correction or missing connection/capability. Sender text is normalized
to NFC and LF before computing code-point positions. Gaps freeze until new/reset.
The bundled OMEMO-C include path is quoted for Windows workspaces containing spaces.

Incoming wait actions now use monotonic playback deadlines with bounded lag,
separate from packet validation/sequence state. New/reset/cancel/final bodies
discard obsolete playback. Asynchronous encrypted sends are serialized, bounded
and recheck consent immediately before sending. See
[encryption and playback design](../../docs/rtt-encryption-timing.md).

## Validation on Windows x64, 2026-12-06

For the subsequent maintainer-review changes and their exact validation scope,
see [RTT maintainer review](../../docs/rtt-maintainer-review.md). The historical
live observations below describe the initial prototype, not a new live run of
the refactored build.

| Check | Result |
| --- | --- |
| Full Psi Release build, MSVC 19.44 / Qt 6.12.0 | Passed |
| Iris message_rtt CTest | Passed |
| Existing account_message_receipt CTest | Passed |
| Core / deterministic Unicode editing and timed playback | 20,060 checks passed |
| XML / Unicode codec, Qt 6.4.3 | 43 checks passed |
| ChatWidget policy / asynchronous delivery, Qt 5.15.2 and Qt 6.4.3 | 58 passed on each |
| StanzaJS / ChatWidget + real Iris parser over stdio, including waits | 31 checks passed |
| OMEMO 2 / SCE RTT, two Iris clients and separate stores | Passed, both directions |
| Whitespace-preserving SCE parsing, namespaces and malformed input | Passed |
| Actual Psi + authenticated StanzaJS over Prosody | Passed, scenarios below |

The live test used the actual composer, checkbox, PsiAccount, Iris Message and
XMPP connection. StanzaJS 12.22.1 supplied its independent XML codec and its own
RTT.InputBuffer/RTT.DisplayBuffer in a separate Node process. The full build used
Windows dependency SDK windows-sdk-msvc-qt6-v11 and bundled Iris/USRSCTP/OMEMO-C.

Live scenarios observed:

- Native service discovery advertises the RTT namespace.
- Unsequenced StanzaJS init enables the control in a bare-JID conversation without
  enabling sharing. Typing before opt-in sends no RTT.
- After opt-in, native Psi sends `Lokale proef A😀B`. Editing to `Lokale proef AB`
  updates the independent display. Enter delivers exactly one final body and
  clears the independent transient display.
- Reverse `Reverse A😀B` and `Reverse AB` appear in Psi's live preview.
  `Definitief AB` becomes one final chat entry and removes that preview.
- new(100) followed by edit(102) freezes `sync` with a waiting-for-refresh marker.
  reset(20) restores `hersteld` without the marker.
- Unsequenced cancel removes the incoming preview.
- Offline removes the draft. Reconnect waits for peer resource discovery again
  without changing the user's sharing choice.

The initial live test exposed missing implicit resource resolution in bare-JID
conversations. The included fix has a widget regression. StanzaJS omits seq on
init/cancel; receivers ignore it for these events per XEP-0301 section 4.3.
Text events still require a valid 31-bit sequence.

## Reproduce component checks

```sh
cmake -S tests/xep0301 -B build/rtt-native -DRTT_BUILD_QT_PROOF=ON -DQT_DEFAULT_MAJOR_VERSION=6 -DCMAKE_PREFIX_PATH=/path/to/Qt
cmake --build build/rtt-native --config Release
ctest --test-dir build/rtt-native -C Release --output-on-failure
cd tests/xep0301
npm ci --ignore-scripts
node interop.cjs /absolute/path/to/rtt_interop_driver
```

Initialize the pinned Iris submodule first. On Windows set Qt bin on PATH and
QT_PLUGIN_PATH. Component targets were compiled directly with MSVC on the stated
baselines. Also run message_rtt and account_message_receipt in the full build.
See [the loopback fixture](../../qa/integration/rtt/README.md) for live testing.

## Scope and remaining work

Full application builds were not repeated on Qt 5, Qt 6.4, Linux or macOS; only
RTT components cover the older Qt baselines. This does not establish compatibility
with every desktop XMPP client. Encryption transitions, multiple resources and
forbidden traffic have component policy coverage, not a complete live matrix.
Incoming timed playback and OMEMO 2 / SCE RTT are implemented. The outgoing
sender still coalesces changes instead of preserving individual keypress timing.
Native accessibility/localization have not received a full audit. The code is
published in the review PRs above; no merge or release has been made.

Sources:

- [XEP-0301](https://xmpp.org/extensions/xep-0301.html)
- [StanzaJS source](https://github.com/legastero/stanza)
- [StanzaJS 12.22.1](https://www.npmjs.com/package/stanza/v/12.22.1)
- [Psi feature request #559](https://github.com/psi-im/psi/issues/559)

## Always available local choice (2026-12-06)

The sharing checkbox is always enabled and initially unchecked. Users can opt in
before connecting or before the contact advertises RTT. The selection is retained
while waiting; actual transmission requires a connected, eligible, unencrypted
conversation and a supported full resource. Init is sent when that condition is
met, followed by the current draft. Unchecking stops the local stream.

Each participant controls their own stream independently. Remote init does not
opt the local user in, and remote cancel does not turn local sharing off. A later
init enables previously requested transmission without another click. A different
bare contact starts without consent; device changes for the same contact preserve
the choice. Closing the conversation does not persist the choice to disk.

Bare/full addressing normalization around final bodies no longer clears implicit
capability or the user's choice. Live verification confirmed that the control can
be selected before peer init, an existing local selection starts transmitting when
the peer becomes ready, and remote final-body/cancel leaves it checked. The
independent peer received actual composer edits during that verification.

## Live draft bubbles (2026-12-06)

Native ChatDlg supplies a preview callback to the shared RTT controller. The
controller publishes independent local/remote drafts; the native chat uses the
existing theme renderer to place incoming bubbles on the left and local ones on
the right (Bubble theme). The former separate white preview is hidden in this
native path; the standalone protocol proof retains its fallback preview.

MamChatWidget owns a bounded transient tail outside MamHistorySource. Drafts are
not MessageViews in the history model and are excluded from archive/search/unread,
selection and message actions. Updates reuse an existing text widget. Final body,
commit, cancel or expiry remove the relevant draft before the normal final-message
path supplies its one persisted row. Local previews require the user's RTT choice;
they can appear while waiting for peer capability without sending any data.

Validation: full Psi rebuilt; 35 controller checks on Qt 5.15.2 and Qt 6.4.3;
26 StanzaJS component checks. Five native widget cases passed (plus QtTest setup
and teardown): the new transient-bubble/history-mutation regression, archive
prepend at the tail, opening while hidden, Bubble alignment/width, and legacy
history overlap. Live Psi/StanzaJS showed both directions simultaneously in real
speech bubbles, followed by a single normal incoming final bubble. This uses the
existing [native renderer seam](../../docs/native-chat-renderers.md), not a new
history or signaling pipeline.

## Stable RTT-to-final transition (2026-12-06)

Final-body delivery now prepares a synchronous handoff before the RTT controller
clears its draft. The native timeline retains that one draft until appendMessage
adopts its existing logical slot. The final row is rendered through LongListWidget's
atomic replacement path; there is no remove/insert gap or duplicate timeline row.
Draft avatars reserve the same space as final message avatars.

A small presentation permutation maps RTT slots to history-source positions.
Draft creation order remains stable when the other participant finishes first;
new final messages do not push an active draft to the tail. The history source
retains its normal chronological/source order. Navigation, materialization and
row updates translate through the presentation mapping; drafts remain outside the
stored/searchable history model. Removing a cancelled draft removes only its slot.

The new regression checks both short and overflowing conversations: finalize the
second draft first, assert unchanged item count and pixel Y coordinates for both
slots, then finalize the first draft and verify chronological source IDs, visible
content and searching. The existing transient-draft/history-mutation regression
also checks that an unrelated final message leaves the active drafts in place.

Validation of the stable transition: the new short/overflow regression and the
transient/history regression pass. The rebuilt native Psi was exercised live with
StanzaJS: the incoming draft became one final bubble at the same visible position.

The full Windows/Qt 6.12 native chat widget suite completed with **216 passed and
5 failed**. Failures concern `quotesWithinAMessageAreShownAsQuotes`, the light/dark
Modern variants of `hoveredRowSurfaceFollowsPointerAndPreservesSelection`,
`messageActionsRemainVisibleAcrossRowChildrenAndPadding`, and
`deliveryAndDisplayedMarkersUpdateTimestampChecksAndNeverRegress`. They concern
quote/hover/animation/icon rendering assertions, not the new RTT cases. These have
not been compared with an unchanged baseline, so no clean full-suite result or
claim that they predate this change is made. They remain open validation findings.

## UI follow-up: all five findings resolved (2026-12-06)

The later Windows follow-up fixes all five previously recorded failures. The
complete native widget suite now reports **221 passed, 0 failed, 0 skipped**.
Quote/delivery rendering checks also pass at 100%, 125%, 150% and 200% configured
scale. The full Psi executable was rebuilt. See
[the diagnosis and validation](../../docs/ui-regressions-windows.md). The earlier
216/5 result above is a historical observation, superseded by this run.
