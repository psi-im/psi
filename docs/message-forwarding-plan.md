# Manual message forwarding beyond text

This is a follow-up plan for [Psi #960](https://github.com/psi-im/psi/issues/960).
[Psi #1541](https://github.com/psi-im/psi/pull/1541) and [Iris #272](https://github.com/psi-im/iris/pull/272)
are the working text baseline. The steps below are proposed changes. Each step should
leave text forwarding usable and independently testable.

## Starting point

Start with step 1 in Psi. Use the Iris revision pinned by the current Psi checkout.
For a step that changes the Iris API, test both trees together, merge Iris first,
then pin its **merged** revision in Psi and rerun the affected suites. Follow each
repository's AGENTS.md. Keep the existing Qt 5.15 and Qt 6.4 baseline in Psi.

| Boundary | Where to start | Current behavior |
| --- | --- | --- |
| Selection | `src/widgets/MamChatWidget.cpp`, `plainMessage(row, true)` and `forwardMessageRequested` | Resolves a stable row key and reconstructs text through a text document. A file without text cannot be selected for forwarding. |
| Routing | `PsiChatDlg`, `GCMainDlg`, `PsiCon::invokeForwardMessage` | Resolves the public author and opens the contact picker. The source account and target account can differ. |
| Sending | `src/messageforward.h`, `PsiAccount::sendForwardedMessage` | Builds a new message per destination. Uses a structured quote only with advertised support and, if encrypted, a full-content provider. Otherwise sends one text body through the selected method. |
| Receiving | Iris `src/xmpp/xmpp-im/types.cpp` and `xmpp_forwarding.cpp` | `Message::fromStanza` calls `Forwarding::quotedMessage` for a single direct forward. `Forwarding::fromXml` is a separate transport path used by MAM and Carbons. |
| Rendering | `MessageView::setReplyMetadata`, `MamChatWidget::createItemWidget` | The `mamForwardedQuote` preview is independent of the outer comment and any real reply. |
| Storage | `src/historymessageextras.cpp`, `historysync.cpp`, `historyarchive.cpp` | The `urn:xmpp:forward:0` object contains a text projection with sender, original ID and optional timestamp. |

Read [native message actions](native-message-actions.md), [resident history](history-resident-store.md)
and [MAM integration](mam-history-integration.md) before changing row lifetimes.

## Rules that apply to every step

- Only the outer envelope determines the peer, security indicator, delivery state,
  notifications, edits, reactions and history identity. A quoted sender is a claim
  by the forwarder. Authenticating the outer message cannot prove authorship of the quote.
- Never dispatch quoted XML through subscribers, the encryption manager, PEP, Jingle
  or the normal incoming message pipeline. Do not activate an ID inside a different chat.
  Do not re-enable `ForwardingManager`. Preserve the independent MAM and Carbon paths.
- Keep `allowSensitiveExtensions` on live input and `fullContentAuthenticated` on
  decrypted archive input. Drop unauthenticated extensions after body-only decryption.
  Keep `Message::requiresFullContentEncryption()` and the account-level check.
- No silent downgrade. Decide the format per recipient and method, including the
  resource selected for capabilities. Never attach an unprotected extension beside
  an encrypted body. Never send a second plaintext copy of a structured quote.
- Treat forwarded data as untrusted on disk as well as on the wire. Put explicit
  bounds on text, variants, media count, nesting and decoded metadata. Reject invalid
  fields locally and preserve an independent outer comment. Do not recursively expand quotes.
- Keep direct authors at bare JID where appropriate. In a room or a private room
  conversation preserve the room/nick boundary. Never fill gaps with a real JID,
  private roster alias, original recipient, local path or another account's identity.
  Do not claim a preserved digital signature after rewriting content.

## 1. Preserve the selected revision and protect private sources

**First PR, Psi only.** Add failing tests before changing the signal. Use a text
message with whitespace and emoji, a redacted message, an edited row, a file with a
caption and a protected URL sent to an unencrypted destination.

| First regression | Expected result |
| --- | --- |
| `tests/mamchat/MamChatWidgetTest.cpp` — edit or retract after opening the picker | A stale selection never sends the old revision. A retraction removes the offer. |
| `tests/mamhistory/ChatReplyTest.cpp` — same text in two different conversations | The forward uses the selected author and timestamp, with a fresh outer ID and no navigable inner reference. |
| `tests/mamhistory/HistorySyncTest.cpp` — evict an edited, decrypted row and load it offline | The same revision reappears without a new server request or second decryption. |
| `tests/account/messagereceipt.cpp` — manually quoted text with an inner receipt request | No receipt, encryption preference change or automatic relay is triggered by the quoted content. |
| `tests/filesharing` — protected source in a caption or a nested quote | A plain destination receives neither a stanza nor a key. A rejected send leaves the existing draft untouched. |

1. Introduce a small value type for the forwardable content. Keep source account,
   stable row key, revision, author, time, text and optional media references as
   distinct fields. Separate local lookup data from the subset allowed on the wire.
   Store any extra source data in `MessageView::Payload` so eviction releases it.
   Avoid retaining a whole stanza, DOM tree, raw file pointer or attachment bytes.
2. Populate it from the displayed revision in `ChatDlg`, `GCMainDlg` and
   `nativeHistoryMessage`. Capture text before visual styling and generated media
   markup. A plugin may redact or replace content. In that case use only the
   approved visible text or refuse the action. Never restore hidden content from disk.
   Keep literal `/me`, whitespace and ordinary URLs intact.
3. Resolve the row again at activation and before committing the send. For an evicted
   row use `restorePayloadBatch` and `installNativeHistoryPayloadLoader` with
   `EDB::HistoryResolution::ExactRevision`. Use `committedRevisionId` or the resolved
   `revisionEventId`. The root history ID is for positioning. Check generation,
   row key, revision, payload fingerprint and retraction/deletion state after each
   asynchronous step. Release pins on cancellation. If changed, show the new
   preview and require a fresh selection. Do not fetch MAM or decrypt again.
4. Pass the value through `forwardMessageRequested` and the existing picker.
   Give each recipient an independent outgoing message and ID. Keep the destination
   draft untouched. Recheck the account, recipient and encryption policy after
   trust prompts. Preserve local echo only after a successful send.
5. Guard both the source and the composed quote against protected file URLs,
   embedded keys and private publication identifiers. Reuse the detection behind
   `MessageFileShares::requiresEncryption`. Checking an empty outer body alone
   cannot detect a secret in quoted text. Until step 5 can re-share it, block a
   protected attachment instead of exposing its source or silently losing it.
   Apply the same checks to alternate languages and formatted text.
6. Respect session-only and no-store history policy. As a conservative UI policy,
   disable forwarding for explicit no-copy content and explain why. Keep the
   distinction between a storage hint and authorization to redistribute content.

**Exit test.** The same selected revision produces the same text before and after
eviction. A plugin redaction, nick reuse, deletion, retraction or change of account
during selection cannot expose the old content. Two targets with different methods
receive separate, correctly protected messages.

## 2. Extend the passive Iris codec and the history format together

1. Keep message-only direct forwarding. Accept one direct `jabber:client` message
   and at most one valid delayed-delivery timestamp. Cover duplicate delays,
   invalid namespaces, IQ, presence, hidden descendants and recursive wrappers.
   Validate on read and explicitly project safe fields on write. Audit callers
   before changing `Forwarding::toXml` because transport code also uses `Forwarding`.
2. Add a read-only body map alongside `Message::subjectMap()`. The convenience
   `body(lang)` fallback cannot enumerate language variants. Preserve sanitized
   language tags, inherited language, optional subject and the unstyled flag.
   Define one deterministic selection function for display, plain fallback and
   notifications. Prefer exact user language, base language, default, then the
   first nonempty alternative. Do not lose a valid translation to an empty default.
3. Replace the body-only eligibility check in `MessageForward::hasQuote` with a
   predicate for supported visible content. Use the same predicate in intake,
   chat, room, notifications, local history, replay and no-store filtering.
   Require a useful text representation before taking any text-only route.
4. Extend `HistoryMessageExtras::encode/restore` with optional versioned fields
   under the existing forward object. Keep the scalar body as an old-reader
   fallback. Read earlier text-only rows, ignore unknown fields, and never
   reconstruct missing content by replaying raw untrusted XML. Keep the
   projection atomic when `HistoryArchive::storePage` replaces an entry.
5. Check `matchingLocalPlaintext`, recent chats, `historymessagestate.cpp`,
   `edbsqlite.cpp`, equality and `historyTextHash` for textless quotes. Include
   stable content in the fingerprint, excluding translated labels and theme HTML.
   Keep ciphertext matching scoped to the outer revision and account.

**Exit test.** Round-trip variants, timestamps and missing fields through XML,
SQLite, eviction and offline MAM replay. Inject a forged quote outside a body-only
encrypted payload. Only authenticated content may survive. Repeat through sent
and received Carbons and assert exactly one row and no state in the next stanza.

## 3. Formatting and replies

- Preserve [XEP-0393](https://xmpp.org/extensions/xep-0393.html) source text and
  the sender's unstyled preference first. For existing XHTML-IM content use a
  small allowlist of inert formatting, such as emphasis, strong text, line breaks
  and code. Keep a plain alternative. Reject scripts, CSS, event attributes,
  resource loads, images and active links. Do not feed raw HTML to the preview.
  [XHTML-IM](https://xmpp.org/extensions/xep-0071.html) is deprecated.
- Use `messageReplyBody` and validated [XEP-0428](https://xmpp.org/extensions/xep-0428.html)
  ranges for [XEP-0461](https://xmpp.org/extensions/xep-0461.html). Keep an
  explicitly included excerpt once, as inert text, only when visible to the
  sender in the forward preview. Keep literal user-authored quotes. Never export
  text recovered only through `resolveReply` or an addressable reply ID.
- Flatten a previously forwarded quote once with a bounded attribution. Keep an
  optional outer comment separate. Preserve copy behavior across Classic, Modern
  and Bubble. A plain fallback must be readable without a plugin.

**Exit test.** Exercise UTF-16 surrogate pairs, combining marks, different language
ranges, missing reply targets, hostile markup, code blocks, disabled styling and
a real outer reply alongside a quote. No navigation, network request or duplicate text.

## 4. Render attachment metadata without starting a transfer

- Normalize [SFS](https://xmpp.org/extensions/xep-0447.html),
  [SIMS](https://xmpp.org/extensions/xep-0385.html) and existing OOB announcements
  through the logic in `MessageFileShares::collect` and `forDisplay`. Share parsing
  helpers with Iris where needed. Keep a passive descriptor separate from live
  `FileSharingItem` objects. Deduplicate alternative descriptions of the same file
  while retaining order and correctly paired captions.
- Preserve display name, MIME type, size, dimensions, duration and bounded voice
  amplitudes where available. Keep a plain summary for a file with no caption.
  Treat `previewOnly` URLs as text. Honor `manualFetch`. Never generate previews
  or contact an original publisher merely because a forwarded card is visible.
- Show a noninteractive summary for unavailable sources. A metadata-only card
  must not imply that the recipient can download it. Leave actual file sending
  disabled until the next step can provide a usable source.

**Exit test.** A gallery, a captionless document, voice and video survive restart.
Repeated SIMS/SFS descriptions produce one card per file. Opening, scrolling,
copying and replaying those rows trigger zero network requests.

## 5. Give the new recipient access to an attachment

Implement public files first, then protected files as a separate review. Use a
third account as the recipient so an existing authorization cannot mask a defect.

**Current scope.** One message can contain several unencrypted files with
known sizes and SHA-256 digests. Confirm downloads and the list of direct
recipients before uploading. Publish each verified file once per sending
account within this operation. Send one complete message per recipient with
one caption, using that recipient's capabilities. Each large upload requires
a separate external destination.

A failed upload blocks the remaining recipients on that sending account for
this attempt. Other accounts can proceed. Retry keeps successful uploads and
skips recipients already submitted to the XMPP client. Submission does not
confirm delivery. Cancel stops outstanding work without retracting messages,
deleting saved files or removing earlier publications.

The Prosody `--forward` runs require a fresh
`user03@localhost` account in addition to the two GUI accounts. The legacy run
uses a cached image and the OMEMO 2 run disables automatic download. Both file
transfers occur in the plaintext phase before the encrypted text checks.

Files larger than half the cache require a new destination outside the cache.
The download streams into a private directory on the selected volume. A local
source is copied there instead. Psi verifies the size and digests before the
HTTP upload and renames the verified copy to the selected name before sending.
Cancellation discards staging data. A destination created during the upload
prevents delivery. The recipient sees only the original approved name.

To exercise the boundary with real clients, run the same Prosody fixture with
`--forward-large --profile omemo2` instead of `--forward --profile omemo2`.
Set `http_file_share_size_limit = 150000000` on the disposable upload component.
On slow test systems set `network_default_read_size = 131072` globally in the
disposable Prosody config to reduce the number of socket reads.
The fixture uses a 128 MiB + 1 byte file, checks both the recipient download
and the selected local file, and verifies cleanup and filename isolation.

1. Extract common publication setup from `PsiChatDlg::shareFiles` and
   `GCMainDlg::shareFiles`. Reuse `FileShareDlg::finish`, `FileSharingItem::publish`
   and account encryption routing. Keep the forward preview independent of the
   composer's draft. Show the actual list and any unavailable items before sending.
2. Resolve files by source account and stable identity. Check local availability
   and verify size and hashes where available. Reuse verified local bytes first.
   For a missing source, offer an explicit download using the existing manager.
   Stream data and honor `reserveDownload`, concurrent reservations, the half-cache
   threshold, unknown sizes and save-outside-cache choices. Temporary downloads
   belong in the Psi cache. Release resources on every error and cancellation.
3. Reuse a remote URL only when explicitly known to be public, still usable and
   intended for redistribution. Treat signed, private, expiring and unknown URLs
   as restricted. Otherwise publish from verified bytes in the destination
   account. Create a fresh item with approved metadata. Avoid inheriting source
   URIs, temporary paths, thumbnails, keys or Jingle authorizations.
4. For protected material create a fresh encrypted publication and recipient
   authorization. Reuse existing [XEP-0448](https://xmpp.org/extensions/xep-0448.html)
   and legacy provider paths. Never send keys in an unencrypted body or quote.
   Never downgrade automatically on upload failure. If a provider supports only
   bodies, use its established protected file fallback or report unsupported.
5. Keep the usable new publication in the normal destination file-sharing path.
   The quoted origin stays inert. Include the caption and attribution once and
   deduplicate the attachment card. Test the exact stanza shape against a second
   implementation before treating nested file sources as interoperable.
6. Recheck destination, account lifetime, selected method, trust and source
   revision before publishing and again before sending. Handle disconnect,
   cancellation, unavailable Jingle peers, partial success and retry per target.
   Do not resend successful destinations or delete the original publication.
   MUC **sources** are in scope. Adding a new room destination to the picker
   requires an explicit room delivery policy and is a separate decision.

**Exit test.** A recipient without prior access downloads matching bytes. A fresh
protected share has independent key material. The test server sees no protected
caption, filename, source URL, key or private Jingle identifier outside encryption.
Use synthetic markers and report only pass/fail. Check dispatch, transfer failure,
cancellation and cleanup with HTTP upload, Jingle-only and mixed-device contacts.

## 6. Optional location support

Treat location as sensitive. Confirm a real direct-message representation in
Psi and the peer first. [XEP-0080](https://xmpp.org/extensions/xep-0080.html)
also describes presence-related PEP events. Do not turn these events into chat
messages or re-publish the sender's current location. If supported, display a
static label and validated finite coordinates within geographic bounds. Require
explicit inclusion before forwarding. No map fetch, tracking update or silent
coordinate fallback. Otherwise defer this step and document the limitation.

## Validation and completion

Use the build directories for the corresponding projects. Build the named test
targets first. CTest cannot run a target omitted from an explicit CI build list.

| Suite | Checks to run |
| --- | --- |
| Iris `tests/message` | `message_forwarding`, `message_carbons`, `message_encryptionstream`, `message_replies`, `message_styling`, `message_simsfallback` and OMEMO tests when enabled. Register any new target in both message workflows. |
| Psi account and native chat | `account_message_receipt`, `mam_chat_widget`, `mam_message_styling`. Cover direct chat, private MUC, anonymous room, multiple targets and sender echo. |
| Psi history | `chat_reply`, `history_archive`, `history_sync`. Include pending sends, disabled history, old projections, edit/retraction and cache eviction. |
| Psi sharing | `filesharing_message_file_shares`, `filesharing_sims_history`, `filesharing_publication`, `filesharing_publications` and `filesharing_download_policy`. See [chat media](chat-media-api.md) and [shared media cache](shared-media-chunk-cache.md). |
| Live integration | Extend `tests/serverless/gui_driver.cpp`, `omemo_prosody.py` and `omemo-modules/mod_omemo_ui_test.lua`. Retain the existing `--forward` cases and the real menu, JID picker, sender and recipient indicators, format and wire checks. |

Run plaintext with and without advertised support, Legacy OMEMO, OMEMO 2 and
mixed-capability recipients. Include one body-only and one full-content route
in the same selection. Verify safe failure when capabilities or trust change.
Keep the existing OTR and OpenPGP suites green. Do not infer support for other
providers from an OMEMO result.

Review [XEP-0297 sections 3–4 and 7](https://xmpp.org/extensions/xep-0297.html),
[delayed delivery](https://xmpp.org/extensions/xep-0203.html) and
[processing hints](https://xmpp.org/extensions/xep-0334.html) before changing
wire behavior. Keep a short list of supported and deliberately omitted payloads.
Update `psi.doap`, Iris `iris.doap` and `docs/xep-audit.md` against actual test
evidence. Assess each project separately. Ignoring standalone IQ and presence
is expected. Psi handles file re-publication as a separate feature.
XEP-0297 is complete for the client message profile. Psi advertises support,
checks recipient capabilities and displays the untrusted quote separately from
the outer message. Section 3 recommends retaining relevant child elements.
Track file publication and location support separately. Keep unsupported
actions disabled when sending would silently discard the selected content.
