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
- [x] Retain recoverable row identities and geometry, while releasing reloadable payloads beyond the active part of the timeline. Session-only rows follow the local logging policy.
- [x] Exercise navigation, unread markers, revisions, reactions, theme rebuild, and media access in the native chat regressions.
- [x] First diagnostic run 48343071012 aborted at the first model snapshot. The likely cause is a compile definition passed via CMAKE_CXX_FLAGS rather than the directory definitions consumed by AUTOMOC. Use a default-off CMake option, explicitly verify the generated moc and print the Psi log on runtime failure. Generated moc check and all runtime scenarios passed in run 48364524486; macOS job cancelled.

## RC durable live history identity (#1126)

- [x] Existing asynchronous EDB ResolveBatch can restore committed event IDs and resolved revisions without MAM.
- [x] Preserve the exact local event ID from insert or proven duplicate match through the existing append completion path; do not expose rolled-back or suppressed IDs.
- [x] Extend existing SQL worker regressions for distinct id-less deliveries, duplicate room delivery, rollback, suppression and restore by committed ID.
- [ ] CI validation (including the worker suite); no new persistence, no schema change.
- [x] Connect committed identity to the exact live timeline delivery, including id-less messages, revisions and pending callbacks across clear and reopen.
- [x] Evict recoverable payloads outside the latest 100 messages, materialized views and transient pins. Reload them in bounded batches through the existing EDB boundary.
- [x] Connect actual MUC MessageEvent commit to the returned stable timeline row key; no global pending-ID map, no text/timestamp lookup. Reject callbacks from a cleared timeline generation and preserve established IDs across revisions.
- [ ] Validate MUC acknowledgement in CI; direct-chat delayed delivery and outgoing local echo correlation still need their own coverage.
- [ ] Do not treat a known root ID as proof that a newer unsaved revision is durable. Latest-payload durability and no-store policy are separate from identity.
- [x] Reuse the same native history acknowledgement adapter for MUC and direct incoming/queued chat deliveries. Preserve the exact MessageEvent only while existing initial preload holds its MessageView; consume already committed and pending acknowledgements alike. Do not track outgoing multi-recipient logs on a shared event.
- [x] Verify plaintext direct-chat local echo and live append acknowledgement, and exercise exact revision restoration in the worker and widget tests.
- [x] Pass a process-local acknowledgement from the composed direct-chat echo through the existing send pipeline, async encryption/retry callbacks and legacy GPG completion. Attach only single-recipient records, settle failed/disabled logging without a durable ID. No global pending map and no persisted token.
- [ ] Validate direct outgoing (plaintext, encrypted, trust retry, GPG) and actual MUC/direct acknowledgement runtime; verify latest projection durability before payload eviction.
- [x] Add per-row revision token and committed revision event ID. Install a token only for new/replaced payloads, transfer it when correction rows coalesce, reject late/stale confirmations, and preserve revision time independently of original position. Stored archive projections with an EDB ID carry their own committed revision ID.
- [x] Add regression for out-of-order edit confirmations, an unsaved new correction, failed persistence and stale replay.
- [x] Retain exceptional presentations whose committed revision cannot reproduce their content. Exercise reply and media projection, protocol state and no-store semantics in regressions.

## RC payload residency and asynchronous restoration (#1126)

- [x] Evict reloadable body, reply presentation, and attachment references outside the latest 100, materialized/visible and transiently pinned rows. Keep logical row identity, measured geometry and protocol metadata. Copy a selection in batches.
- [x] Reuse EDB ResolveBatch through native history projection for bounded 40-ID hydration; reject stale generation/revision and mismatched message identity. Known evicted rows never trigger an archive request.
- [x] Scan evicted search rows in bounded batches and asynchronously restore selected rows before copying. Preserve reply navigation to known evicted rows.
- [x] Add widget regression for resident limit, preserved logical count, async search and scroll restoration.
- [x] Complete the local 10,000-message measurement, no-store policy, reply target prefetch, and exact edit restoration. Keep bodies resident while persistence is pending or the stored projection differs from the displayed one.
- [x] Explicit session-only policy travels separately from a failed append. Drop old unrecoverable rows only when local logging/no-store policy authorizes it; never write a hidden cache, never discard a failed/pending append. Remove dropped aliases and unreferenced protocol targets.
- [x] Remove duplicate key set; dense timelines no longer allocate position/inverse-position collections. Append dense live rows incrementally. Hydrate visible reply targets and keep viewport restoration pins until list synchronization.
- [ ] Remaining work: sparse stored identity/rank and protocol-state retention must be bounded without breaking deduplication or losing reactions. Test runtime and edge cases before merging.

