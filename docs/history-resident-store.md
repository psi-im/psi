# Unified resident history and archive access

Status: proposed post-release architecture. Implementation, including the
extraction into Iris, is deferred until after the upcoming release and tracked
in [Iris #186](https://github.com/psi-im/iris/issues/186). This document records
the design, not a commitment to the final API or a release prerequisite.
The merged typed encryption/replay fixes (Psi #1163, Iris #183) are independent.
Do not replace the existing history implementation until its behavioral
invariants have regression coverage.

## Motivation and current boundaries

The current code already contains most of the interface seams:

- `PsiCon` owns one profile-wide EDB, currently an EDBSqLite instance.
  `PsiAccount::logEvent()` rejects writes when account logging or the
  relevant MUC policy is disabled. `finishSentMessage()` and incoming event
  handling contain further admission decisions.
- EDB exposes asynchronous local page, archived event, local plaintext,
  revision resolution, archive page read/store and suppression operations.
  EDBSqLite dispatches SQL to the existing ordered HistorySqlReadWorker.
- HistorySync is a bounded, receiver-scoped MAM operation. The production
  account adapter uses EDB, but `Context::logging()` currently gates both
  archive cache use and persistence. These are distinct decisions.
- PsiChatDlg and GCMainDlg each orchestrate local preload, cursor paging,
  indexed archive demand, reconnect and cancellation, and convert the
  result through nativechathistory.
- MamHistorySource is currently owned by MamChatWidget. Its rows own
  MessageView values (including rendered strings, state and media
  references); its rank maps, navigation target and estimated logical
  positions describe the current presentation. The widget accesses rows
  directly, merges revisions and applies protocol events.
- Theme changes replace materialized widgets and keep these MessageView
  rows. No EDB or MAM reload is needed. This explains working theme changes
  with logging and MAM disabled; it does not provide a backend plaintext
  lookup for another consumer.

The existing [async EDB contract](async-edb-architecture.md),
[MAM integration](mam-history-integration.md) and
[local deletion contract](local-message-deletion.md) remain in force.

MatterLeast's post cache provides useful precedents: a global accounted
memory budget, LRU pressure, explicit pins, source identity independent of
materialized bodies and cache settings. Its idle TTL and assumption that an
evicted payload is recoverable over HTTP do not transfer to XMPP E2EE.

## Decision: shared protocol history in Iris, application-provided persistence

Move the reusable conversation-history, resident storage, archive
coordination and authenticated delivery identity logic into Iris. Keep
Psi's EDB as the application storage facade and durable provider adapter,
not a second owner of resident message bodies. The existing HistorySync
Context callbacks demonstrate the separation, but their current
HistoryArchive::Entry, MessageState, SQL event IDs, PsiMessageExtras JSON
and application-specific file sharing projection must not become Iris
API dependencies. Extract the protocol contract first.

```mermaid
flowchart TD
    subgraph Psi
      V[Chat timeline / HistoryDlg]
      P[Psi account and logging policy]
      D[EDB adapter / SQLite worker]
    end
    subgraph Iris
      R[HistoryManager / shared resident budget]
      S[ConversationHistory]
      C[ResidentHistory]
      H[HistorySync]
      M[Client / MAMTask / encryption]
    end
    V --> S
    P --> R
    R --> S
    S --> C
    S --> H
    H --> M
    M --> R
    H --> C
    S -->|async durable page requests| D
    H -->|local lookup and persistence callbacks| D
```

The application constructs and owns a shared history manager, with an
optional storage provider and explicit budget. Do not create a hidden
process singleton or a separate budget per Client. Bind account scopes to
the corresponding Client while connected, detach them safely on shutdown
or reconnect; preserve offline browsing without creating a live account
or joining a room. Account keys are supplied by the host, opaque to Iris.
A conversation handle is scoped to account, peer and conversation kind;
its lifetime is independent of a particular view or transport connection.
The manager owns or accounts for resident records and coalesces compatible
requests. MamHistorySource remains a per-view projection of these records,
retaining its existing navigation and rank algorithms where possible.

ConversationHistory can satisfy demand from RAM, the host storage provider,
then MAM. Local-only lookup is a separate operation and must never
recursively launch MAM: HistorySync itself needs this operation before
decryption. Keep request range, identity and provenance in protocol-level
types (Jid, Message, timestamps, archive UIDs, opaque cursor, stable
snapshot, delivery provenance, authenticated encryption metadata).
Do not pass widgets, PsiEvent, EDBItem, SQL identifiers, translated
fallback text, or Psi JSON through Iris. A provider may retain opaque
application record references if required; do not treat them as protocol
identities. Psi maps the protocol types to the existing durable schema
and resolves its application-specific state and file-sharing metadata.

Define a narrow optional asynchronous storage interface rather than
copying the current collection of synchronous and asynchronous callbacks
wholesale. It must distinguish hit, miss, suppressed and error, return
exact decrypted revisions (not the latest display text as a substitute),
read scoped pages with coverage evidence, acknowledge durable commits
and preserve cancellation/account isolation. The host controls whether
a record may be retained, persisted or suppressed, including message
hints and per-room settings. Iris does not impose disk writes, global
search, export, local deletion UX or a storage format. Use a memory-only
provider or no durable provider for standalone clients and tests.
Application delivery side effects remain at the host; library-level
provenance must let it distinguish first live delivery from archive reuse.

The existing low-level MAMManager/MAMTask remain transport primitives;
the new high-level coordination must reuse them rather than introduce
another MAM stack. Archive-session selection and crypto backend behavior
must use Iris's existing encryption interfaces. Do not route unrelated
incoming stanzas through a history-specific session resolver.
Keep the history manager opt-in initially so clients not using it retain
their current delivery behavior. No generic caching of arbitrary IQs,
encrypted file bytes or other protocol data.

Iris should be directly testable with independent Client instances and an
in-memory or recording storage adapter. Reuse the existing Prosody CI
integration infrastructure (jinglepub-prosody and jingle-ft-memory) for
real multi-resource Carbons, MAM, MUC, PEP and reconnect cases, and retain
deterministic fixtures for race, cancellation, storage failure and budget
tests. Psi tests cover the real EDB adapter, account policy, history dialog,
projection, and file-sharing integration. The maintainer confirmed that the project's own HistorySync code can be
relicensed to LGPL for the Iris migration. Preserve attribution and verify
any third-party material separately.

## Embedding contract and non-messenger compatibility

Iris is an XMPP library for clients, servers and components, not a
messenger framework. Its README explicitly names these use cases.
The existing xmpp-core Stream/Stanza APIs and Client::connectToStream()
support consumers that do not use an ordinary authenticated server.
History is an optional high-level xmpp-im facility, never a prerequisite
of xmpp-core, irisnet, Stream, Task, Message, transport or server code.

### Activation and dependency direction

- Construct a HistoryManager explicitly in the host. Creating a Client,
  registering encryption, connecting, or receiving messages must not
  instantiate history, allocate a resident cache, install a mandatory
  history callback, start a background task, perform storage I/O, enable
  Carbons, initiate MAM/disco, or alter advertised capabilities.
- With no history association, Client behavior and raw stanza/Task paths
  must be unchanged by this feature. Keep the existing encryption handler
  contract and do not add mandatory history lookup to unrelated encryption
  jobs (IQ, Jingle, PEP, protocol-only data and arbitrary encrypted elements).
- Client must not depend on the concrete history manager or the host
  database. The optional high-level module uses public protocol services.
  If a pre-delivery/decrypt-success hook is necessary to avoid losing
  plaintext, expose a narrowly scoped optional integration point with
  explicit install/detach semantics and a cheap no-observer path. Preserve
  existing signal ordering and handler ownership. Do not silently replace
  an application's existing encryption or stanza handler.
- Keep history headers/sources grouped under xmpp-im, use existing
  Qt Core/Xml and protocol dependencies, and avoid new mandatory link
  dependencies (QtSql, QtWidgets, SQLite, OMEMO). The module must work with
  IRIS_ENABLE_OMEMO=OFF and an absent storage provider. Runtime opt-in is
  mandatory; a separate compile-time feature switch is a possible later
  packaging optimization, not required for correctness. Avoid gratuitous
  new library targets or configuration variants unless justified.
- Keep exported APIs additive and use private implementations as needed
  to preserve the existing public Client/Message layout. Verify installed
  SDK headers, not only the in-tree static build.

### Host control over message semantics and scope

- History admission is explicit; the host can select accounts,
  conversations and accepted message classes or deliberately admit none.
  Arbitrary message stanzas may be application commands, pubsub
  notifications, Jingle signaling, transient data or request/reply
  envelopes. Do not infer chat semantics from a body, a JID, a stanza ID,
  or the fact that a stanza was successfully decrypted.
- Offer a local-only mode for link-local transports, offline consumers,
  bots and gateways. MAM is only used on explicit archive demand when
  the attached connection and host policy permit it. Do not join a room,
  enable archive features, create contacts or read a remote archive
  implicitly. Reuse MAMTask and existing capability evidence.
- A library may identify the same authenticated event and cache its
  plaintext, but this is not authorization to discard arbitrary application
  messages or execute their side effects. Do not introduce generic dedup
  of equal body, IDs, or timestamps. Expose provenance and first/duplicate
  delivery observations to the host; opt-in chat history can suppress
  duplicate *rows* without changing other consumers' stanza delivery.
  Existing encryption backend replay protection remains independent.
- Separate volatile decryption retention from history admission and
  durable persistence: a successful decode may need a short-lived
  provisional handle until asynchronous host admission completes.
  A denied record must not become readable as chat history or remain
  retained indefinitely. Preserve authenticated scope and local suppression;
  make privacy/admission choices explicit before optional disk I/O.
- The host supplies stable, opaque account scopes and controls attachment
  of Clients. Do not assume one Client per bare JID or one thread per
  process, and do not share plaintext between two scopes just because
  their JIDs match. Initially document manager/provider thread affinity
  and queued cross-thread adaptation rather than promising concurrent
  arbitrary-thread access. Cancel/detach by connection lifetime without
  destroying offline history; distinguish account removal (purge scope)
  from transport disconnect (retain admitted data).
- Keep application concerns outside the module: rendering, nickname
  display, notifications, unread counts, trust decisions, settings,
  file-sharing catalog, full-text search/export policy, message editing
  UX and server archive implementation. The host may use the resident
  store independently of networking if useful; it is not an XMPP server's
  MAM archive database.

### Compatibility gates before production integration

Test a headless Client with no history manager, including direct
send/receive, repeated id-less or same-ID application messages, Carbons,
IQ/PEP and Jingle paths; verify unchanged callbacks, no added IQs and no
history/provider access. Exercise a raw Stream/Task consumer and
Client::connectToStream() without a server or MAM. Test an explicitly
attached memory-only history manager on an ordinary unencrypted account,
selective admission for a bot, explicit MAM opt-out, two clients with
the same bare JID but different host scopes, provider cancellation and
manager/client destruction in either order. Run builds with OMEMO
disabled and enabled, Qt5/Qt6 and installed SDK consumers. Use Prosody
for enabled history interop; deterministic fixtures cover disabled
behavior, storage failures and races. Do not claim compatibility with
every external embedding application without testing it.

## Scope and identities

Separate conversation identity, archive identity, logical event identity and
view identity:

| Scope | Identity / responsibility |
| --- | --- |
| Profile | Host owns shared Iris history manager and durable EDB provider |
| Account | Opaque host-supplied stable account key, not just its JID or current resource |
| Conversation | Account + contact kind + normalized peer JID |
| MAM archive | Existing HistoryArchive::Key (account, archive, peer, room/contact kind) and server UID |
| Logical event | Store-generated resident identity plus verified delivery/revision aliases; durable event ID optional |
| View | Its own filters, loaded intervals, anchor, navigation generation and presentation state |

For direct chats the conversation peer is normally a bare JID; private MUC
chats use the full occupant JID under their distinct contact kind; public
MUCs use the room bare JID. Preserve existing full-resource routing and
serverless behavior. Derive the conversation key in one place from the
existing account/contact policy, not independently from a window title or
a MAM result. The account archive and a public room archive are different
authorities even when the same UID string occurs. The archived sender of
a MUC must not be inferred from the current occupant roster. Retain
authenticated real sender identity (and protocol/device metadata where
required) independently of occupant display identity.

An in-memory identity is not a fake positive SQLite event ID. A durable
commit may attach its real ID to an existing resident identity; views and
leases remain stable. Identical text or timestamps cannot identify two
id-less messages. Reuse the existing proven stanza-ID, archive UID,
ciphertext fingerprint, revision and suppression rules. Require exact
authenticated context for ciphertext reuse; a nickname or bare client ID
alone cannot authorize restoration of another sender's plaintext.

## Canonical data and memory policy

Retain the full decoded XMPP::Message in an immutable Iris history record,
with delivery identity,
authenticated encryption metadata and revision/protocol state. Do not
reconstruct protocol data from MessageView. Store original event/revision
identity separately from the latest renderable projection: an old encrypted
correction must not be restored as the newest text for another ciphertext.
Protocol-only events and local deletion records must keep their semantics
without requiring a visible row.

Expose immutable shared record handles or explicit RAII leases from the
resident tier. A row retains an identity and an optional bounded
presentation projection; a materialized widget, edit/reply operation or
in-flight decode can pin the record while required. Keep weak/non-owning
references for unmaterialized rows. A change of theme rerenders resident
records, not MAM. Never count the same shared record twice; account for
rendered copies and auxiliary indexes as well as canonical message data.
If projected text is retained separately it must be bounded under the
same aggregate budget (or explicitly charged and evicted). Widget
materialization and file/image/video byte caches remain independent
resource subsystems; do not charge media file contents to message storage.

Recommended initial configurable policy (not a measured optimum):

- One profile/application-wide accounted resident limit: 128 MiB.
- Trim target after pressure: 64 MiB; validate target <= limit.
- Typical short chat messages have small text bodies; object, metadata and
  index overhead is likely to dominate. Even at an estimated 2–4 KiB per
  retained record, these budgets accommodate about 16,000–32,000 records
  after trimming and 32,000–65,000 at the limit. Measure representative
  short messages, rich messages and the full projection/index overhead in
  a benchmark before treating those estimates as actual capacity.
- No automatic message-body TTL, idle-channel cutoff or timer-driven
  eviction just because a conversation was not viewed for a while.
- Trim on admission, release and settings changes; batch bookkeeping if
  necessary, without polling to fix ordering. Prefer eviction of unpinned
  durable records, then recoverable plaintext, then non-durable encrypted
  plaintext as a last resort. Use LRU within an eviction class.
- Keep visible/editing/reply/decode leases safe even if pinned data
  temporarily exceeds the budget; report pressure and trim upon release.
- Bound metadata, identity aliases, archive windows and empty conversation
  containers too. Compact indexes after bulk eviction. Do not replace
  unbounded payload growth with unbounded lightweight-ID growth.
- Account conservatively for retained capacities, strings/XML, records,
  indexes and view projections. This is a cache budget, not a promise of
  an exact process RSS limit (Qt sharing, allocator and other subsystems
  make that impossible). Expose diagnostics for accounted/pinned bytes,
  hit/miss and irreversible evictions, without logging plaintext.

Put the limit and trim target in Psi's Cache settings, apply changes
without restart through the shared Iris history manager, keep default values
in the existing options system. Iris accepts the supplied budget and pressure
notifications; it does not read Psi settings or create OS-specific monitors.
Do not apply a disposable cache size limit to the user's durable logged
history. Disk quotas for media/attachments are separate. No disk writes
for disabled logging or NoStore/NoPermanentStore data; audit transient
retention versus the existing message processing hints. A logging toggle
affects future persistence, not silent migration of earlier volatile data
to disk or deletion of previous logs. Local deletion must invalidate RAM
and durable projections, not allow a late page to resurrect them.

## Operating system memory pressure

Memory pressure is an independent reason to trim, even below the configured
128 MiB upper limit. Use one application-level notification source (working
name MemoryPressureMonitor), not one native observer per account, chat or
cache. Keep native event adapters separate from history and make the
notification source injectable for deterministic tests. Other disposable
application caches may subscribe to the same notification.

Platform adapters (best effort; no mandatory new dependency):

- Windows: [CreateMemoryResourceNotification](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-creatememoryresourcenotification)
  with LowMemoryResourceNotification and HighMemoryResourceNotification,
  integrated with QWinEventNotifier. These are level-triggered conditions:
  disable the active notifier and rearm on recovery/transition, never spin
  while the handle stays signalled. Close handles on shutdown.
- Linux desktop: optionally subscribe to the system bus
  [org.freedesktop.LowMemoryMonitor](https://hadess.pages.freedesktop.org/low-memory-monitor/gdbus-org.freedesktop.LowMemoryMonitor.html)
  LowMemoryWarning signal (including applicable desktop sandbox portal
  support). Fall back where feasible to the service-manager
  [memory-pressure protocol](https://systemd.io/MEMORY_PRESSURE/) or
  [kernel PSI](https://docs.kernel.org/accounting/psi.html), preferably
  the process cgroup when available. PSI triggers require supported kernel
  interfaces and permission to register a threshold; use a pollable event
  source rather than busy polling. Do not require systemd, GLib, elevated
  privileges or an additional daemon. Missing or inaccessible facilities
  leave ordinary budget enforcement intact.
- macOS: [dispatch memory-pressure source](https://developer.apple.com/documentation/dispatch/dispatch_source_type_memorypressure)
  with WARN, CRITICAL and NORMAL flags; marshal delivery to the cache
  owner's thread. Use the corresponding native warning on iOS if supported
  by a future build.
- Android, if supported by a future build: bridge
  [ComponentCallbacks2.onTrimMemory](https://developer.android.com/reference/android/content/ComponentCallbacks2)
  through the existing Java/JNI integration. Modern Android no longer
  delivers the old running-low/critical levels; handle supported background
  callbacks as opportunities to reduce recoverable resources, not proof
  of global pressure. UI_HIDDEN alone is not a critical memory warning.

Keep severity/trim policy platform-independent. Proposed initial behavior:
moderate pressure discards disposable rendering data and unpinned
recoverable history, even below the normal target; critical pressure
releases all eligible recoverable history and compacts indexes, allowing
non-recoverable plaintext eviction only as a last resort. Never break
active leases, force disk writes contrary to logging policy, or reset
encryption sessions. Coalesce repeated events and suppress immediate
speculative rehydration while pressure persists; restore the normal
budget on recovery, without eagerly refilling the cache. A notification
is advisory and may be late or absent. Native sources and recovery support
vary, so do not rely on them for correctness or promise exact process RSS.

Tests: inject pressure below the normal limit; verify severity escalation,
prioritization, pin release, logging-disabled OMEMO retention, bounded
repeated notifications, recovery without refetch, and shutdown with
queued callbacks. Test platform adapter build/lifetime separately from
policy; do not deliberately exhaust host memory in CI.

## Read/write flow

1. At accepted ingress, publish the decoded live/received-carbon/sent-carbon
   or outgoing event to the resident tier before UI delivery and before an
   asynchronous disk append. Do not change notification, trust, receipt,
   filtering or local suppression policy. MUC self-echo and MUC join history
   need the same admission point; do not log an unconfirmed outgoing echo
   as an additional row. Ensure that a successful cryptographic operation
   cannot lose its only plaintext just because a view is closed or an
   archive request cancelled. Distinguish provisional decode publication
   from accepted application delivery where suppression is asynchronous.
2. Durable persistence is a per-conversation/per-event policy. Preserve
   the existing ordered SQLite queue, batch flush, commit acknowledgement
   and publication sync. Do not block the live path on disk. Failed writes
   do not acquire durable identity or cursor authority.
3. Local lookup returns hit, successful miss or error, preserving the
   existing receiver-scoped asynchronous API. RAM hit does not issue a
   disk query; RAM miss may use existing durable history even when new
   logging is disabled, consistent with the existing read/privacy policy.
   Do not classify a failed durable lookup as permission to consume another
   receive key. Do not certify a fallback body as decoded.
4. Conversation page demand checks complete resident coverage, then
   durable coverage, then requests MAM only for missing/refreshable
   ranges. Identity/payload hit is not proof of page completeness. Preserve
   archive UID adjacency and stability rules, opaque cursors, non-rendered
   protocol positions, provisional versus verified RSM coordinates and
   existing local-only tails. Do not fetch already certified ranges just
   because a widget is recreated. Missing payload in a known range is
   distinct from unknown range coverage.
5. On successful archive decryption, publish the canonical event and its
   authenticated identity to RAM promptly, before yielding to the next
   event or waiting for disk/page projection. Keep page leases until
   subscribers have consumed results. Merge the durable page only when
   policy allows; update persistent cursor only on commit. A cancelled
   subscriber cannot discard the only decrypted record or attach a late
   page to a different conversation.
6. Handle live/archive overlap at application identity level. A MAM-first
   receive-key consumption followed by live delivery may still require
   live-delivery effects (unread, notification, marker policy); a duplicate
   ciphertext is not proof that these effects have run. Track accepted
   delivery provenance separately from decoded-content availability. Use
   cached authenticated plaintext when possible, without treating an archive
   replay as a newly received live message, sending duplicate receipts, or
   applying protocol events twice. The typed DuplicateMessage error from
   Iris is a crypto result, not a database identity assertion.
7. Keep request demand/coalescing separate from view navigation generations.
   Two views may subscribe to the same scoped page; cancelling one must
   not cancel the other. Use existing HistorySync and Iris MAMTask rather
   than a second protocol stack. Preserve bounded pages and independent
   distant seek demand. Do not infer history gaps from local timestamps.

## Irrecoverable data and offline behavior

With no logging, no durable plaintext is promised across process restart.
A consumed Double Ratchet receive key cannot generally decrypt an archived
ciphertext again. After pressure evicts its last volatile plaintext, the
entry may have to render as unavailable even if MAM supplies the encrypted
stanza. No automatic repair or insecure fallback can recover it. A room
without MAM has the same limitation for ordinary volatile messages. Keep
an honest gap/availability state rather than inventing text or silently
advancing a verified durable boundary. Prefer eviction of reloadable data,
and make the memory settings explain this trade-off. No mandatory
plaintext disk cache hidden from the logging setting.

## Implementation sequence and gates

1. **Storage contract and tests (Iris).** Introduce canonical scoped identity,
   protocol-level history values, async optional host storage interface and
   bounded resident storage. Make memory hit/miss independent of durable
   write policy; implement configurable pressure/leases. Test this without
   widgets, SQLite or an XMPP stream. Include the no-history compatibility
   gates from the embedding contract before production routing changes.
2. **Ingress and replay integration (Iris + Psi adapter).** Extract the
   protocol part of HistorySync, connect the existing Client paths and
   implement the host storage adapter over EDB. Admit accepted
   incoming/outgoing, MAM and local history records. Separate cache use from logging and make
   cancellation safe. Add live/received/sent-carbon/MAM order tests and
   verify real OMEMO2/legacy replay, MUC sender scoping and suppression.
   At this checkpoint the old UI still owns MessageView rows; do not claim
   the whole application history budget is enforced yet.
3. **Conversation source (Iris + Psi).** Consolidate duplicated local/MAM loading
   in PsiChatDlg and GCMainDlg into a scoped Iris conversation source,
   reuse HistorySync and map existing navigation request types. Test shared subscriptions, stale
   callbacks, offline/reconnect and serverless/no-MAM behavior. Do not
   alter viewport anchoring or initial tail follow.
4. **Projection/eviction.** Migrate MamHistorySource rows from independent
   payload ownership to stable record IDs/handles and bounded projections.
   Incrementally update only affected rows and retain active leases.
   Test themes, corrections, reactions, reply targets, deletion,
   long scroll/seek, media lifetime and two views of the same peer.
5. **Settings and final audit.** Wire cache options and diagnostics,
   verify live limit changes, memory pressure across accounts, index
   compaction, no hidden writes, and run Qt5/Qt6 and platform CI. Do
   not ship until the combined resident + projection budget is tested.

## History dialog

HistoryDlg is another consumer of conversation history, not an owner of
a separate resident message cache. Its current DisplayProxy and SearchProxy
use EDBHandle directly; DisplayProxy implements date/offset pagination,
while SearchProxy finds local text matches and requests surrounding rows.
HistoryContactListModel enumerates EDB contacts by account and contact kind.

For a selected conversation, migrate display paging and date navigation to
the same scoped conversation source used by ordinary and group chat views.
Keep independent view anchors, subscriptions and filters. Opening history
must not instantiate a chat dialog, join a room, or mark messages read.
Reuse the canonical records and existing presentation machinery where
appropriate, without forcing chat-specific controls into the history dialog.

Keep cross-contact/account queries, contact enumeration, local text search,
export and destructive local history operations at the EDB/profile scope.
Combine resident search results from the Iris manager with durable EDB
results without creating a second resident store. Deduplicate canonical
identities and state coverage: neither a memory hit nor a local search certifies
that all remote archive contents have been searched. Preserve the existing
local-only browsing/search/export behavior by default; remote page demand
must be explicit or governed by a visible archive browsing mode and existing
MAM capability/access rules. Do not automatically scan all remote archives
or imply server-side full-text search. Distinguish an export of durable
history from an explicit export including volatile messages. Keep local
deletion semantics separate from remote retraction and invalidate shared
resident projections on a successful local deletion.

Integrate this consumer after the conversation-source and projection stages;
add tests for simultaneous chat/history views, date navigation, account
switching, offline and deleted contacts, local-only search/export,
logging-disabled volatile messages, and deletion without resurrection.
Migrate the existing synchronous contacts/eventsCount queries to the
ordered worker as part of the history-dialog work.

## Regression matrix

Test all combinations of logging on/off, available/absent MAM, direct
chat/public room/private occupant/serverless as applicable, and the
following delivery orders:

- live before MAM; received and sent carbon before MAM; MAM before each
  live/carbon path; concurrent operations and overlapping MAM windows;
- MUC join history before/after MAM, changed nick, reused nick by a
  different real JID, same UID in separate rooms/accounts;
- own message without a key for the originating device, MUC self echo,
  protocol-only messages, edits and out-of-order reactions/receipts;
- disk write queued, committed, failed; local deletion racing with a
  late read; lookup error versus miss; logging disabled and NoStore hints;
- close/reopen a chat, change theme, clear view, reconnect, change
  resource or account, cancel after decode and before page commit;
- budget exceeded with and without leases, trim target, lowered settings,
  pin release, evicted reloadable payload, evicted irrecoverable payload,
  bounded metadata and no duplicate projections across views.

Use deterministic test scheduling, no sleeps to make races pass.
For logging-disabled cases assert zero new durable history rows and no
durable cursor advance. For cached history assert no extra decrypt,
network fetch or disk read on a resident hit. For duplicate delivery assert
at most one canonical event and one application delivery side effect,
with no ratchet recovery prompt or unauthenticated fallback.
