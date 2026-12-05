# Native Psi integration: development status

This branch now contains the native integration source in addition to the isolated
proof described in README.md. It is not release-ready: the full Psi application,
the new Iris Message regression and a real-server interoperability test have not
been built/run. Do not equate the component results below with a working Psi build.

## Source changes

- Iris Message retains an explicitly namespaced RTT payload and rejects duplicate
  RTT children. `hasBody()` distinguishes an absent body from an empty final body.
  Getter/setter clones prevent callers mutating a copied Message's DOM payload.
- Psi advertises the RTT namespace. Existing direct chat windows get a separate
  live-text widget and an explicit, initially disabled sharing checkbox. No popup
  or new window is created merely because a peer sends RTT.
- Bodyless RTT uses a transient account route before history/event queuing and
  before incoming plaintext can change encryption selection. Existing ignore-contact
  policy still applies. Archive, delayed, forwarded, MUC and self traffic are excluded.
- Outgoing RTT uses the ordinary account Message path with no-store/no-copy and
  carbons-private hints. Encryption selection is checked both in the host policy
  and immediately before sending. E2EE/legacy OpenPGP, groupchat, corrections and
  command composition do not send RTT. RTT encryption has not been implemented.
- Each incoming full JID has independent transient state, bounded to eight
  resources and 30 seconds idle time. Final bodies clear only that resource's draft.
  Reconnect, resource change and encryption/correction transitions revoke sharing.
- Outgoing text uses NFC and LF preprocessing before diffing. An incoming RTT
  event can establish implicit capability, but cannot enable outgoing sharing.

## Independent implementation test

The pinned published package **StanzaJS 12.22.1** supplies both its XEP-0301 XML
codec and its own `RTT.InputBuffer` / `RTT.DisplayBuffer`. No private project code
or credentials are involved. Two processes exchange serialized XMPP messages over
local stdio. The C++ driver uses the actual Iris stream parser (`parser.cpp`) and
the same ChatWidget class used by the native ChatDlg integration.

This is a protocol/component interoperability test, **not two logged-in clients**.
The driver does not instantiate PsiAccount, Iris Message or an XMPP connection.
The new native Message regression is supplied separately and remains unrun.

Validated on Windows x64, MSVC 19.44, Qt 6.4.3:

| Check | Result |
| --- | --- |
| Native ChatWidget policy checks | 15 passed |
| Independent StanzaJS / ChatWidget + Iris parser | 26 passed |
| Updated XML and Unicode codec | 43 passed |
| Complete Psi executable | Not built |
| Iris `message_rtt_test` | Added, not run |
| Real XMPP server + independent logged-in client | Not run |
| Current native integration on Qt 5 | Not run |

The independent test found that StanzaJS omits `seq` on `init` and `cancel`.
The receiver now ignores that field for those control events, as specified for
recipients in XEP-0301 section 4.3; its own sender still supplies it. Every text
edit still requires a valid 31-bit sequence. Three direct regression checks cover
unsequenced / ignored-sequence control messages. StanzaJS normalizes received
insertions to NFC; preprocessing before computing positions avoids divergence.

## Reproduce the component test

```sh
cmake -S tests/xep0301 -B build/rtt-native -DRTT_BUILD_QT_PROOF=ON -DQT_DEFAULT_MAJOR_VERSION=6 -DCMAKE_PREFIX_PATH=/path/to/Qt
cmake --build build/rtt-native --config Release
ctest --test-dir build/rtt-native -C Release --output-on-failure
cd tests/xep0301
npm ci --ignore-scripts
node interop.cjs /absolute/path/to/rtt_interop_driver
```

Initialize the pinned Iris submodule before configuring. On Windows, place Qt bin
on PATH and set QT_PLUGIN_PATH. The new targets were compiled directly with MSVC;
the CMake command has not yet been executed in this environment.

## Remaining validation

The machine repeatedly ran out of disk space during compilation. Cache purges
reclaimed some space; further deletion attempts were blocked by automatic approval
review, including generated SDK files. No such blocked deletions were performed.
At least 5 GB of free build space is requested for a complete application build
and its dependencies. The source remains on the local development branch.

After space is available: build Iris's new Message test, compile the complete Psi
client on supported Qt baselines, run the account routing/encryption regressions,
and exercise two separately authenticated test accounts over a standalone local
XMPP server (e.g. Prosody). Use StanzaJS as the independent client. Test discovery,
typing/editing, Unicode, commit/cancel, disconnect/reconnect, resource changes,
delayed/forwarded traffic, and encryption transitions. No private server is needed.

Sources:

- [XEP-0301 v1.0](https://xmpp.org/extensions/xep-0301.html)
- [StanzaJS source](https://github.com/legastero/stanza)
- [Published StanzaJS 12.22.1](https://www.npmjs.com/package/stanza/v/12.22.1)
- [Psi feature request #559](https://github.com/psi-im/psi/issues/559)