## RC bounded derived history caches (#1126, first implementation step)

- [x] Limit derived plain text to a 2 MiB charged LRU budget; oversized entries are searched without retention. Existing edit/retraction/clear invalidation remains.
- [x] Limit supplemental measured-height hints to 512 entries, retaining the existing visible-sample fallback and LongListWidget geometry ownership.
- [x] Add a regression for budget exhaustion, recomputing evicted text, oversized entries, and clearing.
- [x] Validate Qt 5 and Qt 6 widget regressions and real runtime with the cache budgets.
- [ ] Main retention: latest 100 messages plus materialized and short-lived pinned payloads. Do not remove Row entries blindly: rebuild() currently projects only resident rows; eviction needs stable lightweight identities, unavailable ranges, and asynchronous EDB restoration through existing dialog/EDB boundaries.
- [ ] Identify durable EDB acknowledgements for live rows and range restoration without MAM, no-store behavior, unread/revision/reply/media consumers, and bound identity/protocol indexes. No payload eviction in this first step.

## Combined RC retention validation

- [x] Integrate the already-green #1235 cache changes into the retention branch (not master) to run the complete scenario together.
- [x] Extend real Prosody runtime memory fixture to 10,000 messages with explicit MUC persistence, assert bounded resident count and committed rows, seek to the first evicted message and observe restored text.
- [x] Run an independent 10,000-message session-only scenario and assert no room events written to EDB.
- [x] Record matched baseline measurements, settled memory, and queue behavior below. A known persisted row has a compact identity and any associated protocol metadata.

## RC history write backlog and retained metadata (#1126, PR #1236)

- [x] Reproduced sustained append backlog on e38459ec using a copy of a 10,000-message history database. After the first 2,500-message refill, 11,761 rows were durable and the current timeline had received 1,758 acknowledgements. After the third refill and a further 40 seconds of polling, 17,101 of 17,500 rows were durable. The SQLite worker was executing the recursive revision query in `sqlite3_step()` during refill. Clear resets the timeline generation, while in-flight database writes still drain in order.
- [x] Used SQLite EXPLAIN QUERY PLAN to identify three growing operations. Revision traversal probed the sender prefix and visited unrelated revisions. Room matching could scan the contact's five-minute interval before checking the exact room-assigned ID. Live-to-archive matching filtered the contact's events before testing archive coverage. Use separate full revision-index probes, start room matching at the stanza identity index, and use the indexed revision identity for ordinary live-to-archive deduplication. Preserve the legacy local-row adoption query and the ciphertext identity path.
- [x] Keep append durability and FIFO barriers on the existing worker. Coalesce GUI dispatch, release serialized append requests after dispatch, route completions by request ID, and let a small acknowledgement token outlive the original stanza. The worker commits up to 24 appends per transaction and starts a 50 ms timer for a partial batch. Reads, standalone writes, and shutdown flush earlier appends.
- [x] Track the original row ID independently from the ID of its resident revision. Reload that exact revision asynchronously. Keep a presentation resident when plugin changes, variant language text, inherited reply fallback, or a differing duplicate projection prevent faithful restoration.
- [x] Separate disposable presentation data from compact row identity and protocol state. Store ordinary stanza and displayed IDs only once in the row, allocate extra aliases for merged deliveries, and keep sparse ranks on rows. Dense positions are implicit. Index candidate message IDs for live deduplication and reply lookup, extend the height index and unread counts at the live tail, and stream selection copying in bounded batches. Debounce load demand by operation and retire callbacks from cleared generations.
- [x] Capture delivery, commit queue, model, and allocator state at each checkpoint. Verify both normal drain and clear/close with a live write blocked on the fixture's SQLite writer slot. Check persisted rows on disk and count live handles, events, and acknowledgements after teardown.

