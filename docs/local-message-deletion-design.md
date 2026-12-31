# Shared files, publications and local message deletion

Status: **in delivery**. Stages 0–2 are in master (#1096, #1099 and #1100, which includes
#1101). This branch delivers stage 3: device-local deletion of stored direct messages,
keeping cached files. See [the implementation notes](local-message-deletion.md) for its
boundaries, migration and verification. Names below remain proposed for stages 4–6
unless marked *existing* or described as delivered.
Local deletion initially covers direct conversations backed by SQLite/MAM. The file
architecture covers every chat type, playback, downloads, publishing and serving.

## Decisions

1. **One physical copy per profile, one sharing decision per account.** Bytes are
   deduplicated across accounts of a profile, and profiles share nothing. Whether a file
   is shared is decided by each account separately, so corporate data cannot leak through
   a personal account.
2. **Serve only what this account published or joined.** A remote request is answered
   only if the receiving account published the file, or the user agreed to join the
   publication of a file already downloaded through SIMS or SFS. Everything else is
   refused, including files that happen to be in the cache.
3. **File records and publications live in SQLite.** Own and remote publications,
   their sources, file records and the former range sidecars are tables. History and
   every other location store only a link to a record.
4. **In-place shares are links.** A file shared where it already lies is referenced by
   path, is never deleted by the cache and does not count against the quota.
5. **Large downloads ask where to go.** A non-streaming download larger than half of
   the cache quota asks for a destination first and writes there directly.
6. **The player consumes a file object, without risking playback.** Scheduling and chunk
   caching start from the reader the player holds. Loopback HTTP is a second presentation
   of the same reader and can be switched off where a local server is not allowed. It stays
   the default, because that is what works on master, and a platform moves to the file
   object only after the probe passes there.
7. **A file that cannot be removed goes to the trash.** It becomes unreachable at once;
   removal is retried at the next start or at another suitable moment.

The user contract for deletion: *Delete locally* hides a logical message, including
corrections, on this device. It survives reconnect, restart, live echo, MAM replay,
indexed seek and search. It sends no stanza and does not delete remote archives or
retract a message. Optional cleanup removes only unshared, application-managed cached
files; it never removes another device's copy, server-hosted media, backups, or a
user's original or exported file. UI removal follows a successful history commit.

## What is wrong today

This is the starting point. Stage 0 dealt with the first two rows, stage 1 with the next two,
and stage 2 replaced `FileSharingStore`. The remaining file-access changes belong to stages 4–6.

| Existing code | Observed behaviour | Consequence |
| --- | --- | --- |
| `FileSharingManager::acceptIncomingDownloadContents` | Looks a requested hash up in the global cache and global item map. `setRemoteJidChecker` is never called, so `isAllowedParty` is always true. | Anyone with a full JID and a hash receives any cached file, including one downloaded by another account. Reads use a raw `QFile`, outside any lifetime control. |
| `JT_BoBServer`, `BoBFileCache` | One cache singleton behind every account's `BoBManager`; any cached cid is returned. | The same leak for Bits of Binary. |
| `shares/`, `avatars/`, `bob/` | Located under the home directory, unlike per-profile `history/`. | Two profiles running at once rewrite the same `cache.xml` and break each other's cache. The profile lock protects none of these directories. |
| `FileCache` | Hash-keyed; `cache.xml` is rewritten whole on a timer; complete items only; `AvatarCache` subclasses it and walks `_items`. No tests. | Nothing can be transactional. Any change risks avatars and BoB unprotected. |
| `MediaChunkStore` | A second payload registry and quota. The JSON sidecar is rewritten twice per write; `initialize()` rehashes checksummed files on every start; `verify()` infers completion from coverage. | Two owners of bytes, write and start-up cost, and no proof of transport success. |
| `FileSharingManager` | Owns all stores, follows `link` across them, builds message HTML, serves peers and creates outgoing items. Its own comment calls it a "magic class". | No answer to "who is responsible for what". |
| `FileSharingItem` | Creates transfers, promotes files, hashes, publishes, sends HEAD, decides automatic downloads. Parented to the manager and never destroyed. | Unbounded growth, and a UI object that owns shared operations. |
| `FileShareDownloader` | Contains a good private strategy hierarchy, `AbstractFileShareDownloader`, wrapped by a class that adds source fallback, temporary disk writes and promotion. | Transport is coupled to storage. |
| `FileSharingChunkSource` | Originally hid per-item `Sources` and `SequentialDownload` QObjects behind object names. The follow-up refactor replaces those lookups with explicitly owned, typed state. | Source selection and sequential fallback now have a visible owner; storage and transfer consolidation still belong to stages 4–5. |
| `FileSourceSelector`, `MediaChunkStore::configure` | Chunks come from several sources, which is intended, to get past a slow sender. But nothing records which source sent what. A whole-file mismatch discards everything, and a second source's different range hash sets a file-level "Conflicting checksums" error. | A bad source cannot be identified, retries can fail the same way, and one peer can block a file. |
| `FileSharingStore`, `fillMessageView`, `appendEvent` | Merge descriptors per hash and write them on display and on log, regardless of `opt_log`. | A deleted URL or peer stays forever, and history-disabled accounts still get a message log. |
| `FileSharingDeviceOpener`, `FileSharingProxy`, `saveTo` | Independently pick cached paths, chunk readers or raw downloaders. | Three read paths and no shared session. |
| `ITEMediaOpener` in `3rdparty/qite` | `close()` is called only for devices, and only after the player is destroyed. | No release for paths. A waiting device would hang the GUI on Qt 6 (see [measurements](#measured-backend-behaviour)); builds with the web server never take that path, which is why playback on master works. |
| `PsiAccount::handleEvent`, `logEvent` | The history write is only queued; the view renders and may auto-download at once. Group chat messages are not logged live, and `opt_log` may disable logging. | A history row cannot be the key for reading. |

## Vocabulary

| Term | Meaning |
| --- | --- |
| **File** | One record in `FileCache`: payload location and facts about it. Identified by an opaque `FileId`. Knows nothing about messages or accounts. |
| **Publication** | An announcement that a file can be obtained: descriptor plus sources. It is either one attachment of one stored message, or a file this account shares. Identified by an opaque `PublicationId`, scoped to one account. |
| **Serving** | A flag on a publication: this account answers remote requests for it. Set by publishing or joining, on a publication no message links to, so that deleting a message does not unshare. |
| **Message media ref** | A history row linking one attachment of one stored event to a publication. |
| **Download** | `FileDownload`, the shared runtime session filling one file. |
| **Attempt** | One `FileShareTransport` talking to one selected source. |
| **Reader** | `FileReader`, one client's file object: cursor, bounded buffer, lease. |
| **Lease** | In-memory: these bytes are in use right now. |
| **Hold** | Durable: do not evict this file. |
| **Retire** | Make a file unreachable, then remove its managed payload. |
| **Partition** | One quota, retention policy and payload root in `FileCache`: `shares`, later `avatars`, `bob`. |
| **Suppression record** | Identity-only history row hiding a deleted message. XEP-0424 uses "tombstone" for a server-side archive entry, so that word is avoided here. |
| **Cleanup outbox** | History rows written in the deletion transaction and consumed after commit. |

## Who answers what

| Question | Answer | Must not know |
| --- | --- | --- |
| Where are the bytes? Are they complete and verified? | `FileCache` | Accounts, JIDs, URLs, messages, Jingle, retries, playback |
| What was announced, by whom, from which sources? Does this account serve it? | `FileSharingCatalog` | Bytes, attempts |
| Which message refers to which publication? Which messages are hidden? | History: `EDBSqLite`, `HistoryArchive`, `HistoryMediaRefs` | Paths, file state, sources beyond its own message snapshot |
| Do history and the catalog agree? | `FileSharingPublicationSync`, the one place that talks to both | Bytes, transfers, protocols |
| Which files does this stanza announce? | `MessageFileShares::collect`, pure normalization of SIMS, SFS and OOB | Storage, presentation |
| How do bytes arrive from one source? | `FileShareTransport`: HTTP, Jingle or BoB | Disk, other sources, whole-file completion |
| Who is filling this file right now? | `FileDownload` with the shared scheduler | Messages, players, cache internals |
| Where is this client in the file? | `FileReader` | Other clients, persistence |
| How is our own file announced? | `FileSharingPublication` | Cache internals |
| May this remote request be served? | `FileSharingResponder`, asking the catalog | History |
| What does this attachment look like right now? | `FileSharingItem`, a replaceable observer holding no source of truth | Transfers, storage |
| Should this run automatically, and where should it go? | Caller policy: `MediaDownloadPolicy`, dialogs | Everything below |
| Who wires it together? | `FileSharingManager`: owns the services and the runtime maps of downloads and items | SQL, protocols, range arithmetic |

The current message/file boundary is explicit:

- `MessageFileShares::FileShare` is a value belonging to one message. It carries
  that announcement's metadata, sources, description and manual-fetch requirement.
  `collect` normalizes protocol data without inspecting body placement; mentions
  and other non-file references are excluded. This is unrelated to
  [XEP-0367 Message Attaching](https://xmpp.org/extensions/xep-0367.html), which
  associates a separate message with an earlier message.
- `MessageFileShares::forDisplay` derives a disposable presentation projection.
  It leaves an OOB URL embedded in prose as a link and locates a standalone URL
  for replacement by a file view. This does not decide file ownership in history.
- `FileSharingItem` is shared runtime state for an account/file identity. It is
  still responsible for cache promotion and initiating jobs; making it only an
  observer remains stage 5. Per-message download permission stays in the view,
  rather than becoming a persistent property of the shared item.
- `FileSourceSelector` owns transport classification/priority and measured source
  selection. `FileShareDownloader` no longer depends on `FileSharingItem`.
  `FileSharingChunkSource` owns its selector and sequential fallback explicitly,
  through the item's typed owner, without object-name lookups or unchecked casts.

History writes media-ref index version 2 from the normalized file announcements.
The compatibility projection in `HistoryMessageExtras` reads version 1 (including
its non-file reference slots and inferred OOB ranges) without calling current
presentation code. Existing ordinals and fingerprints remain readable; no schema
migration or rewrite of old messages is needed for this refactor.

In the target architecture, file sharing talks XMPP in four places:
`MessageFileShares` normalizes, `FileSharingPublication`
announces, `FileSharingResponder` serves and `FileShareTransport` fetches. Storage is
handled in one place. Each consumer is a thin adapter over one `FileReader`.

```mermaid
flowchart TB
    subgraph clients["Clients of the same file, each with its own reader"]
        player["Media player in Psi"]
        external["External player"]
        web["Chat theme web view"]
        save["Save to disk"]
        peer["Remote peer request"]
    end

    subgraph adapters["Adapters: no scheduling and no cache logic"]
        opener["FileSharingDeviceOpener"]
        proxy["FileSharingProxy: loopback HTTP, NAM"]
        mediasave["FileSharingMediaSave"]
        responder["FileSharingResponder"]
    end

    player --> opener
    external --> proxy
    web --> proxy
    save --> mediasave
    peer --> responder

    reader["FileReader per client: cursor, buffer, lease"]
    opener -- "file object or loopback URL" --> reader
    proxy --> reader
    mediasave -- "export completed file" --> reader
    mediasave -- "explicit full-download goal" --> download
    responder -- "authorized publications only" --> reader

    subgraph transfer["Shared transfer, one per file"]
        download["FileDownload: demand, sources, retries, completion"]
        scheduler["Scheduler: admission, fairness, single flight"]
        transport["FileShareTransport: HTTP, Jingle, BoB"]
        download --> scheduler --> transport
    end

    subgraph storage["files.sqlite plus payload files"]
        cache["FileCache: files, ranges, verified hashes, quota, RAM tier, trash"]
        catalog["FileSharingCatalog: publications, sources, serving flag"]
    end

    reader -- "read, lease, watch availability" --> cache
    reader -- "demand for missing spans" --> download
    download -- "write accepted bytes, finalize" --> cache
    download -- "sources" --> catalog
    responder -- "may this account serve it?" --> catalog
    catalog -- "file_id" --> cache

    history[("history.db: events, message media refs, suppression, cleanup outbox")]
    attachments["MessageFileShares: SIMS, SFS, OOB"]
    sync["FileSharingPublicationSync"]
    attachments -- "what a stored message attaches" --> history
    history -- "links and stored messages" --> sync
    sync -- "add and remove publications" --> catalog
```

`FileCache` never fetches, and a complete file needs no download. A reader of a complete
file talks to the cache alone, including offline. A download never talks to readers: it
writes, the cache announces availability, and waiting readers wake up. That single
direction is why an early span of a sequential transfer reaches a player without any
special case.

## Data model

```mermaid
erDiagram
    files ||--o{ file_hashes : "verified digests"
    files ||--o{ file_checksums : "expected spans"
    files ||--o{ file_ranges : "available bytes"
    files ||--o{ file_holds : "do not evict"
    files |o--o{ publications : "file_id"
    publications ||--o{ publication_hashes : "claimed digests"
    publications ||--o{ publication_sources : "where to fetch"
    events ||--o{ message_media_refs : "event_id"
    publications ||--o{ message_media_refs : "link across databases"

    files {
        blob id PK "FileId, random, never reused"
        text partition "shares, avatars, bob"
        int placement "managed or external"
        text path "relative if managed, absolute if external"
        int size "NULL unknown, 0 empty"
        int state "partial, complete, failed"
        int external_mtime "external placement only"
        int last_access
        int max_age "Session, Forever or seconds"
        blob metadata "opaque, complete-item API only"
    }
    file_ranges {
        blob file_id FK
        int offset
        int length
        int origin "opaque here, a source row for the download"
    }
    file_checksums {
        blob file_id FK
        int offset
        int length
        text algorithm
        blob digest
        int origin "NULL for a claim about the whole file"
    }
    file_trash {
        text path "managed payload awaiting removal"
    }
    publications {
        blob id PK "PublicationId, random"
        text account
        text announcer "JID, empty for a message this account sent"
        int serving "this account answers requests"
        blob file_id FK "NULL until bound, from stage 4"
        text url_key "hashless OOB identity"
        text descriptor "the file element: name, type, size, description, thumbnail"
        text local_path "with size and time, until external placement in stage 4"
    }
    publication_hashes {
        blob publication_id FK
        text algorithm
        blob digest
    }
    publication_sources {
        blob publication_id FK
        int position
        text uri "may hold a cipher key"
    }
    url_content {
        text account
        text url_key
        text content_hash "verified, until file_id takes over in stage 5"
        int updated
    }
    events {
        int id PK "existing, immutable"
    }
    message_media_refs {
        int event_id FK "ON DELETE CASCADE"
        int ordinal "attachment order"
        blob publication_id "no foreign key across databases"
    }
    message_suppressions {
        text account PK
        text peer PK
        int direction PK
        int kind PK "client, origin, assigned stanza, archive UID"
        text authority PK "empty for client and origin IDs"
        text value PK
    }
    cleanup_outbox {
        blob publication_id
        int remove_bytes
    }
```

`files.sqlite` is one per profile and uses WAL. A small `FileDatabase` opens it and
migrates the schema. `FileCache` owns the `file*` tables and `FileSharingCatalog` owns
the `publication*` tables; foreign keys point from publications to files, never back.
`publications.file_id` uses `ON DELETE SET NULL`. If the database cannot be opened, the
cache runs without persistence for the session, and the catalog knows and serves nothing.

**Everything moves under the profile.** Two profiles may run at once, and each gets its own
database and payload roots, so neither can break the other's cache. The store assumes one
process per profile. `ActiveProfiles` enforces that with its D-Bus and Windows backends; the
stub backend (macOS, Haiku, Linux without D-Bus) enforces nothing. A second instance on one
profile there keeps SQLite consistent but does not see the first one's leases, and the worst
outcome is a refetch.

**An account is identified by `PsiAccount::id()`, never by its JID.** The same XMPP account
may exist in several profiles. Those instances are independent: each has its own publications
and serving decisions and answers for its own resource. They do share one server, so anything
stored there must not collide; see [publishing](#publishing-and-serving).

**One publication per announcement.** Each attachment of each stored message has its
own publication row. Deleting a message therefore removes exactly its caption, URL and
peer without provenance bookkeeping. Siblings are found by query: publications of the
same account claiming the same digest (and the same size, when both declare one), or
the same `url_key` for hashless OOB. A download takes the union of sibling sources, and
binding a file updates all siblings in one statement.

**Resolving a publication.** The catalog looks for a sibling's file first, then for a verified
file with the same strong digest in `file_hashes`. Otherwise `FileCache::create` runs at first
demand. Either way the result is stored in `file_id`.

**Random identifiers.** A recreated `files.sqlite` cannot make an old history link point
at a different file. A payload name derived from `FileId` is never reused, so a late
removal cannot hit a new file.

**History keeps links to rows of its own events.** `events.id` is immutable, and
`message_revisions` already groups a message's revisions. A media ref per event row with
`ON DELETE CASCADE`, following `message_state_refs`, needs no stable logical-message ID,
no identity merging and no redirects. `events.extra_data` keeps its protocol snapshot,
which is what makes the catalog rebuildable.

### Consistency across the two databases

There is no cross-database transaction, and none is needed, because the publications of
stored messages follow from history. `FileSharingPublicationSync` goes through links and
publications in small steps on the GUI thread: at every start, after new links, and after
history lost some.

- **A link without a publication** (database lost, write failed, a row from before links
  existed) gets one from the event's `extra_data`, under the same ID.
- **A publication without a link and not serving** (erased contact, rolled back batch) is
  removed. If history cannot answer, nothing is.
- **A serving publication** is an explicit decision that history cannot make for anyone, so a
  lost `files.sqlite` stops serving, which is the safe way to fail.
- **A deletion** is committed in history with its outbox rows. The publication goes with its
  link; the outbox carries what only the deletion knows, the request to remove cached bytes,
  and replays at start before networking.

## From message to publication

What a message attaches can be read before history has the row, because the message itself
says so: the view builds its `FileSharingItem` from the message. Nothing is written to disk at
that point, so caching cannot become a second message log. A publication exists only once
history keeps the message, and history alone decides that.

```mermaid
sequenceDiagram
    autonumber
    participant X as XMPP client
    participant A as PsiAccount, GUI thread
    participant V as Chat view
    participant H as History, EDBSqLite
    participant S as FileSharingPublicationSync
    participant C as FileSharingCatalog

    X->>A: Message with SIMS, SFS or OOB
    A->>H: Is this identity suppressed?
    H-->>A: No
    A->>V: Show the message
    V->>V: Item from the message, optional automatic download
    V->>C: find(account, hash), what stored messages told
    A->>H: logEvent(event), if policy allows
    Note over H: Later, still on the GUI thread
    H->>H: One batch: event, revisions, states, media refs with new IDs
    H-->>S: mediaLinksAdded
    S->>H: Links since the last step, and the stored message of each new one
    S->>C: add(id, account, announcer, attachment)
```

- **History-disabled or no-store policy:** no row, no link, no publication, and nothing but the
  item in memory. A file bound only to such a message uses the existing `Session` retention
  once stage 4 binds files to publications.
- **Live group chat:** not logged, so nothing until MAM stores the message.
- **MAM:** `storePage` links what it stores inside its own transaction, through a callback, so
  that `HistoryArchive` stays free of Iris. Rows it reuses keep their refs, live deliveries
  matched by `matchingDelivery` persist nothing, and a row that could not be decoded gets its
  refs when a replay decodes it.
- **Display never persists anything.** The writes in `fillMessageView` and `appendEvent` are gone,
  and with them history's upward call into the manager: history only emits a signal.
- **Own files** are the exception, as an explicit user action: publishing records a serving
  publication at once, and the message that announces the file gets its own one, like any other.

`<share>` markup, `share:` URLs and proxy paths keep addressing a file by account and hash.
Moving them to `PublicationId` would touch every view and pre-assign IDs to messages that may
never be stored, for little in return: a caption stays first-come per item, as it always was,
and a file stops resolving once its last publication is gone and no message shows it.

`MessageFileShares::collect` normalizes SIMS, SFS and OOB for history independently
of display policy. An OOB URL inside prose remains an ordinary link in the view;
it still has a message media ref because its announcement belongs to the message.

## Reading a file

### FileReader

Every byte consumer uses one public type. An explicit full download is a separate goal on
`FileDownload`, not a reader that silently demands the whole file:

```cpp
// Proposed contract.
class FileReader : public QIODevice {
public:
    bool   isSequential() const override;    // False whenever the size is known.
    qint64 size() const override;
    bool   seek(qint64 pos) override;        // Moves demand. Never waits.
    void   abort();                          // Any thread. Wakes a waiting backend; reads return -1.
signals:
    void failed();
};
FileReader *FileSharingManager::reader(FileSharingItem *, QObject *parent, quint64 offset = 0,
                                      std::optional<quint64> length = {});
```

Spans, gaps and tickets stay private between reader, download and cache. A consumer never
runs a "read, find the hole, request it" loop.

Rules for `readData()`, derived from the measurements below:

- **On the reader's own thread it never waits.** A gap returns 0, and `readyRead` follows.
- **On a foreign thread a gap waits** on a condition variable until the span arrives, the
  download fails or `abort()` is called. It never returns 0 for a gap.
- **A reader of a complete file reads its payload directly,** so a read returns 0 only at EOF.
  Serving depends on that: `jingle-ft` treats a 0 read as EOF or failure.
- **A reader is seekable whenever the size is known.** Unknown size means sequential.
- **The foreign-thread path touches only state behind the reader's mutex,** and the owner
  does not call cursor methods meanwhile.
- **`abort()` comes before tearing down the player.** Always.
- **Opening and seeking do not fetch.** Only an actual read expresses demand. There is no
  autonomous lookahead window; bounded alignment for transport/hash chunks is permitted.
- **Full download is independent of reading and playback backpressure.** It fills missing
  ranges from the latest playhead to EOF, then wraps to the beginning. Interactive requests
  take priority, and observed throughput determines bounded transfer chunk sizes.
- **Stopping playback does not create a full-download goal.** Cancelling a full download
  removes only that goal. Range-less fallback is allowed only while a full goal exists.

### Measured backend behaviour

Measured on Linux on 2026-11-01 with a scratch probe that plays WAV, M4A with `moov` at the
end and Ogg Opus through a device whose data arrives late. Stage 5 turns it into a test.

| Backend | Thread calling `readData` | `readData` returns 0 on a gap | Waiting inside `readData` |
| --- | --- | --- | --- |
| Qt 5.15, GStreamer | GUI thread | Works: resumes on `readyRead`, all formats | Deadlocks the GUI |
| Qt 6.10 and 6.12, FFmpeg | Backend worker thread | Unusable: about 20 million calls in 2.5 s, and depending on format "Could not open file", "Invalid data" or playback silently truncated at the gap | Works for all formats, with a handful of reads in total |

On Qt 6, `stop()`, `pause()` and `setPosition()` return immediately while the backend
waits. **Destroying the player or resetting its source hangs the GUI thread until the read
returns** (killed after 12 s in the probe); with `abort()` first both take at most 1 ms. A
sequential device fails on M4A with `moov` at the end on Qt 6, though not on Qt 5. The
non-blocking and blocking cases need no backend detection: the thread check covers both.

qite already hands a device to the player, through `setMedia(url, stream)` on Qt 5 and
`setSourceDevice` on Qt 6. Today only builds without the web server use that path, and their
`FileShareDownloader` returned 0 on a gap, which the table shows is unusable on Qt 6.
The first access-layer change replaces that device with `FileReader`; see
[the delivered contract and tests](file-reader-download.md).

The first implementation has a native delayed-device playback/seek/abort regression.
Local measurements cover Qt 6.10 on Linux; the Qt 6.4 baseline and other operating systems
require their CI/backend checks. The thread-based read contract remains independent of Qt version; the application chooses
a loopback adapter for backends that cannot accept asynchronous seekable reads.

### Choosing the playback source

```mermaid
flowchart TD
    start["Play attachment"] --> complete{"Complete file?"}
    complete -- yes --> path["FileReader over the local payload"]
    complete -- no --> who{"Who plays?"}
    who -- "Psi player, FFmpeg and known immutable size" --> reader["FileReader as file object"]
    who -- "Qt 5 or GStreamer" --> server
    who -- "Unknown identity or size" --> server{"Loopback server allowed?"}
    who -- "External player" --> server
    server -- yes --> http["Loopback HTTP URL served by a FileReader"]
    server -- no --> first["Offer to download first"]
```

Both `reader` and `http` express demand through the same `FileDownload` and scheduler.
Known-size immutable resources use a direct `FileReader` with FFmpeg. Qt 5/GStreamer
retain the loopback adapter over that reader, because seekable GUI-thread gaps are treated
as EOF by their appsrc implementation. Without the loopback server those backends offer
to download first. Address-only and unknown-size resources retain their
existing Psi network path until their identity and size can support this contract.

The qite contract adds `ITEMediaOpener::abort(QIODevice *)`. Its player wrapper calls it
before the decoder is destroyed; `close()` follows after decoder teardown. The opener
wakes its devices before its own destruction tears down detached players. No additional
media-source hierarchy is needed for this change.

An external player that Psi starts is tracked as a child process instead of
`QProcess::startDetached`, and the lease ends when it exits. Over HTTP the proxy's reader
ends with the connection. Nothing can be promised for a program Psi did not start, and
the [trash](#retention-removal-and-trash) covers that case.

### Two clients of one file

A media player and a fast save to disk on the same file, sharing one download:

```mermaid
sequenceDiagram
    autonumber
    actor U as User
    participant P as Media player
    participant RP as FileReader, player
    participant S as Save to disk
    participant D as FileDownload
    participant Q as Scheduler
    participant T1 as Transport, window attempt
    participant T2 as Transport, bulk attempt
    participant F as FileCache

    U->>P: Play
    P->>RP: read at offset 0
    RP->>F: read span, lease held
    F-->>RP: Gap
    RP->>D: demand(span, urgent)
    D->>Q: Admit window chunks
    Q->>T1: Start ranged attempt
    T1-->>D: Bounded bytes and metadata
    D->>F: write accepted bytes
    F-->>RP: Ranges changed
    RP-->>P: readyRead, or a waiting read returns

    U->>S: Save as, destination chosen
    S->>D: Add explicit full-download goal
    D->>Q: Admit bounded missing chunks from playhead toward EOF
    Q->>T2: Start ranged attempts, or one authorized sequential fallback
    loop While the file is incomplete
        T2-->>D: Bytes at full speed
        D->>F: write, skipping spans already present
        F-->>RP: Ranges changed
        D-->>S: Download progress
    end

    U->>P: Seek ahead of the bulk attempt
    P->>RP: seek and read
    RP->>D: Replace demand with new span, urgent
    D->>D: Cancel only the player's waiting chunks
    D->>Q: Admit window chunks ahead of bulk
    Q->>T1: New ranged attempt

    T2-->>D: Protocol success
    D->>F: finalize with transport evidence
    F->>F: Hash, verify, commit complete
    F-->>D: Complete and checkpointed
    D-->>S: Validated local file
    S->>S: Copy through a local FileReader and commit destination
    U->>P: Stop
    P->>RP: abort, then player teardown
    RP->>D: Drop demand, the bulk attempt is unaffected
    D->>D: No demand and no attempts, session ends
```

Whole-file demand runs as **bulk attempts** and interactive readers as a bounded number of
**window attempts**. `FileSourceSelector` spreads both across sources by estimated completion,
so one slow sender does not limit the transfer. Single flight joins overlapping demand
using the admitted chunk geometry, even when the adaptive chunk size changes. Cancelling removes one reader's demand; it does not stop
work another reader needs. An aborted attempt keeps its scheduler slot until completion
acknowledges it. Disk hits consume no network slots.

If the only source ignores Range, an explicit full-download goal permits one sequential
attempt; readers may consume its available prefix while it runs. Playback alone reports
that the source requires a full download. Removing the last full goal revokes that
fallback permission, including while range negotiation is still pending. If the file is below the destination threshold, the save job waits for the
completion barrier and then copies; above it, the file is written directly to the
destination (see [large files](#large-files)).

### Transfer and identity rules

- A SIMS or SFS digest is an expected checksum, not a verified alias. Compute and compare
  bytes before recording it in `file_hashes`. A publication whose claims fail stays unbound
  and reports an integrity error, without invalidating the file for its siblings.
- A hash of an OOB URL names an address, not content. A binding is a downloaded snapshot,
  with validators when available.
- Combining ranges of one source requires a usable digest or a strong representation
  validator. Otherwise use one sequential attempt. If the representation changes, retire
  that `FileId` and start a new one; a stale attempt cannot write to a retired file.
- Unknown and zero sizes differ. EOF establishes a size only after protocol success and
  configured limits. Hashless OOB and missing Content-Length mean sequential writes, no
  invented random-access size, and a strong digest computed at successful EOF.
- Metadata, exact bytes and successful termination must agree. EOF or the requested length
  alone is not success. `MediaChunkTransfer`'s checks become the transport base logic, so
  there is one interpretation of success.
- Jingle keeps range hashes, content acceptance, receipt ordering and account ownership.
  Socket bytes do not replace verified protocol completion. `FileSharingJingleSession`
  stays the account-scoped pool.
- BoB payloads are small and complete, and the transport treats them as one attempt.
- XEP-0448 encrypted sources are whole-file only. Iris's `decryptToDevice` needs seekable
  ciphertext, because GCM keeps its tag at the end. The ciphertext goes to a temporary managed
  file and is decrypted on the worker, and readers wait for the verified plaintext. JET also
  excludes ranges and streaming mode.

### Several sources for one file

A publication may list several sources, and siblings add more. They can disagree: one may
serve different bytes for some ranges, and a range checksum proves little, because the source
asserts it about its own bytes. XEP-0300 defines no tree hash, so until a whole file is
assembled nothing ties a range to the announced digest. The design does not pretend otherwise.

| Evidence | What it proves | Available |
| --- | --- | --- |
| Protocol success and exact length | The bytes arrived as this source sent them | Per attempt |
| XEP-0234 range checksum | The same, against this source's own claim | Per range, Jingle only |
| Two sources' checksums differ for one span | At least one does not serve this file, but not which | When both are seen |
| Whole-file digest matches | Every byte is right, whoever sent it | At completion |
| Whole-file digest fails | At least one contributing source is wrong | At completion |

1. **Chunks may come from several sources at once.** That is what gets a transfer past a slow
   sender, so `FileSourceSelector` keeps spreading chunks by estimated completion. No source is
   trusted more than another: the next message may announce several sources at once, and any of
   them may hold a wrong copy. Downloading from only one would not help, as it could be that one.
2. **Coverage records its origin.** `file_ranges.origin` is an opaque number to the cache and a
   source row to the download. Without it, a mismatch can only discard the whole file.
3. **Range checksums apply to their own origin.** A failure withdraws that origin's span and
   counts against the source. A disagreement between sources is not a file-level error, so one
   peer cannot block a file for everyone. It is recorded, and it sets the order in the next rule.
4. **A whole-file mismatch is resolved by refetching from other senders.** With one origin, exclude
   it and refetch everything from the others. With several, test origins one at a time, those with
   recorded disagreements first, then the smallest contribution. Fetch that origin's chunks from
   other sources into temporary managed storage and compare. Chunks that match need nothing. If some
   differ, substitute them and verify the whole file. A match finishes the file and excludes that
   origin; otherwise its chunks go back and the next origin is tested. Each origin is tested once,
   so the extra download is at most about one more copy of the file, and there is no retry loop.
   If no single substitution helps, more than one source is wrong. The file is then retired and
   its publications report an integrity error. A user retry starts over, assembling from one source
   at a time, which finds a correct copy if any source has one.
5. **`Stream` readers accept this risk explicitly.** Their bytes are unproven, and a wrong span
   can reach the decoder, as with any single bad source. On a mismatch they fail, and ranges of
   an excluded origin are withdrawn at once so that later readers do not get them. Full-download
   completion, Save As, serving and joining require the completion barrier.
6. **Without a usable digest nothing is mixed.** Hashless OOB and unsupported algorithms use one
   source, and a switch restarts the file.
7. **Conflicting claims are different files.** Publications declaring different digests in one
   algorithm, or different sizes, are not siblings and share neither sources nor a `FileId`. A
   later claim cannot affect an existing file.

### Use cases

| Use case | Behaviour |
| --- | --- |
| Complete cached file, offline | Reader and cache only. No download, no network. |
| Two players and a save | Independent cursors and cancellation, one download, fair admission. |
| HTTP ignores Range | With an explicit full-download goal, one session-wide sequential attempt. Playback alone never silently downloads the whole file. Malformed partial responses remain failures. |
| Sequential transfer reaches a requested span early | Readers wake on availability. Full-download goals still wait for transport completion. |
| Empty file | Explicit zero size and successful protocol and hash checks. |
| Source failure | Retry unsatisfied work only with compatible identity; on integrity failure withdraw the span. |
| Two sources disagree | Attributed coverage, then refetching from other senders at completion (see above). |
| Publish original, paste an image, forward | Originals stay external. Generated payloads are managed from creation and held by their publication. A forward creates a new publication. |
| Account removal, view close, decoder failure | Callbacks settle once and account capabilities are revoked. Closing a view cancels its demand, not another reader's work. |
| One file in two messages or accounts | Deleting removes that publication and its sources. Bytes stay while any publication, hold or lease needs them. |
| Web view, proxy | HEAD and Range formatting belong to the proxy. Consent and size limits belong to caller policy. Neither belongs in the cache. |

Accepted requests settle exactly once, including cancellation. Admission refusal is
explicit and retains no callback. No large-media path calls `FileCacheItem::data()`.

## FileCache

`FileCache` keeps its name and becomes the single owner of managed payload per partition.
It avoids becoming a God object by keeping one small facade over private parts:

- **`FileDatabase`:** schema, migration and one connection per thread.
- **Private worker on its own thread:** payload I/O, range merging, hashing, checkpoints
  and unlinking. It takes over `MediaChunkStore`'s `DiskWorker` algorithms.
- **Facade on the GUI thread:** leases, eviction decisions, retire, RAM tier and
  availability signals.

Two API surfaces share one table. The **complete-item API** (`append`, `moveToCache`, `get`,
`remove`) keeps its contract for avatars and BoB. The **file API** is what readers and
downloads use:

```cpp
// Proposed; private to reader, download and catalog.
FileId       create(Placement, std::optional<quint64> size);  // At first demand, not at first reference.
FileId       adoptExternal(const QString &path);              // In-place share.
Lease        acquire(FileId);
Ticket       read(const Lease &, quint64 offset, quint64 bounded, RangeCompletion); // Spans and exact gaps.
QFile       *openComplete(const Lease &);                     // Direct reads of a complete file.
Ticket       write(FileId, quint64 offset, QByteArray bytes, Origin, Completion);
void         finalize(FileId, TransferEvidence, FinalizeCompletion);
FileRanges   ranges(FileId) const;
RetireResult retire(FileId);
void         rangesChanged(FileId);                           // Signal.
```

`read` and `write` run on the worker and complete asynchronously on the caller's context, even
for a hit. `openComplete` reads in bounded blocks on the caller's thread, as `proxyCache` and
serving do today. `acquire` and `retire` run on the GUI thread, which makes them atomic against
each other and against history queries.

### Independent facts

- **Availability:** `file_ranges` and an optional known size.
- **Integrity:** `file_checksums` required, `file_hashes` computed.
- **Operation:** active, paused and retrying belong to the download. The cache records only
  storage and validation consequences.
- **Lifetime:** leases in memory, `file_holds` on disk.

Complete access requires full coverage, the required integrity checks and the successful
transport barrier. Streaming before a whole-file hash is known is an explicit reader
policy; a later failure stops readers and withdraws the affected spans. Save As commits
only after the barrier, preserving an existing destination on failure. Exported output
is then user-owned.

Sparse payload length is never proof of coverage.

### Durability

Coverage rows replace sidecars; there is no lifecycle of separate files to keep in order.

1. Write bytes, synchronize the payload, then commit coverage in a transaction. Commits are
   coalesced to about one per five seconds per file and forced on pause, close and finalize.
   A lost commit causes a refetch, never a false hit.
2. Before overwriting a checkpointed range, commit its withdrawal first.
3. At completion check size, hashes and transport evidence, synchronize the payload, then in
   one transaction set `complete`, insert verified hashes and drop range rows.
4. At start check existence and size of complete files and clip partial ranges to the
   payload length. Verified facts are persistent, so nothing is rehashed at start;
   verification repeats only on demand. Missing or damaged payloads fail closed.

`QFile::flush` alone is not a power-loss protocol. Specify and test the synchronization
boundaries, and do not advertise guarantees that are not implemented. Never persist
credentials in logs or use bearer URLs as diagnostic IDs. Hash once per requirement, not
per chunk, off the UI thread with bounded queues. Bound fragmented range and checksum rows
and coalesce adjacent spans.

### Placement

| Placement | Path | Counted in quota | Removed by the cache |
| --- | --- | --- | --- |
| Managed | Inside the partition root, named from `FileId` | Yes | Yes |
| External | Absolute, with size and modification time recorded | No | Never |

An external file is validated against its recorded size and modification time before
reading. If it changed, its publication reports that instead of serving other bytes. A path
is never proof of ownership, and an original cannot become managed because a descriptor
names it.

### Large files

A non-streaming download larger than half of the `shares` quota first asks for a destination,
as a rule in `MediaDownloadPolicy`. Sequential saves use a `QSaveFile` next to the destination,
check the advertised hashes as bytes arrive and commit only after transport validation.
The destination survives failure. The export does not fill the playback cache. Encrypted
HTTP sources still require authentication scratch space before exposing any plaintext.
Automatic downloads never start above this limit, whatever the configured automatic size. Streaming stays in the cache: a leased file may exceed the quota and becomes
the first eviction candidate after release.

Full downloads reserve capacity across accounts in the active profile. Consumers of one
shared download reuse its reservation. Each private Open output needs its own space.
If the remaining budget is insufficient, Open asks for a destination, an explicit save
uses its chosen destination directly, and automatic downloads are skipped. An unknown
size reserves up to half the quota or the remaining capacity, whichever is smaller.
Crossing that limit offers a restart at a chosen destination without migrating partial data.
Cancellation, failure and completion release reservations. Completed private outputs
continue to count by their actual size until removed.

Profile-local `sharing-tmp` files reduce the available disk budget for complete and ranged
cache entries. Active temporary files have their own owners and are never evicted by the
cache. After locking the profile, Psi removes leftover transfer files from the previous
session. Explicit save destinations remain user-owned.

### Retention, removal and trash

Inactive incomplete files expire after 10 days by default. A setting changes the delay;
"Delete now" removes inactive partial payloads and reports their allocated disk bytes,
not their sparse logical sizes. Open readers and active goals pin their files. The worker
stores the last access time with range metadata and performs cleanup outside the GUI thread.

Payloads are written as sparse ranges without reserving their logical size. Before writing
past EOF, the backend must establish sparse support. An unsupported filesystem or a storage
write failure may fall back to the shared bounded RAM LRU for playback. Volatile bytes do
not enter durable coverage, cannot complete a full-download goal and disappear on eviction
or restart. Announced hashes whose complete span fits in RAM are still checked off-thread.

Each partition has one quota, so `shares` replaces the separate 50-MiB and 256-MiB limits
with one setting (default 256 MiB). Partial ranges and complete sizes count together. Eviction
takes expired files first, then the least recently used, skipping leased, held and external
files.

History references do not pin a file against ordinary pressure, and a file referenced only
by history may disappear and be fetched again. A user who wants to keep a file saves it. Only
publishing or joining adds a hold.

Retiring removes the row and its dependent rows and inserts the payload path into `file_trash`
in one transaction, then unlinks. Publications fall back to `file_id = NULL` through the foreign
key. If unlinking fails, for example a Windows sharing violation under a player Psi does not
control, the path stays in `file_trash`. Removal is retried at the next start, when a lease
ends and during idle maintenance. A managed file without a row is an orphan and is removed by
the same pass; only paths the cache generated in its own root are ever touched.

### RAM tier

Bounded memory for recently read chunks and small complete files lives in one LRU tier per
partition. It replaces `MediaChunkCache::memory_` and the retained read bytes in
`FileCacheItem`; only uncommitted writes remain staged in the item until a successful flush.
[Implementation and compatibility](file-cache-memory.md). This keeps payload bytes independent
of the lifetime of the `FileSharingItem` observing them.

### FileSharingItem lifetime

An item is created on demand from the catalog and lives no longer than the materialized
messages that need it: rows and `MessageView` hold strong references, the manager keeps a weak
map. Dropping an item is always safe, because it owns no source of truth, and any active
reader, download or publication job holds its own reference.

This comes with stage 5. Until then an item owns its transfers and media state as hidden
children, so dropping one could stop a player, and it is the only record of the sources of a
message that is not stored.

## Publishing and serving

```mermaid
sequenceDiagram
    autonumber
    participant R as Remote peer
    participant Pe as PsiAccount, personal
    participant Co as PsiAccount, corporate
    participant Rs as FileSharingResponder
    participant C as FileSharingCatalog
    participant F as FileCache

    R->>Pe: Jingle request for hash H
    Pe->>Rs: accept(personal account, session)
    Rs->>C: findServing(personal, H)
    C-->>Rs: None, only the corporate account serves H
    Rs-->>R: Same refusal as for an unknown hash

    R->>Co: Jingle request for hash H
    Co->>Rs: accept(corporate account, session)
    Rs->>C: findServing(corporate, H)
    C-->>Rs: Publication, file complete and verified
    Rs->>F: acquire lease through a FileReader
    F-->>R: Bytes through the Jingle device
```

- **Publishing own files.** `FileSharingPublication` gathers sources (HTTP upload, Jingle
  publication) and the catalog records a publication with `serving = 1`, persisted at once
  because it is an explicit user action. Publishing again replaces it. Earlier uploads are found
  through this account's publications only, so one account never reuses another's URL. In-place
  files get external placement. Generated payloads are managed and held.
- **Joining.** The user agrees to serve an already downloaded remote file. This requires a
  complete file with all announced hashes verified: XEP-0447 forbids announcing oneself before
  that, and advises against it without hashes. Joining records a publication with `serving = 1`,
  adds a hold and registers a Jingle publication. With SFS it may also send a source attachment; with SIMS
  it only answers hash requests.
- **Serving.** XEP-0234 hash requests and XEP-0358 publications both go through
  `FileSharingResponder`, and each opens a `FileReader`. Partial files are never served.
- **Publication IDs on the server.** Own announcements use a private PEP node of the account,
  which profiles running that account share. Their item IDs come from `PublicationId`, not from
  the hash as today, so one profile cannot replace or retract another profile's announcement.
- **Management.** The catalog lists serving publications per account, and a settings view
  publishes, joins and unshares. Unsharing clears the flag, removes the hold and unregisters
  the Jingle publication. Deleting a message does not unshare.

Security rules:

- **Unknown and not-shared-here are indistinguishable** for the requester: the same Jingle
  reason, and `not-acceptable` for XEP-0358.
- **Serving is the gate between accounts.** Verified bytes may be reused across accounts of a
  profile by strong digest without fetching, as XEP-0447 suggests. That shows the file locally
  and gives no remote party anything; a skipped fetch also proves nothing, since automatic
  downloads can simply be off.
- **An unverified partial file** is reachable only through publications of the account
  filling it. Another account starts its own, and the copies become one at finalize.
- **Only strong digests reuse or deduplicate** (initially SHA-256). A weak alias cannot merge
  files or let one peer poison another's file; a weak claim is fetched and verified.
- **Without usable hashes,** per XEP-0447, ignore sources attached by others and insecure
  sources. Do not fetch `disposition='attachment'` without user interaction. Asking before
  revealing an address to an untrusted party remains caller policy.
- **BoB follows the same rule:** a request on one account must not return data cached through
  another.
- **Cipher keys** in `publication_sources` have the sensitivity of the message: they go away
  with the publication and never reach logs.

## Local deletion

### Suppression

Suppression records are identity-only, scoped by account, conversation, direction and ID kind
or authority. They hold no body, caption, URL, media hash, filename, HTML or raw stanza. Trusted
archive service plus UID and origin or client IDs have different rules: XEP-0359 calls origin
IDs spoofable, and archive IDs are opaque, so never sort them or match by body similarity. The
logic lives in `HistoryArchive` functions shared by live append, MAM storage and reads.
Reused or conflicting IDs must not authorize deleting unrelated messages; `scrubStoredMessage`
already refuses ambiguous components.

Check suppression before display, durable append and decryption when identity is already
known, and again before persistence or display for aliases learned after decrypting; discard
the decoded payload then. XEP-0308 makes every correction reference the original `id`, so a
correction joins by its target. When a correction adds an alias, rows already stored under that
alias are scrubbed too. The check repeats inside the worker append transaction, because a write may be queued
while a deletion commits. Assigned stanza IDs have a derived, authority-qualified index
(`message_stanza_ids`); replay may omit these IDs without forgetting previously observed
aliases. Client/origin IDs reuse the existing message-state index.

`HistorySync` carries explicit suppressed entries, not fake XML. Preserve MAM event counts, UID
positions and indexed island coordinates while omitting deleted rows from rendering. A page of
suppressed entries is a valid cached page, not a reason to refetch. Its event positions and
coverage survive while its payload is absent. Apply the same rule to archive pages, local preload, reply resolution, the
history dialog and search, and invalidate materialized views after commit.

SQLite updates do not erase old pages, WAL, journals or backups. Evaluate `secure_delete` and
checkpointing separately, and never promise physical erasure.

### The delivered stage 3 operation

The context menu of a stored direct-chat message offers **Delete locally**. The ordered
history worker commits suppression aliases, payload/XML scrubbing and media-ref removal
in one transaction. Only then do chat views, local search, reply resolution, the history
dialog and the unread event queue discard the message. A queued append repeats the check.
No retraction is sent. Cached bytes, originals and exports are retained.

For this operation, `FileSharingPublicationSync` is already a durable cleanup mechanism:
missing links make non-serving publications orphaned, and its existing bounded sweep runs
after commit and on every startup. No separate outbox duplicates that ownership state.
The outbox in the next sequence belongs to stage 6, where a durable user choice to remove
bytes must survive unlinking the publication.

### The stage 6 extension with optional file removal

```mermaid
sequenceDiagram
    autonumber
    actor U as User
    participant V as Chat view
    participant H as History
    participant M as Cleanup pass
    participant C as FileSharingCatalog
    participant F as FileCache

    U->>V: Delete locally, optionally with cached files
    V->>H: delete(account, conversation, event id)
    H->>H: Resolve the revision component, refuse if ambiguous
    Note over H: One SQLite transaction
    H->>H: Add suppression aliases
    H->>H: Collect and drop media refs of the component
    H->>H: Scrub events and archive XML
    H->>H: Insert cleanup outbox rows
    H-->>V: Committed, remove the message from views
    H-)M: Wake after commit
    loop For each outbox row
        M->>C: release(publication)
        C-->>M: Its file, row removed unless own or serving
        opt The user asked to remove cached files
            M->>C: Any publication of any account still uses this file?
            C-->>M: No
            M->>F: retire(file)
            F-->>M: Removed, trashed or busy
        end
        M->>H: Delete the row, unless busy
    end
```

The owner check and `retire` are synchronous calls on the GUI thread, with no return to the
event loop in between. No other thread creates owners or leases, and a profile has one process,
so no reservation protocol or second journal is needed. A crash replays the
outbox, and every step is idempotent. Retiring a file wrongly cannot be worse than ordinary
eviction, which is allowed at any time: the next demand fetches again, and new owners simply
create a new `FileId`. A message still in the write queue may be missed by the check, with the
same outcome.

The UI reports logical removal separately from file outcome: removed, kept because another
owner uses it, pending because it is in use, or moved to the trash. Deletion stays committed
whatever happens to the file, and retrying cannot resurrect a message. Bytes are kept by
default. BoB thumbnails expire by their own TTL; the first version does not chase them.

## What happens to existing classes

| Existing | Target |
| --- | --- |
| `FileCache`, `FileCacheItem` | `FileCache` as above, on SQLite. `cache.xml` goes away. |
| `MediaChunkStore`, its `DiskWorker` | Algorithms move to the private worker. Class, directory and sidecars go away. |
| `MediaChunkCache` | Removed. Memory goes to the RAM tier, demand and single flight to `FileDownload`. |
| `MediaChunkReader` | Replaced by `FileReader`: bounded consumer buffer, seek, explicit demand and no autonomous lookahead. |
| `MediaChunkScheduler` | Stays, one instance owned by the manager and used by downloads. Renamed only when it moves, since it is no longer media-specific. |
| `MediaChunkTransfer` | Its checks become transport base logic. |
| `AbstractFileShareDownloader` and its three subclasses | Become `FileShareTransport`. This hierarchy is the correct boundary: one interface, one client. |
| `FileShareDownloader` | Removed. Source fallback moves to `FileDownload`, temporary files disappear, and nothing is left to wrap. |
| `FileSharingChunkSource` | Removed: typed members of `FileDownload`, catalog lookups and cache state. |
| `FileSourceSelector` | Stays in `FileDownload`, spreading chunks across sources. |
| `FileSharingJingleSession` | Stays, used by the Jingle transport. |
| `FileSharingHashJob` | Used by the worker at finalize. |
| `FileSharingStore` | Became `FileSharingCatalog`. `shared_files` is replaced by publication tables, and `url_content` moves along until `file_id` takes over. |
| New | `HistoryMediaRefs` owns the links in history, `FileSharingPublicationSync` keeps publications in line with them. |
| `FileSharingItem` | An observer per publication. Loses download, promotion and publishing. The HEAD probe moves to `FileDownload`, and automatic download decisions to caller policy. |
| `FileSharingManager` | Composition root with runtime maps. `fillMessageView` moves to a view helper, serving to `FileSharingResponder`, outgoing item creation next to `FileSharingPublication`. |
| `FileSharingPublication` | Stays, recording own publications through the catalog. |
| `FileSharingDeviceOpener` | qite adapter and playback source choice. |
| `FileSharingProxy` | Thin adapter over `FileReader`. Raw download paths go away. |
| `FileSharingMediaSave` | Explicit full-download goal followed by bounded export from the completed local file. |
| `BoBFileCache` | One view per account over one shared cache. |

## Migration

- **History refs** run in the existing upgrade pass, after `HistoryArchive::migrate` and on the
  same worker with progress. Each event with attachments in `extra_data` gets its refs in one
  transaction, so no partially covered state exists at run time. This touches history only, and
  decodes no JID on the worker, because Iris prepares JIDs through a cache without locks.
  A versioned ordinal/fingerprint index is prepared with the GUI-owned protocol snapshot;
  only old development SFS rows need a GUI compatibility pass. The publications
  follow from `FileSharingPublicationSync` after the start, as for a lost `files.sqlite`.
- **`shared-files.sqlite`** may hold the only record of a local path or of what was shared. What
  an account published is imported with `serving = 1`, recognized by `served_files` or, for an
  account from before that list, by its own JID among the peers plus a local copy. `url_content`
  moves as it is. Everything else is dropped in favour of history refs. A remote descriptor never
  becomes serving by migration. The import runs once per profile, after the accounts are loaded.
- **Complete payloads from `shares/`** keep their per-profile XML import and shared-directory
  retirement gate. **`media-files-v2` JSON sidecars and payloads are ignored.** They existed only
  in unreleased builds and are refetchable. There is no adoption or sidecar migration. New SQL
  range generations use fresh paths under the profile's `shares/ranges`; old paths are never
  treated as available or overwritten as a migration shortcut.
- **Avatars and BoB** keep working through the complete-item API. Their rows join `files.sqlite`
  under their own partitions. Each profile imports the old `cache.xml` once, copying these small
  files. Files are not deduplicated between partitions.

## Delivery stages and acceptance tests

Each stage ships on its own.

```mermaid
flowchart LR
    s0["0 Close inbound doors"]
    s1["1 SQLite foundation"]
    s2["2 Publications"]
    s3["3 Local deletion"]
    s4["4 One file store"]
    s5["5 Access layer and player"]
    s6["6 Reclamation and share management"]
    s1 --> s2 --> s3
    s1 --> s4 --> s5
    s2 --> s5
    s3 --> s6
    s5 --> s6
```

0. **Close inbound doors.** *Delivered (#1096).* Serve only hashes this account published or
   joined, with a small persistent table that stage 2 absorbs. Stop BoB answers crossing accounts
   with a per-account `BoBFileCache` view over one shared cache. *Test:* two accounts with one cached
   hash; published versus merely cached; joined; unknown and not-shared answers identical.
1. **SQLite foundation.** *Delivered (#1099).* Write characterization tests for `FileCache` first,
   as it has none. Add `FileDatabase`, move persistence and payload roots under the profile, and
   import `cache.xml`. Behaviour is unchanged. *Test:* avatars and BoB across restart, TTL,
   undeletable items, interrupted import, two profiles running at once.
2. **Publications.** In two steps:
   1. *Delivered in #1100.* Catalog and tables, media refs written with the history row, backfill, the sync
      between the two, retiring `shared_files`, no descriptors in sidecars and `cache.xml`. *Test:* a message
      not stored leaves nothing, MAM duplicate, restart, lost `files.sqlite` heals, sibling source
      union, deleted source gone, nothing served without an explicit decision.
   2. *Delivered in #1100, incorporating #1101.* SFS descriptors in `MessageFileShares` and `HistoryMessageExtras`. *Test:* SFS
      through history and catalog, and the no-hash and `disposition='attachment'` rules.
3. **Local deletion.** *Delivered in #1086.* Suppression, ingress checks, explicit hidden
   `HistorySync` positions, the delete transaction, publication reconciliation, and the
   *Delete locally* action keeping bytes. The cleanup outbox is deferred to stage 6 because
   the existing orphan sweep already recovers publication release after a crash.
   *Test:* correction before original, future corrections, new archive UIDs, ambiguous IDs, restart,
   rollback, both directions, account and conversation isolation, history, search and reply
   adapters, no XEP-0424 stanza.
4. **One file store.** In two reviewable parts:
   1. **Placement and retirement.** *Delivered in #1117.* Explicit managed/external placement, unique payload generations,
      commit-before-unlink trash, real empty files and removal of runtime `link` metadata.
      [Implementation and compatibility](file-cache-placement.md).
   2. **Range storage and disk accounting.** SQL range/checksum checkpoints, a worker owned by
      `FileCache`, shared disk budget and retirement helpers. Old `media-files-v2` is ignored.
      `MediaChunkCache` temporarily keeps its reader/scheduler interface, so consumers do not change.
      [Implementation and compatibility](file-cache-ranges.md).
      *Test:* empty files, restart at each commit
      boundary, damaged payloads, withdraw before overwrite, quotas, in-place files outside the quota,
      no rehash at start, trash retry, memory and I/O bounds.
   3. **Shared RAM tier.** Generation/span keys, one byte-bounded LRU for complete and range
      reads, and removal of the chunk adapter's separate payload and coverage maps.
      [Implementation and compatibility](file-cache-memory.md). Unknown-size resources and
      transport-finalization evidence remain access-layer work.
5. **Access layer and player.** `FileDownload`, `FileShareTransport`, `FileReader`; proxies, save
   and responder as clients; several-source rules; deduplication at finalize; large-file
   destinations; qite contract; playback source choice; external player tracking. Remove
   `FileSharingChunkSource`, `MediaChunkCache` and `FileShareDownloader`. The delivered access-layer slice is described in [FileReader and download goals](file-reader-download.md).
   The proxies use `FileReader`; loopback HTTP remains a
   fallback for unresolved identities and GUI-thread GStreamer reads. Known-size FFmpeg playback
   uses the device path with an abort-before-teardown contract. Items become observers with a bounded lifetime.
   *Test:* an item goes with the last message showing it and comes back for a later read; audio and
   video with seek and stop during a
   stall, before and after; player plus save on one file; independent cancellation; early delivery
   from a sequential transfer; HTTP without Range; real Jingle completion; account removal; reuse by
   strong digest across accounts; a weak claim fetched, then one payload; chunks from two sources at
   once; a wrong source identified with one and with several origins; conflicting range checksums
   not blocking a file; bounded recovery; a user retry with two wrong sources. The device probe runs on every CI platform, and its result enables the device path per
   platform, including `abort()` before teardown.
6. **Reclamation and share management.** Optional byte removal at deletion, result reporting,
   settings view for publishing, joining and unsharing. *Test:* shared files across accounts,
   originals untouched, in-use file, sharing violation retried after restart, stale callbacks,
   no resurrection.

Keep the existing `HistoryArchiveTest` and the `tests/filesharing` coverage while their subjects
exist. Helper tests do not prove end-to-end behaviour, so add tests at these boundaries before
removing old paths.

## Impact on Iris

The design requires no Iris change. Psi already has what it needs:

| Need | What Iris provides |
| --- | --- |
| Deciding who may fetch | The decision is made in Psi, in `client_incomingJingle`. |
| Publishing, joining, unsharing | `PublicationManager`: register, unregister, announce, retract. Unknown IDs get `not-acceptable`, and the check order avoids leaking which IDs exist. |
| Fetching ranges with checksums | Streaming mode, `remoteChecksumReceived`, `payloadVerified`, `FileSharingJingleSession`'s BUNDLE reuse. |
| SFS | `Message::fileSharings`, `attachedFileSources`, `attachToId`. Psi's extractor and `HistoryMessageExtras` still need to use them. |
| Encrypted sources | `decryptToDevice`, whole-file only. |

Two things Iris constrains rather than changes:

- **Serving reads must not return 0 early.** `jingle-ft` treats a 0 read as EOF or failure, and
  although its comment says it comes back on `readyRead`, nothing connects that signal for the
  source device. Complete files are read directly, so serving works as is. Serving partial files
  would need that fixed first.
- **JET excludes ranges and streaming mode,** so a JET source can only be a whole-file attempt.

One optional change, deferred: `JT_BoBServer` answers from everything cached, including data this
account merely received. A per-account `BoBFileCache` view closes the leak between accounts without
touching Iris. Answering only what this account itself published requires `BoBManager` and `BoBCache` to
tell the two apart, which is a small API change.

Any Iris commit means a gitlink bump, and Linux CI builds the bundled Iris until that commit is a
tagged release. A new API also means raising `iris.minimum_version` for builds against an installed
Iris, so such a change waits for an Iris release.

## Deferred

1. **Audience of a publication.** Today a hash acts as a capability inside the account. Jingle
   publications do not say who they are for, and an unencrypted HTTP URL can be forwarded to anyone,
   so limiting a publication to a contact or room needs its own design.
2. **Source attachment for joins.** XEP-0447 relies on XEP-0367 and still marks that section TODO.
   Joining first means answering hash requests only.
3. **Early detection of bad sources.** Comparing a small span already held against a new source at
   a switch would catch most disagreements before completion. The rules above are correct without it.
4. **Verified streaming.** It needs a tree hash, which XEP-0300 does not define.
5. **Views addressed by publication.** Per-message captions and revocation of one message's URL
   would need it. The links in history are already there; see
   [from message to publication](#from-message-to-publication).

## Protocol references

[Corrections (XEP-0308)](https://xmpp.org/extensions/xep-0308.html),
[stanza IDs (XEP-0359)](https://xmpp.org/extensions/xep-0359.html),
[MAM (XEP-0313)](https://xmpp.org/extensions/xep-0313.html),
[retraction (XEP-0424)](https://xmpp.org/extensions/xep-0424.html),
[SIMS (XEP-0385, Deferred)](https://xmpp.org/extensions/xep-0385.html),
[SFS (XEP-0447)](https://xmpp.org/extensions/xep-0447.html),
[encrypted SFS (XEP-0448)](https://xmpp.org/extensions/xep-0448.html),
[Jingle file transfer (XEP-0234)](https://xmpp.org/extensions/xep-0234.html),
[Jingle publishing (XEP-0358)](https://xmpp.org/extensions/xep-0358.html) and
[Bits of Binary (XEP-0231)](https://xmpp.org/extensions/xep-0231.html).
XEP-0300 lists the hash algorithms.
Local suppression is client storage policy, not remote retraction.
