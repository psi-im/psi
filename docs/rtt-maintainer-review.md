# RTT maintainer review follow-up

This follow-up addresses the seven points in [Iris review #207](https://github.com/psi-im/iris/pull/207#issuecomment-7459145261)
and its [clarification](https://github.com/psi-im/iris/pull/207#issuecomment-7459164053).
The linked application change is [Psi #1208](https://github.com/psi-im/psi/pull/1208).

## Changes and evidence

| Review concern | Change | Regression evidence |
| --- | --- | --- |
| DOM lifetime and public API | `Message` stores an optional typed `Rtt::Packet`; callers set event, sequence, actions and optional ID. XML exists only at the stanza boundary. | Destroy the source document and stanza before reading and serializing the retained message; check explicit sharing and independent setter inputs. |
| Protocol ownership | Iris owns RTT values, edits, Unicode positions, sequence recovery, diff generation and playback scheduling. Psi retains consent, resource selection, editor integration and rendering. | Iris `message_rttcore`; Psi tests link the same Iris implementation. |
| XML reader duplication | The incremental stream parser and decrypted-document reader share `XmlStreamDom` construction and text handling. Psi has no separate reader. | Whitespace-only inserts, namespaces used by QName attribute values, escaped characters, restricted XML rejection and supported Qt component builds. |
| Encryption policy | A generic, sticky `EncryptionContext::requireFullContent` and `EncryptionMethod::FullContent` capability enforce the requirement at the common session boundary. The OMEMO backend honors the requirement without RTT-specific sender branches. | An ordinary non-RTT body with the requirement cannot fall back to legacy; ordinary legacy bodies still work without it. A per-operation context cannot downgrade the session requirement, and an incapable backend is never called. |
| Authenticated receive boundary | Receive metadata explicitly distinguishes authenticated full content from body-only decryption. Legacy and protocol-only delivery remove outer RTT; OMEMO 2 restores authenticated SCE content. | In both directions, encrypt sequence 7 with private text, inject outer sequence 999 with `FORGED OUTER TEXT`, then assert only the authenticated sequence/text arrive. Also decrypt a legitimate legacy body with forged outer RTT and assert the body survives but RTT does not. |
| Carbons hint visibility | `urn:xmpp:carbons:2/private` remains outside SCE with server-processed hints. | Inspect the actual encrypted stanza for server-visible private/no-store elements and absence of plaintext RTT. |
| Maintainability and validation | Extract ordinary implementation files, remove the duplicate Psi protocol and parser, and use the existing message/OMEMO regression targets. | Run message, encryption, receipt, MUC/MAM and RTT suites, plus Qt 5.15.2 and Qt 6.4.3 component checks. |

The optional OMEMO-C include-path quoting remains in this branch because its
dependency build must work under paths containing spaces. It does not change the
wire protocol or cryptographic policy.

## Validation scope

Windows x64, MSVC 19.44, Qt 6.12.0: the full native Psi build succeeds.
The final rebuild and selected regression run report **34 passed, 0 failed,
0 skipped** (11.63 seconds), including the newly compiled downgrade/capability,
stream-namespace and DTLS-fixture regressions.

The initial selected regression run reported **33 passed / 34 tests**, with
`omemo_dtls` aborting during the deliberately tampered-fingerprint scenario.
The same abort is reproduced on a clean, unchanged upstream checkout at
`a4ab02d3abca068afc832d2274afcfa5916cfbcf`. Transport authentication has already
rejected the session when the queued incoming-session notification reaches the
fixture; attempting to select encryption on that finished session causes the
fixture assertion. The fixture now permits early rejection only in its explicit
tampering case, and additionally checks zero session accepts and that the
initiator finishes. Existing no-data/no-fallback assertions remain in place.
No production DTLS behavior is weakened or changed.

Qt 5.15.2 and Qt 6.4.3 each pass 20,060 protocol checks, 43 XML checks,
58 widget-policy/asynchronous-delivery checks, 10 two-peer component checks and
31 StanzaJS component interoperability checks.

The encryption regression uses the actual Iris encryption manager, OMEMO backend,
SCE restoration and normal `Client::messageReceived` delivery. Its two endpoints
are controlled fixtures; they are not an independent client implementation.

Qt 5.15.2 and Qt 6.4.3 checks compile and run the actual shared protocol, XML,
widget-policy and component interoperability code. They are not complete Psi
builds on those versions. The full native Windows build uses Qt 6.12.0.

The StanzaJS component test uses an independent XML implementation and the real
Iris stream parser over local stdio. The earlier live Psi/StanzaJS/Prosody run is
recorded in [integration history](../tools/xep0301/INTEGRATION.md). That historical
run does not constitute a fresh independent encrypted-RTT test of this follow-up.

Passing these checks is evidence for the specified behavior. It is not an audit
or a substitute for maintainer review and independent encrypted interoperability
testing. This work does not change TeleTypTel.

## Reproducing the focused checks

Use the normal Psi dependency setup, with native OMEMO 2 available, and configure
`BUILD_TESTING=ON` and `IRIS_BUILD_TESTS=ON`. In the configured Psi checkout:

```sh
cmake --build build --target psi message_rtt_test message_rttcore_test message_xmlwhitespace_test message_rttomemo_test omemo_dtls_test rtt_widget_test
ctest --test-dir build --output-on-failure -R '^(message_rtt|message_rttcore|message_xmlwhitespace|message_rttomemo|omemo_dtls|rtt_widget)$'
```

Use the appropriate configuration argument for multi-configuration generators.
Inspect the encrypted test's result: a build without OMEMO 2 returns CTest skip
code 77 and is not evidence that the encrypted scenario passed. No production
accounts or TeleTypTel infrastructure are needed for these fixtures.

## Protocol references

- [XEP-0301, security considerations](https://xmpp.org/extensions/xep-0301.html#security): draft content needs protection in addition to the final body.
- [XEP-0420, Stanza Content Encryption](https://xmpp.org/extensions/xep-0420.html): use the existing authenticated content envelope rather than treating outer XML as authenticated.
- [XEP-0280, Message Carbons](https://xmpp.org/extensions/xep-0280.html): the server must be able to see the private hint.