### Matched local measurement

The same Qt 6 Debug configuration, 1 KiB message bodies, empty initial database, explicit MUC logging, Prosody MAM configuration, and settled checkpoints were used for the three executables. Values below are glibc `mallinfo2().uordblks` in bytes. The modified run used the indexed SQL and compact timeline with the original three-append batch threshold so the effect of the SQL and retention changes could be observed before changing batching.

| Durable messages | master 1931a5da | PR e38459ec | Indexed writes and compact timeline |
| ---: | ---: | ---: | ---: |
| 2,500 | 63,862,176 | 53,886,256 | 47,393,872 |
| 5,000 | 82,536,160 | 62,100,544 | 49,076,112 |
| 7,500 | 101,255,120 | 70,318,816 | 50,661,520 |
| 10,000 | 119,935,392 | 78,596,176 | 52,414,704 |

After the change, all three 2,500-message refills reached 100 resident payloads and zero pending appends, using 48,659,136 to 48,722,528 bytes of in-use heap. Cleared checkpoints used 44,814,864, 44,927,680, and 44,960,032 bytes. Closing during a blocked append left 42,602,352 bytes in-use after its commit and GUI completion. All cleared and closed checkpoints had zero live message events, EDB handles, and history acknowledgement tokens. Peak unfinished appends were 172. The local process also holds Qt caches, the fixed XML debug ring, SQLite pages, and allocator arenas. The measurements report free heap and mmap blocks separately from in-use heap and private mappings.

The inline row became 392 bytes from 520 bytes in this Qt 6 build. The growth from 7,500 to 10,000 durable rows was about 701 bytes of in-use heap per added row with unchanged mmap bytes and a fixed 100 resident bodies. This is an amortized process measurement. It includes row identities, candidate and key indexes, and container storage, while the model still retains one compact record per known message. The old EDB can also contain legacy MUC join replays without a server ID or non-indexed local deliveries. Preserve ambiguous deliveries and use the narrow indexed path where durable identity exists.

### Final transaction policy and load tests

The original implementation's three refills left 739, 1,497, and 2,217 delivered messages awaiting durable writes. Settled old-generation callbacks cannot confirm new-generation rows, so the visible acknowledgement count fell to 1,758, 1,000, and 280 while the worker continued to write. During the first refill it committed about 24 messages/s against 34 deliveries/s. The in-use heap after each old clear was 39,736,512, 53,902,208, and 63,489,056 bytes. The pending appends held EDB handles and full delivery objects across clears. A heaptrack run of the fixed 10,000-message clear/refill/close fixture counted 48.53 MB of tracked heap at peak. Its leading sites included the spell checker, Qt image resources, and SQLite. Heaptrack reported 330.25 kB still allocated at process exit, with GnuTLS and Qt among the leading sites.

With the 24-append policy, the MUC with MAM used 52,961,648 bytes of in-use heap at 10,000 messages and 100 resident payloads. The queue peaked at 180 outstanding appends. The three 2,500-message refills delivered about 43–60 messages/s under concurrent local tests, drained in 80–105 ms, and ended with 100 resident payloads each. In-use heap after each clear stayed within 18 KiB of 45,343,000 bytes. Closing while a write was blocked left 42,900,528 bytes in use, 19,088,336 bytes free in arenas, and 2,740,224 bytes in mmap blocks. The worker committed the in-flight write and the reopened room received and persisted the next message. Appends up to the third refill took 868 transactions, compared with 5,840 transactions at the old three-append threshold with the indexed SQL. These timings measure the local real-client fixture, including its delivery and sampling overhead.

In the 50,000-message MUC without MAM, 100 payloads were resident and the first evicted message was restored from EDB. The queue peaked at 149 outstanding appends, and the final 5,000-message block delivered about 124 messages/s. The last delivery snapshot saw 20 pending GUI completions, all retired within 278 ms. At that settled checkpoint the process used 67,122,208 bytes of arena allocations, 7,609,312 bytes free in arenas, and 39,174,144 bytes in mmap blocks. The incremental sum of in-use arena allocations and mmap space between 10,000 and 50,000 known rows was about 1,163 bytes per row, including container growth. The three subsequent refills drained in 150–209 ms. After close, the same metrics were 42,593,952, 33,313,120, and 2,740,224 bytes. Cleared and closed snapshots had zero EDB handles, message events, and history acknowledgements. The reopened room received and persisted sample 57,503. Four extra legacy replay rows had the same contents as earlier samples.

