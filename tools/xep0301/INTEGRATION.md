# Native Psi XEP-0301 integration

The development branch contains a native integration, successfully built and
exercised as a logged-in Psi client against an independent StanzaJS client.
This remains a prototype, not a release or complete XEP conformance claim.
All testing used fictional accounts on an isolated loopback Prosody server.

## Implementation

Iris Message retains one namespaced RTT payload and rejects duplicate children.
`hasBody()` distinguishes absent and empty final bodies. DOM accessors clone their
inputs/outputs; Message copies retain Iris's explicitly shared semantics.

Psi advertises urn:xmpp:rtt:0. Existing direct chats have a transient preview and
an unchecked sharing checkbox. Incoming RTT never enables sharing. Bare-JID
conversations can learn a full resource from an incoming RTT event.

Bodyless RTT bypasses history/event queues and cannot change encryption selection.
Ignore-contact policy applies. Archived, delayed, forwarded, MUC and self traffic
are excluded. Sending uses the guarded account path with no-store/no-copy and
carbons-private hints. Encryption, corrections and command composition block RTT.
RTT encryption is not implemented.

Up to eight incoming resources retain separate sequence state. Drafts expire after
30 seconds; final bodies clear their resource's draft. Disconnect clears transient
state. The checkbox retains the user's choice for this contact while unavailable;
sending pauses during encryption/correction or missing connection/capability. Sender text is normalized
to NFC and LF before computing code-point positions. Gaps freeze until new/reset.
The bundled OMEMO-C include path is quoted for Windows workspaces containing spaces.

## Validation on Windows x64, 2026-12-06

| Check | Result |
| --- | --- |
| Full Psi Release build, MSVC 19.44 / Qt 6.12.0 | Passed |
| Iris message_rtt CTest | Passed |
| Existing account_message_receipt CTest | Passed |
| Core / deterministic Unicode editing | 20,040 checks passed |
| XML / Unicode codec, Qt 6.4.3 | 43 checks passed |
| ChatWidget policy, Qt 5.15.2 and Qt 6.4.3 | 35 passed on each |
| StanzaJS / ChatWidget + real Iris parser over stdio | 26 checks passed |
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
Timed typing playback is not implemented; timing actions do not delay display.
Native accessibility/localization have not received a full audit. No PR, release
or publication has been made.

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
