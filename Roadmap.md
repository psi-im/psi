# RC: avoid optional MUC join traffic

- [x] Separate Iris caps observation from discovery (iris#220).
- [x] Defer optional requests until available self-presence status 110.
- [x] Resolve visible roster/chat avatars via the existing hash cache; preserve unbound MUC blobs.
- [x] Pace visible metadata requests and recheck visibility before sending queued vCard IQs.
- [ ] Audit account/room lifecycle, nick reuse, pending requests and feature-dependent explicit discovery.
- [x] Add actual outgoing IQ diagnostics and a 64-occupant Prosody regression for initial roster, viewport scrolling, repeated caps and disabled icons.
- [ ] Verify the runtime regression on CI and extend it to cached reconnect and delayed replies.
- [ ] Update Iris release/API floor after validation and explicit release approval.

- [x] All five platform builds and XEP-0490 passed on 47f6a1c.
- [x] Disabled metadata runtime: 66 occupants, zero optional occupant IQs.
- [x] Correct log parser: remove Qt source-location suffix, not part of the nickname.
- [ ] Re-run enabled viewport traffic and scroll assertions; retain exact narrow CI trigger allowlist.

## RC membership and history measurements

- [x] Reuse the real Psi/Prosody runtime and existing Qt probe.
- [x] Inject silent loss of membership on the disposable server; verify rejoin and message delivery.
- [x] Measure RSS/PSS/private memory after 20, 250, 1000 and 2500 live messages in a separate client process.
- [x] Confirm real membership recovery and history measurement: run 48300055985, both scenarios passed.
- [x] Record the exact narrow fixture trigger in the CI contract (ordinary changes remain opt-in).
- [x] All eight workflows passed on 5b2b405, including encryption runtime.
- [ ] Record measurements and scope in #1187 / #948 / #1126; #942 forced-removal scenario is distinct.
- [ ] Decide narrowly scoped release-safe mitigation if measurements justify one.
- No changes to production ping timing or history retention policy.
- [x] Baseline private memory: 68284 KiB (20 messages), 94128 KiB (2500); 9–11 widgets.
- [x] Run 48329485502: three clear/refill cycles of 2500 messages and confirmed room destruction passed.
  Private KiB: baseline 68324, loaded 94648, cleared/refilled 93436/95444, 95444/95500, 95500/95504; destroyed 92696.
  No substantial per-cycle accumulation; allocator reuse is consistent with measurements, not proof of absence of leaks.
- [x] Combined MUC traffic test passed (66 occupants, disabled 0 requests, enabled 14); silent membership recovery passed.
- [ ] XEP-0490 intermittently timed out waiting for the first room SID publication despite an active rendered message.
  Re-evaluate on concrete row materialization and local history completion; log publication gates and PEP failures.
- [ ] Separately measure repeated room reopen/destruction and live heap allocations before choosing an eviction policy.

## RC forced MUC removal (#942)

- [x] #1230 merged: XEP-0490 and both RC runtime scenarios passed in run 48335075017; macOS job cancelled, exception approved by maintainer.
- [x] Extend real Prosody fixture with ordinary XEP-0045 kick (role none), not silent removal.
- [x] Exercise normal Join dialog via the application's XMPP URI handler, both with the old dialog retained and after destroying it; verify composer and new live message.
- [x] Both rejoin paths passed in run 48340169224; #1232 merged at fc89d30.
- [ ] Fix only reproduced failures; do not auto-rejoin administrative kicks or bans.

## RC history residency attribution (#1126)

- [x] Existing widget virtualization is bounded; payloads are retained in MamHistorySource::rows_ together with source aliases, archive coordinates and protocol projections.
- [x] Add integration-only snapshots of actual container sizes, UTF-16 text units and process allocator usage at existing settled measurement checkpoints.
- [x] Run 48364524486 passed. At 2500 messages: 2500 rows, keys, positions, known indexes and each row-ID set; 2501 unread suffix entries; search/height/protocol caches and archive rank indexes empty. Process allocator in-use bytes 13517440 (20), 35977568 (2500), 16799088 (clear), 38111088/38114768/38085664 (refills). No substantial repeated-cycle growth; remaining attribution is process-wide, not per-model heap profiling.
- [ ] Select a narrowly scoped retention mitigation; do not silently discard persistent or no-store history, alter logical archive ranks, or add a parallel cache.
- [ ] Verify navigation, unread markers, revisions, reactions, theme rebuild and media access before enabling any message eviction.
- [x] First diagnostic run 48343071012 aborted at the first model snapshot. The likely cause is a compile definition passed via CMAKE_CXX_FLAGS rather than the directory definitions consumed by AUTOMOC. Use a default-off CMake option, explicitly verify the generated moc and print the Psi log on runtime failure. Generated moc check and all runtime scenarios passed in run 48364524486; macOS job cancelled.

## RC durable live history identity (#1126)

- [x] Existing asynchronous EDB ResolveBatch can restore committed event IDs and resolved revisions without MAM.
- [x] Preserve the exact local event ID from insert or proven duplicate match through the existing append completion path; do not expose rolled-back or suppressed IDs.
- [x] Extend existing SQL worker regressions for distinct id-less deliveries, duplicate room delivery, rollback, suppression and restore by committed ID.
- [ ] CI validation (including the worker suite); no new persistence, no schema change.
- [ ] Connect committed identity to exact live timeline delivery (including id-less messages, revisions, pending callbacks and cleared/reopened views). Do not infer identity from equal text/timestamp or stanza IDs alone.
- [ ] Only then evict recoverable message payloads outside latest-100/materialized/pinned set and implement bounded reload demand through the existing EDB boundary. No payload eviction in this PR.
- [x] Connect actual MUC MessageEvent commit to the returned stable timeline row key; no global pending-ID map, no text/timestamp lookup. Reject callbacks from a cleared timeline generation and preserve established IDs across revisions.
- [ ] Validate MUC acknowledgement in CI; direct-chat delayed delivery and outgoing local echo correlation still need their own coverage.
- [ ] Do not treat a known root ID as proof that a newer unsaved revision is durable. Latest-payload durability and no-store policy are separate from identity.
- [x] Reuse the same native history acknowledgement adapter for MUC and direct incoming/queued chat deliveries. Preserve the exact MessageEvent only while existing initial preload holds its MessageView; consume already committed and pending acknowledgements alike. Do not track outgoing multi-recipient logs on a shared event.
- [ ] Direct-chat outgoing local echo, latest revision durability, and runtime coverage of live acknowledgements before enabling eviction.
- [x] Pass a process-local acknowledgement from the composed direct-chat echo through the existing send pipeline, async encryption/retry callbacks and legacy GPG completion. Attach only single-recipient records, settle failed/disabled logging without a durable ID. No global pending map and no persisted token.
- [ ] Validate direct outgoing (plaintext, encrypted, trust retry, GPG) and actual MUC/direct acknowledgement runtime; verify latest projection durability before payload eviction.
- [x] Add per-row revision token and committed revision event ID. Install a token only for new/replaced payloads, transfer it when correction rows coalesce, reject late/stale confirmations, and preserve revision time independently of original position. Stored archive projections with an EDB ID carry their own committed revision ID.
- [x] Add regression for out-of-order edit confirmations, an unsaved new correction, failed persistence and stale replay.
- [ ] The committed revision ID is a persistence prerequisite, not permission to evict the complete presentation: verify restoration of plugin-transformed content, reply/media, protocol state and no-store semantics. No payload eviction yet.

## RC payload residency and asynchronous restoration (#1126)

- [x] Evict committed message body/reply presentation outside the latest 100, materialized/visible, selected and transiently pinned rows. Keep logical row identity, measured geometry, protocol metadata and non-owning media references.
- [x] Reuse EDB ResolveBatch through native history projection for bounded 40-ID hydration; reject stale generation/revision and mismatched message identity. Known evicted rows never trigger an archive request.
- [x] Scan evicted search rows in bounded batches and asynchronously restore selected rows before copying. Preserve reply navigation to known evicted rows.
- [x] Add widget regression for resident limit, preserved logical count, async search and scroll restoration.
- [ ] Full CI / live 10k measurement, no-store retention policy, reply target prefetch, projection equality for plugins and edited rows, and bounding remaining identity/protocol metadata. This patch deliberately retains uncommitted bodies and does not claim constant total history metadata memory.
- [x] Explicit session-only policy travels separately from a failed append. Drop old unrecoverable rows only when local logging/no-store policy authorizes it; never write a hidden cache, never discard a failed/pending append. Remove dropped aliases and unreferenced protocol targets.
- [x] Remove duplicate key set; dense timelines no longer allocate position/inverse-position collections. Append dense live rows incrementally. Hydrate visible reply targets and keep viewport restoration pins until list synchronization.
- [ ] Remaining work: sparse stored identity/rank and protocol-state retention must be bounded without breaking deduplication or losing reactions. Test runtime and edge cases before merging.

## RC bounded derived history caches (#1126, first implementation step)

- [x] Limit derived plain text to a 2 MiB charged LRU budget; oversized entries are searched without retention. Existing edit/retraction/clear invalidation remains.
- [x] Limit supplemental measured-height hints to 512 entries, retaining the existing visible-sample fallback and LongListWidget geometry ownership.
- [x] Add a regression for budget exhaustion, recomputing evicted text, oversized entries, and clearing.
- [ ] Validate Qt5/Qt6 widget regressions and real runtime; budgets are initial engineering defaults, not user-configurable settings.
- [ ] Main retention: latest 100 messages plus materialized and short-lived pinned payloads. Do not remove Row entries blindly: rebuild() currently projects only resident rows; eviction needs stable lightweight identities, unavailable ranges, and asynchronous EDB restoration through existing dialog/EDB boundaries.
- [ ] Identify durable EDB acknowledgements for live rows and range restoration without MAM, no-store behavior, unread/revision/reply/media consumers, and bound identity/protocol indexes. No payload eviction in this first step.

## Combined RC retention validation

- [x] Integrate the already-green #1235 cache changes into the retention branch (not master) to run the complete scenario together.
- [x] Extend real Prosody runtime memory fixture to 10,000 messages with explicit MUC persistence, assert bounded resident count and committed rows, seek to the first evicted message and observe restored text.
- [x] Run an independent 10,000-message session-only scenario and assert no room events written to EDB.
- [ ] CI and actual memory figures pending. Stored rows still carry linear compact identity/protocol metadata; sparse archive rank and protocol-state compaction remains a separate outstanding acceptance criterion, not a claim of a complete constant-memory implementation.