The 10,000-message session-only MUC retained 101 payloads, including a UI-held row, and wrote zero events for the room. The 10,000-message incoming direct session-only run and its outgoing composer message also wrote zero events for the peer. The paced persisted direct run restored its first payload, committed all 10,000 messages, and completed three 2,500-message refills with 100 resident payloads each. The checkpoint at 10,000 drained 384 backlog entries in 585 ms, with a peak of 603 outstanding. A separate direct close/reopen fixture confirmed both retiring the pending write and persisting an outgoing composer message. Test profiles disable sounds, passive popups and window flashing.

Qt 5.15.18 and Qt 6.10.2 each passed 18 native chat, history and widget test targets. SQLite archive, synchronization, chat reply, receipt and SIMS history regressions also passed. The real client passed indexed MAM navigation, remote reply, XEP-0490 displayed synchronization, silent MUC recovery and manual rejoin after removal. The 50,000-message and final 10,000-message MAM measurements predate a narrowly scoped compatibility correction for adopting unindexed legacy local rows. The finalized query was exercised by the complete archive suite and the cold/cached MAM fixtures.

- [ ] Resolve remaining projection exceptions if a reliable replay path becomes available. Keep failed appends and non-reproducible presentations resident. Informational rows and referenced protocol metadata still scale with the corresponding live or loaded events.
- [ ] Review the matched runs and local compatibility results before merging. Verify Qt 6.4 and encrypted outgoing, trust-retry and legacy GPG paths in a live setup. The historical CI status belongs to the original PR HEAD.
- [x] CI 48416376583: persisted MUC (10,000 + three refills) and both session-only scenarios passed. Direct persisted clear during blocked write reached 5,501/5,501 durable records, no queued work and no rows, but the first settled snapshot still counted one EDBHandle and one acknowledgement. Completion schedules DeferredDelete; the fixture must wait for actual retirement, not only drained SQL counters. Poll the existing bounded deadline for zero rows, handles, tokens and events after both regular and active clear/close. Missing counters remain a hard failure. No production behavior changed.
- [ ] Verify the corrected teardown fixture on CI; macOS workflow 48416376793 had a cancelled job with no available log.
- [ ] Maintainer accepted deferring further logical-history compaction beyond RC1; preserve the current bounded payload policy and document residual per-known-row metadata growth separately.
- [x] CI 48421983607: normal refills and active clear settled with zero handles, tokens and events in both persisted fixtures. Active close reached timeline=0 but the probe omitted the row counter; the strict polling introduced in db3d2ff therefore raised KeyError before checking retirement. Emit rows=0 when no timeline exists and explicitly check timeline presence/absence after clear/close. Ubuntu's unrelated serverless_ui heap-corruption failure passed on rerun; its underlying cause has not been established.
- [x] Rebase the complete branch, including the derived-cache merge, onto master 1ddb62a (Intel ordinary macOS CI; both architectures remain in release packaging).

## RC encrypted history regression coverage

