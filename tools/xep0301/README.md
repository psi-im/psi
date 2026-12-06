# XEP-0301 isolated protocol proof

For the newer native integration source and its full-build and live validation,
see [INTEGRATION.md](INTEGRATION.md). This page describes the original isolated proof.

This development proof is associated with [Psi issue #559](https://github.com/psi-im/psi/issues/559).
It is independent of any private application, gateway, service or account.
The isolated executable does not use Psi's account pipeline or advertise its
capabilities. Native integration source is now present separately on this branch;
a complete Psi executable has now been built and live-tested; see INTEGRATION.md.

## Scope

- Transport-independent sender/receiver state in `src/rtt/rttsession.h`.
- Qt XML codec in `src/rtt/rttxml.h`, using APIs available in Qt 5 and Qt 6.4.
- An isolated Qt Widgets window with two independent test peers. Peers exchange
  serialized XMPP `<message type='chat'>` stanzas in memory, not shared draft objects.
  No XMPP server, network connection or credentials are used.
- Explicit opt-in; peer capability and encryption policy inputs. The proof assumes
  both local peers support RTT. It does not implement service discovery or encryption.
  The encryption checkbox only simulates the policy that blocks outgoing RTT;
  the local final-message transport remains unencrypted.
- `new`, `reset`, `edit`, `init`, `cancel`, insertion and backward erasure;
  code-point positions, sequence-gap recovery, authoritative final body and a
  700 ms sending interval. Active edits trigger full refreshes every 10 seconds.
  At the 31-bit counter boundary the sender emits `reset`, avoiding an unspecified
  implicit counter rollover. Receivers coalesce optional `<w/>` intervals.
- Local limits: 16,384 code points and 4,096 recognized actions per packet.
  Rejected oversized edits preserve the previous draft and require a reset.

## Build and run

Use a C++17 compiler and CMake 3.16 or later. The protocol tests need no Qt:

```sh
cmake -S tests/xep0301 -B build/rtt
cmake --build build/rtt --config Release
ctest --test-dir build/rtt -C Release --output-on-failure
```

For XML tests and the local chat window, set the Qt prefix for your installation:

```sh
cmake -S tests/xep0301 -B build/rtt-qt -DRTT_BUILD_QT_PROOF=ON -DQT_DEFAULT_MAJOR_VERSION=6 -DCMAKE_PREFIX_PATH=/path/to/Qt
cmake --build build/rtt-qt --config Release
ctest --test-dir build/rtt-qt -C Release --output-on-failure
```

Use `-DQT_DEFAULT_MAJOR_VERSION=5` for Qt 5. On Windows, add the Qt `bin`
directory to `PATH` and set `QT_PLUGIN_PATH` to its `plugins` directory.
Run `rtt_chat_proof` for an interactive test, or `rtt_chat_proof --self-test`
for the timed two-peer integration checks. CMake generators may place executables
in a `Release` subdirectory.

In the interactive window, enable sharing on both sides, type and edit text,
and click **Send final message**. Drafts are separate from committed history.
Disabling sharing cancels the draft; the peer also disables RTT for that session.
The checkbox is off by default. Draft text is never persisted by the proof.

## Validation on 2026-12-05

MSVC 19.44, x64, C++17, `/W4 /WX /permissive-` for Qt targets:

| Target | Result |
| --- | --- |
| Native protocol core | 20,040 checks passed, including 10,000 deterministic Unicode edits |
| Qt 6.4.3 XML codec | 40 checks passed |
| Qt 6.4.3 two-peer widget integration | 10 checks passed |
| Qt 5.15.2 XML codec | 40 checks passed |
| Qt 5.15.2 two-peer widget integration | 10 checks passed |

Tests cover non-BMP characters, combining marks, replacement spans, erasure
clipping, negative/out-of-range positions, malformed attributes, namespaces,
XML escaping, empty drafts, missing/duplicate sequences, refresh recovery,
counter boundary, bidirectional composition, opt-out, encryption gating and a
single final history entry. No independent third-party-client interoperability,
real server, screen-reader or full Psi build has been tested. The targets were
compiled directly with MSVC; the CMake invocation is supplied but was not run.

Use the codec's `serialize()` helper for wire XML. A carriage return needs a
numeric character reference to survive XML newline normalization. The tests
include a CR/LF/tab round trip; using `QDomDocument::toString()` directly fails
that round trip and can desynchronize subsequent code-point positions.
Use `parseDocument()` to preserve whitespace-only insertions on Qt 5 / Qt 6.4;
their default DOM parser drops such text nodes. The bounded stream-token adapter
is only for this isolated proof. Verify Iris's existing stream reader preserves
these text nodes when integrating the typed payload, rather than adding a second
parser to the account pipeline.

## Native Psi integration follow-up

1. Move or expose the typed RTT payload through the existing Iris `Message`
   parser/serializer. Do not send raw plaintext stanzas around Psi's encryption
   controller. Include RTT in the bodyless-message acceptance policy.
2. Connect `ChatEdit` document changes to a per-chat sender, with an explicit
   user control and feature discovery. Recheck account, peer, resource and
   encryption selection before each emission. Clear state on reconnect and
   resource change. Never activate sharing merely because a peer sends RTT.
3. Keep a transient accessible draft widget separate from committed history,
   notifications and unread counts. Route each sender resource independently.
   Do not replay drafts from MAM, carbons or delayed messages. Ignore groupchat
   and message corrections until those contexts are explicitly implemented.
4. Add account-pipeline regression tests for bodyless delivery, encryption
   transitions and archive/forwarded traffic. Compile the complete Psi client
   and test two accounts on a separate development XMPP server, followed by
   an independently implemented XEP-0301 peer.

The proof deliberately leaves these production integration changes out of the
normal build until the account/encryption behavior can be tested end to end.

## Sources and license

- [XEP-0301 version 1.0](https://xmpp.org/extensions/xep-0301.html): sections
  4.3–4.8 (state, timing, edits, Unicode), 6 (activation), and 11 (privacy).
- [Psi feature request #559](https://github.com/psi-im/psi/issues/559).
- [Psi ChatDlg](https://github.com/psi-im/psi/blob/c68fe4ebebd6dbc74749c1ffe1657ed3d996429b/src/chatdlg.cpp)
  and [account routing](https://github.com/psi-im/psi/blob/c68fe4ebebd6dbc74749c1ffe1657ed3d996429b/src/psiaccount.cpp).
- [Qt QString Unicode API](https://doc.qt.io/qt-6/qstring.html#toUcs4).

New source files use GPL-2.0-or-later, consistent with the surrounding Psi code.
No private project source was reused. Qt is an external build dependency and is
not included in the source patch.
