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

## RC bounded derived history caches (#1126, first implementation step)

- [x] Limit derived plain text to a 2 MiB charged LRU budget; oversized entries are searched without retention. Existing edit/retraction/clear invalidation remains.
- [x] Limit supplemental measured-height hints to 512 entries, retaining the existing visible-sample fallback and LongListWidget geometry ownership.
- [x] Add a regression for budget exhaustion, recomputing evicted text, oversized entries, and clearing.
- [ ] Validate Qt5/Qt6 widget regressions and real runtime; budgets are initial engineering defaults, not user-configurable settings.
- [ ] Main retention: latest 100 messages plus materialized and short-lived pinned payloads. Do not remove Row entries blindly: rebuild() currently projects only resident rows; eviction needs stable lightweight identities, unavailable ranges, and asynchronous EDB restoration through existing dialog/EDB boundaries.
- [ ] Identify durable EDB acknowledgements for live rows and range restoration without MAM, no-store behavior, unread/revision/reply/media consumers, and bound identity/protocol indexes. No payload eviction in this first step.