- [x] Extend the existing first-contact GUI/Prosody fixture for both OMEMO wire profiles with 320 encrypted composer messages, exact SQLite persistence and a known evicted incoming anchor restored through EDB on both peers.
- [x] Reuse the existing compile-gated RC seek/diagnostic API and the existing server wire audit; no production change or separate build.
- [x] Validate the new scenario in CI; investigate any failing persistence/projection path before release.
- [x] Extend existing fixture with actual encrypted HTTP attachment transfer, receiver integrity/MIME and cancellation checks; avoid duplicating component tests.
- [x] Add bidirectional real HTTPS upload/download with disposable CA, cancelled file share/draft restore, correct encrypted caption, SFS MIME or legacy extension, ciphertext-only storage, and receiver cache byte equality. Reject visible file key material on the XMPP wire.
- [x] Validate the new real HTTPS/GUI fixture on CI; separate transport, persistence and widget failures using logs.
- [x] Add session-only encrypted history load and verify zero persisted test events after the shutdown barrier. Run persisted history, session-only and file scenarios independently with fresh profiles and Prosody, sharing one build.
- [x] Verify the three independent scenarios for each OMEMO profile in CI.
- [x] Initial Psi CI 48436883410: all platform builds, both session-only profiles and existing OTR/OpenPGP suites pass. Both persisted-history cases and the legacy attachment EDB lookup used an incorrect incoming direction (0); HistoryEventFactory encodes incoming as 2, outgoing as 1. Correct the test without weakening encryption assertions. OMEMO 2 file case also exits unexpectedly after upload; collect native debugger backtrace and process exit status before cleanup to diagnose separately.
- [x] Update Iris gitlink to merged #221 (e8a8353b) so the verified control-stanza fix is included in Psi's RC integration run.
- [x] Confirm persisted history and encrypted file cases in the next CI; diagnose any remaining native crash rather than guessing at production code.
- [x] CI 48444008338: corrected EDB assertions confirm both 320-message persisted-history/eviction cases, both session-only cases, Legacy HTTPS attachments and existing OTR/OpenPGP suites. OMEMO 2 HTTPS file exchange alone crashes in the GUI thread at EncryptionJob::~EncryptionJob (QtXml); GDB backtrace confirms it is not an upload timeout or EDB lookup error.
- [x] Test Iris #222 candidate with isolated owning DOM for SFS raw URL and opaque source subtrees. Existing file-sharing UI scenario remains unchanged; the Iris lifetime test covers the previously borrowed-node behavior separately.
- [x] CI 48501032086 confirmed all encrypted history, file and session-only cases pass with the SFS DOM ownership fix; all seven Psi workflows passed. Iris #222 merged after normal and sanitizer lifetime tests passed. Pin final Iris master squash commit 83b31da798347ccf679d9ab56b3ccae842a9a40e.

## RC1 dependency freeze and release preparation

- [x] Final encryption runtime 48506689373 and six master gate workflows passed on merged #1238; Iris master 83b31da7 passed live OMEMO and sanitizer checks.
- [x] Verify published QCA v3.5.0, JDNS v3.1.4 and PsiMedia v1.2.3 tags and required SDK assets against their exact locks.
- [x] Request Iris v1.6.6 and Plugins 1.6.3 release branches at the reviewed master commits; update the Plugins tag without changing source revisions.
- [x] Update DOAP for evidenced protocol subsets, record the actual published beta2 in AppStream, and prepare RC1 notes without inventing a publication date.
- [x] Apply final asset verification to the all-platform build-only run as well as publication.
- [ ] Verify published Iris/Plugins assets, final master gate, metadata checks and all-platform build-only run. Confirm legacy Windows package scope and obtain approval before creating the Psi RC1 release branch.
- [x] Iris v1.6.6 and Plugins 1.6.3 published at the locked SHAs; both macOS architectures remain in the release matrix. No Linux or Windows ARM64 package requested.
- [x] Dry run 48523137624 Windows package job failed before compilation: Invoke-Checked bound CMake -P to ambiguous PowerShell common parameters. Pass native arguments as explicit arrays at every call site, exercise real CMake version validation and argv/exit-code forwarding before ordinary MSVC builds, and trigger the existing Windows package smoke workflow on packaging PRs only.
- [ ] Verify targeted Windows ZIP/NSIS package and rerun unified dry run on the reviewed final source. Do not publish from the failed run.

## RC1 follow-up: AppImage runtime isolation

- [x] Build the locked QCA source as a private relocatable AppImage runtime; deploy matching providers and override inherited Qt/QCA lookup paths.
- [x] Include Wayland client graphics integrations and test bundled QCA discovery with hostile inherited paths.
- [ ] Verify AppImage packaging CI and startup on Kubuntu 26.04. The original intermittent first-start failure was not reproduced by the successful traces.
- [x] QCA relocation and extracted AppImage smoke checks passed in PR #1241; maintainer startup trace confirms bundled OpenSSL/Cyrus SASL providers and all four DTLS-SRTP profiles. EGL warning remains under investigation.
- [x] Pin published Plugins 1.6.4 (f95856d8d9f4f6d6602da6447a47126434e40fd6), including OpenPGP/OX Security settings and cached GnuPG availability, for the next RC; keep the RC1 tag immutable.
- [ ] Verify the new dependency lock, AppImage build and bundled plugin revision in CI; exercise OpenPGP/OX Security key management and real GnuPG operations on the packaged build.
- [ ] Investigate remaining EGL warning in a real Wayland session; packaging presence alone is not runtime validation.

## Shared encryption settings pages

- [x] Separate settings page identity from wire method identity without changing the provider ABI. Hide methods without settings rather than creating placeholder tabs.
- [x] Reconcile live pages, support optional Qt Apply/restore hooks and transfer a rebindable page's lifetime registration on account change.
- [ ] Integrate the reviewed inline OpenPGP plugin revision and verify the shared page, account switching, Apply/Cancel, plugin disable/re-enable and both wire protocols in packaged Psi.

- [x] Merge Psi #1243 and Plugins #181 after green CI. Request Plugins 1.6.5 release at 8458d1473248d292c2b09aa2995dacb5f77b0997.
- [x] Start a build-only AppImage using the exact merged plugin sources in parallel with official plugin packaging; verify the source manifest and presence of the OpenPGP plugin.
- [x] Plugins 1.6.5 packaging failed on the Windows runner (missing unzip). Plugins #182 replaced unzip with CMake archive extraction and passed all platform checks. Official Plugins 1.6.6 release published from 291321910a7d84cf972d60cf75b424c259503ce8; verified immutable tag and all four release assets.
- [x] Maintainer confirmed the locally built crypto settings UI is now correct.
- [ ] Verify all final Psi CI checks against Plugins 1.6.6, including released Windows/macOS binaries and AppImage source provenance. Remaining manual runtime checks: account switching and Apply/Cancel, both wire protocols, Wayland EGL.

- [x] Diagnose the stale About version: the PR-only AppImage wrapper forced 1.6_b2 despite newer sources. Derive the base version from the nearest reachable supported application tag, retaining exact PR source provenance and unchanged release publication rules.
- [ ] Verify the next PR AppImage reports 1.6_rc1 in its embedded version smoke test.

## Release version and generated export metadata

- [x] Remove both old root version filenames. Use the same `.archive-version` export-subst template as QCA and Iris; it stores no concrete version.
- [x] Resolve the nearest reachable application release tag, excluding SDK and malformed tags. Preserve development commit count and hash for ordinary Git builds.
- [x] Expand `.archive-version` in ordinary git archives, and stamp the selected version into the same metadata file in all-in-one source exports. Exported CMake builds read it without Git. Git-based Windows release packaging uses the validated explicit release version. An explicit new release request selects the candidate version before its tag is published; the release workflow still creates the immutable tag only after validation.
- [x] Fetch tag history for CI jobs that configure the application. Keep existing release tags and historical archive layout intact.
- [ ] Verify the tag selection, generated export metadata, file-only CMake tests and all packaging checks in CI.

- [x] Verify the actual git archive substitution with SDK tags and restore the Git Version configure diagnostic expected by the legacy Windows build profile.

- [x] Support offline shallow development checkouts using the requested 1.5.99 fallback with the available short Git hash and no invented commit count. Require exact version metadata for production. Accept an externally generated, ignored .version file (QCA/Iris convention). Add real shallow-clone and tagged-clone regressions.
- [x] Shallow-clone regressions passed in dependency-lock CI at 26c1139d3e19204c65c138be30d38734a5954430.
- [x] Pin published Plugins 1.6.6 in dependencies.lock.json for the final packaging run; preserve the existing RC1 release tag.
- [ ] Verify all packaging jobs at the updated lock.

## RC Windows packaging naming

- [x] Remove the obsolete BASIC label from Windows packaging artifacts and workflow names; align all artifact consumers.
- [x] Report the native chat renderer in BUILD-INFO and verify it consistently in smoke and publication checks.
- [x] Extend the dependency-lock contract for canonical artifact names; preserve legacy release-asset cleanup.
- [ ] Validate the Windows all-in-one packaging workflow and dependency-lock CI.

## RC: direct chat HTML stability

- [x] Share optional HTML presentation between live delivery and native history replay.
- [x] Keep plugin-adjusted content resident when it differs from stored content.
- [x] Add local QtTest coverage for text, rich text and presentation filters; include the target in MSVC CI.
- [ ] Verify the QtTest and Windows runtime results; obtain reporter confirmation.

## macOS CI tool provisioning

- [x] Replace Homebrew ccache installation with the pinned upstream universal Darwin binary, verifying SHA-256 and native architecture.
- [x] Reuse runner-provided Ninja and pkg-config; disable Homebrew auto-updates in the remaining dependency installation step.
- [x] Retain Intel-only ordinary macOS CI and release gates; avoid the congested ARM64 runner pool for routine checks. Both architectures remain in release packaging.
- [ ] Verify Intel CI and both native DMG profiles with prebuilt ccache; retain the existing OpenSSL 3 SDK and cache layout.
- [ ] Plan Intel release tooling migration before hosted Intel runners retire.

## Psi+ rolling version metadata

- [x] Share upstream release-tag selection and commit counting with the snapshot generator.
- [x] Read the authoritative `.version` line for assembled snapshots: version token for packaging, full line for UI and XMPP.
- [x] Cover legacy prereleases and future major/minor release tags with standalone CMake/Git regression tests.
- [ ] Validate CI and merge before deploying the corresponding snapshot generator update.

## RC interactive security table columns

- [x] Allow manual resizing of all columns in known keys, own devices, vCard security and OMEMO trust review.
- [x] Fit the first populated key snapshot; preserve user widths across device and trust updates.
- [x] Enable manual resizing in the core plugin settings list.
- [x] Add widget regression coverage for header dragging, long fingerprints, scrolling and refresh.
- [ ] Verify CI and manual settings UI behavior.

## RC chat selection auto-copy regression

- [x] Restore the existing auto-copy option for native private and group chats on non-Linux platforms.
- [x] Copy only the selected fragment on left mouse release; preserve native Linux selection, manual copy and whole-message selection.
- [x] Add native widget regression coverage for enabled/disabled, empty and programmatic selections.
- [ ] Validate widget CI and Windows runtime clipboard behavior.

- [x] Remove deferred clipboard callbacks: copy synchronously after each text widget's native mouse-release handler, including preview labels and code editors. Test immediate clipboard availability and independence from later programmatic selections.

## Windows notification-area rich tooltip

- [x] Reuse the existing account/event HTML and PsiIcon-aware tooltip renderer with an independently owned tray tooltip.
- [x] Add a Windows-only notification icon backend using public Win32 APIs; retain the Qt backend on other platforms and on native window creation failure.
- [x] Handle Explorer restart, icon updates, click and context-menu activation, keyboard access and hover exit; use a short-lived hover timer for Windows versions missing popup callbacks.
- [ ] Verify Qt 5/6 Windows CI and manually test Windows 7/10/11 (including overflow tray, mixed DPI, Explorer restart, all click modes and full account list).

## RC shared ranked emoji picker

- [x] Use the single PsiCon picker for composer and reaction selection; isolate the one-shot reaction destination from composer signals.
- [x] Port Matterleast's bounded 16-entry popularity model (cooling, count aging and weak initial seeds), migrate old MRU data and persist under the profile options.
- [x] Derive up to ten quick reactions from the shared ranking and current pack; only local reaction additions count.
- [x] Leave the default pack empty when creating a profile with the platform emoji font installed; preserve existing profiles and fallback otherwise.
- [x] Add ranking, real picker routing/pack switching and quick reaction regressions.
- [ ] Verify CI and native UI behavior, including profile creation on all three platforms.

## RC chat-log Escape shortcut regression

- [x] Remove the competing native timeline Escape shortcut; accept ShortcutOverride only for active whole-message selection and cancel it on KeyPress.
- [x] Exercise the enclosing close action with composer focus, timeline focus after a message click, and consecutive Escape presses during and after selection.
- [ ] Validate the native widget test on Qt 5 and Qt 6 and verify real tabbed and standalone chats.
