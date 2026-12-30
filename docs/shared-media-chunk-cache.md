# Shared file storage and media ranges

Remote media with a known size and content hash uses the existing shared range
cache for playback and explicit saves. Network requests remain bounded, but their
payloads now go directly into one result file. All readers, seeks and saves for
the same account and immutable file identity share its downloaded ranges.
Unknown-size transfers retain the ordinary downloader.

`FileSharingChunkSource` uses Psi's existing downloader, HTTP support and Jingle
session pool. There is no additional signaling or transport stack.

## Publication and download policy

The following is the design for protected Jingle publications, not a description
of the existing HTTP-only encrypted publication path. It uses the same
`FileSharingCatalog`, downloader and Jingle session pool, not another cache.

A publication is an independent authorization record. Multiple publications of
the same immutable file may refer to the same cached bytes without inheriting
each other's permissions. A file hash identifies bytes; it does not authorize
their retrieval. A received descriptor or a cached copy is not permission to
serve it.

| Access policy | Authorized requesters |
| --- | --- |
| LinkOnly | Holders of the publication's unguessable access capability |
| SameServer | Valid XMPP JIDs with the same domain as the serving account |
| Public | Any valid XMPP requester |

OMEMO publications additionally restrict access to specific bare JIDs.
Each grant also has an encryption policy.

| Encryption policy | Behavior |
| --- | --- |
| Disabled | Do not initiate E2EE; accept a compatible protected request (internal API only) |
| Preferred | Prefer authenticated E2EE; permit plaintext only when no compatible protection is available before negotiation |
| Required | Require authenticated E2EE before exposing bytes, regardless of the mutually supported method |

The sharing dialog exposes one checkbox, "Require encrypted file transfer"
(checked = Required, unchecked = Preferred), and an independent availability
choice (LinkOnly, SameServer, Public). Default to Required and LinkOnly for
encrypted chats. No transport or encryption-method selector is exposed. Public
availability never implies a plaintext transfer.

A publication stores the protection policy, not a pinned encryption method.
For HTTP, select the file cipher and protected key-delivery mechanism at upload
time using the chat's encryption context. An encrypted chat still prefers an
encrypted HTTP source even when the checkbox is cleared. A Required
publication must not publish plaintext HTTP, OOB, or BoB sources, nor reuse
such URLs from other publications. Existing AES-GCM uploads remain ciphertext
with their key carried in encrypted message content. Ordinary HTTP upload
cannot enforce a SameServer requester restriction; omit that source unless
the service actually enforces the selected scope. An unguessable HTTPS URL
is a bearer capability, not proof of an XMPP identity.

For Jingle, select a mutually supported registered encryption mechanism at the
time of each transfer, preferring the current chat's method when compatible.
The chat method is only a hint, never a publication restriction; a different
trusted mechanism may protect a later transfer. Iris chooses native
authenticated DTLS or JET as appropriate. After a mechanism has been selected,
authentication or key-exchange failure is terminal, even under Preferred.
Never retry in plaintext after a cryptographic failure. Capabilities report
what the peer supports, not what a publication requires.

The requirement applies to the protection of the actual bytes and the
authentication of the peer, not merely to a TLS connection to an upload
service. A public key or public access capability cannot by itself authenticate
the file's origin; preserve and verify the authenticated content identity.

### Identity, access capability and ranged requests

Use the existing publication catalog for durable policy and keep the storage
identity (content hashes) separate from publication identity. Migrate existing
served records as public, non-enforced publications; do not invent restrictions
that would break previously shared links. Create a separate random capability
for LinkOnly instead of deriving it from a hash. The secret is not a JET key:
JET derives fresh encryption material for each content, whereas a publication
capability authorizes future downloads. Never log it, put it in a discoverable
PEP item, or merge it into ordinary/public source lists.

[XEP-0358](https://xmpp.org/extensions/xep-0358.html) has an opaque publication ID
and a sender-initiated session request. It can identify a publication, but its
plain IQ is not a confidential proof of capability possession against the
XMPP server. [XEP-0234](https://xmpp.org/extensions/xep-0234.html) permits
authorization checks and refusal of unavailable files, without specifying an
access model. The current receiver-driven range requests must remain usable
without a new session for every range. A capability-aware direct request needs
a negotiated extension or a protected signaling exchange that binds proof to
the publication, peer and session/content. Do not send a reusable secret as a
plain IQ if access is intended to be secret from the server. The exact wire
representation must be specified and tested before enabling LinkOnly serving;
a bare hash request never grants LinkOnly access.

The responder resolves a single served publication before looking up cached
bytes, verifies the requester and its required encryption policy, and applies
the same checks for each subsequent content-add. The JinglePub factory and
direct file responder must enforce the same policy. BUNDLE reuse does not
authorize another file. A session may pool ranges only when their peer,
publication authorization, negotiated method and protection policy are
compatible. No plaintext fallback after a failed authentication; no silent
fallback to an unrelated public publication when resolving a restricted link.

### Unified Jingle serving path

Both JinglePub and receiver-initiated file requests use the same
account-bound lookup and source-opening helper. Iris remains responsible for
negotiating and enforcing transport protection; Psi owns publication
authorization and local storage.

```mermaid
flowchart TD
    PUB["JinglePub factory"] --> RESP["FileSharingResponder<br/>Shared protection policy and source opening"]
    DIRECT["Direct Jingle request / content-add"] --> RESP
    RESP --> LOOKUP["FileSharingManager::servedFileLookup"]
    LOOKUP --> CAT["FileSharingCatalog<br/>Resolve and authorize one publication"]
    CAT -->|Authorized| CACHE["Existing file cache / local file"]
    CAT -->|Denied or unavailable| DENY["Refuse request"]
    CACHE -->|Readable bytes| DEVICE["QIODevice"]
    DEVICE --> IRIS["Iris Jingle<br/>Negotiated transfer protection"]
```

The same lookup is called again immediately before opening the source device.
A cached file path or a stale JinglePub announcement grants no independent
serving authority. No separate JinglePub file registry or cache is needed.

One-to-one OMEMO shares register an ephemeral JinglePub factory on the
publishing resource. A random publication ID selects a catalog entry bound
to the recipient bare JID. The ID alone grants no access. Both sides require
OMEMO protection. A start response binds one incoming offer to the account,
full publisher JID and SID. Each range uses a separate session. Restarting
the publisher currently invalidates these links. LinkOnly remains disabled.

For OMEMO 2 group chats the initial grant denies every request. Only a
successful encrypted send can set its recipient list, once, for the same
account, room and publication ID. The list contains remote members from
that send, excluding those Iris reported as uncovered. Later joins do
not expand it. A failed or cancelled send leaves the grant closed. Room
transfers use the publisher's real XMPP resource and require OMEMO.
The room announcement carries the protected sources in SFS and SIMS.

For a direct Jingle-only file the encrypted body carries the XEP-0358 start URI
with Psi-specific size, sha256, name and type parameters. They allow
Legacy OMEMO peers running this version of Psi to reconstruct a file card
without SCE. OMEMO 2 also carries SFS and SIMS. If HTTP succeeds, the
standalone XEP-0454 body remains unchanged.

### Distributed serving

A compatible recipient may become a source after it has verified the bytes.
It inherits the original publication policy rather than publishing cached bytes
under a new weaker policy. For MUC this allows members to fetch from other
members without maintaining a mutable roster ACL. Source announcements must
preserve the publication identity and protection requirement; a policy received
with the original encrypted reference is retained independently of cached
payloads. Do not advertise an unverified or incomplete cache as a full source.
The policy can be enforced by each serving client only: after decryption a
recipient can deliberately redistribute bytes, and this design is not DRM.
[XEP-0448](https://xmpp.org/extensions/xep-0448.html) similarly restricts the
sources that a compliant client adds to an encrypted file reference.

Implementation order: Iris policy and authentication/transport negotiation,
durable per-publication policy and authorized lookup, capability-aware
signaling and direct range requests, source propagation, then publication UI.
Do not expose a mode before every serving path enforces it.

## Payload and sidecar

Files live in `shares/media-files-v2` under Psi's data directory:

- `<key>.data` is the payload at its final byte offsets, without chunk headers.
  Holes are unavailable data, not downloaded zero bytes. NTFS files are marked
  sparse when supported; other filesystems retain their normal behavior.
- `<key>.json` is the only sidecar. `QSaveFile` atomically replaces it after a
  checkpoint. It contains the exact size, sorted downloaded ranges, received
  checksums, supplementary signaled metadata and any integrity error.
- The key hashes the account-scoped content identity and advertised total size.
  It does not depend on network request sizes, chunk boundaries or source URLs.
  A changed fetch granularity can therefore reuse the same partial file.

The version 2 JSON layout is:

```json
{
  "version": 2,
  "size": "32",
  "ranges": [["0", "8"], ["16", "16"]],
  "checksums": [
    {"offset": "8", "length": "16", "algorithm": "sha-256", "digest": "BASE64"}
  ],
  "metadata": {"name": "sample.bin", "media-type": "application/octet-stream"},
  "error": ""
}
```

Ranges are `[offset, length]`. Integers are decimal strings to preserve all 64
bits in JSON. Adjacent and overlapping ranges merge. Checksums retain their own
offsets and lengths independently of those merges. Metadata also preserves the
signaled file XML, sources and available thumbnail/waveform information.

Before overwriting available bytes, the worker checkpoints their invalidation.
It then writes and flushes the payload, merges availability, verifies any newly
covered checksum spans and checkpoints the result. A transfer is not reported
as stored when a disk write or sidecar commit fails. Startup reloads the sidecar
and rechecks fully covered hash spans. Unsupported sidecars and truncated
payloads are not advertised as available. The old `media-chunks-v1` records are
not migrated or deleted by this change.

## Verification and user retry

Whole-file hashes from SIMS metadata and range hashes from Jingle offers and
late checksum messages enter the same checksum list. Each hash is verified when
all bytes in its span have arrived. Disk I/O and hashing run on the existing
`shared-media-cache` worker thread; callbacks and UI updates return to the
application thread. The application supplies Iris's hash implementation, so
verification uses its supported XMPP algorithm names.

A mismatch removes the entire checksum span from availability, persists an
error and stops readers and saves for that file. Bytes outside the failed span
remain available for a later retry. There is no automatic retry or switch to
another source after an integrity failure. Explicit playback retry or a new save
request clears the halt and fetches only the missing ranges. Conflicting hashes
for the same span and algorithm are retained and reported as an error; retry
cannot make contradictory checksums agree.

Downloaded bytes can be consumed before a larger, still incomplete hash span is
verifiable. Completion and a successful explicit save require the entire file
and all received applicable checksums to pass. An integrity error also stops an
already open native player and prevents serving the failed payload as a source.

## Scheduling, sources and retention

- Fetches align to 4 MiB boundaries. Each fetch subtracts the already downloaded
  extents and requests only its holes. Seek requests take priority over ordinary
  continuation. Readers keep a 64 KiB consumer buffer and at most three chunks of
  lookahead within their requested range.
- At most four shared fetches run simultaneously, also limited to four per account.
  A newly encountered source is probed; later selection estimates completion
  time from measured throughput and its active request count. Available sources
  may therefore supply different ranges concurrently. Existing HTTP/Jingle
  fallback remains responsible for trying another usable URL after an ordinary
  source failure. This is source selection, not bandwidth reservation.
- The complete bounded transfer must succeed before its payload is committed.
  Jingle success includes its existing checksum validation. A server ignoring
  Range switches to one shared sequential transfer; that transfer writes bounded
  blocks into the same payload and sidecar. Concurrent requests join it. A wrong
  partial range is an error, rather than an unrestricted-download fallback.
  This fallback waits for full transfer validation before satisfying its waiters.
- Canceling a reader detaches its waiter; a shared fetch survives other consumers.
  The scheduler retains admission until an orphaned transfer acknowledges
  cancellation. At most 256 read callbacks are retained.
- Active readers and fetches pin their files against eviction. Explicit saves
  set `retain-partial` metadata, preserving unfinished progress after cancellation
  and restart. Integrity failures are also retained until the user retries.
  Disposable files use whole-file LRU eviction, with a soft 256 MiB payload
  budget and 2048-entry limit. Published sources are retained too. Pinned files,
  retained partial downloads, failed files and a sole oversized file can exceed
  those limits. RAM holds at most
  16 MiB of cached payload in addition to active transfers and reader buffers.

Once complete, Qite initializes native playback directly from the payload file.
Replay resolves the original shared-file identity again, so completion during
the first HTTP playback is picked up on replay. Browser-based WebEngine media
continues to use HTTP; the proxy serves the same completed file from disk.

A completed receiver can serve incoming file requests and use the existing
explicit publication path to advertise its own source. SIMS supports several
source references for the same file. This change does not send unsolicited
announcements or invent a protocol for advertising partially available pieces.

## Protocol and session ownership

HTTP Range handling follows [RFC 9110](https://www.rfc-editor.org/rfc/rfc9110.html#section-14).
Jingle ranges and late checksums follow
[XEP-0234](https://xmpp.org/extensions/xep-0234.html); hash identifiers follow
[XEP-0300](https://xmpp.org/extensions/xep-0300.html). Shared-file references and
multiple sources follow [XEP-0385](https://xmpp.org/extensions/xep-0385.html).

`FileSharingJingleSession` owns the request queue independently of downloader
lifetimes. Requests to the same full peer JID reuse a negotiated BUNDLE via
content-add`. `setKeepTransportUntilReceipt()` preserves the previous member;
`setReceiptDeferred()` holds its receipt until the successor's BUNDLE extension
is accepted and committed, not until its data channel becomes active. Waiting
for the latter can deadlock the handover. With no successor the receipt is
released promptly. Peers without BUNDLE retain separate sessions. The storage
worker has no knowledge of Jingle sessions.

### Capability discovery before a new session

Before preparing an outgoing session, Iris requests disco through
`CapsManager::resolveCaps` or joins an existing lookup for the advertised
caps node. Jingle waits up to five seconds per full JID and advertisement. Verified cached capabilities and negotiated
BUNDLE handovers need no wait. A failed lookup or missing advertisement
allows immediate IBB fallback. The Iris Jingle manager remembers up to 64 unresolved
peers across queue teardown and clears the entry on a caps change.

Timing out releases the session while Iris continues discovery. An IBB offer
forced by missing capabilities never trains the transport preference. A late
verified reply can therefore enable ICE on the next independent range without
interrupting an active transfer.

### Range handover during playback

```mermaid
sequenceDiagram
    participant S as Remote file sender
    participant R as Psi file receiver
    Note over S,R: Existing ICE/DTLS/SCTP association, content A
    S->>R: Range A payload
    opt JET protection (planned for ranged transfers)
        S->>R: Range A GCM tag
        Note right of R: Authenticate range A
    end
    Note right of R: payloadVerified()
    Note over S,R: Receipt A deferred; keep association alive
    R->>S: content-add (range B, same BUNDLE)
    S->>R: content-accept (range B)
    Note right of R: Commit BUNDLE extension
    Note right of R: acknowledgeReceived() for A
    R->>S: received (content A)
    Note over S,R: Retire A, preserve association for B
    S->>R: Range B payload (when channel is ready)
```

The receipt is a protocol-level acknowledgement, distinct from payload
verification. The sender keeps the content alive until the receipt exchange
(or another protocol-defined terminal outcome). If the successor is rejected
or canceled, release the predecessor's receipt rather than strand it.

The local player reads plaintext through the existing file reader/cache;
the remote peer sees ordinary XEP-0234 range transfers. Neither endpoint's
Jingle implementation needs to know that the request serves a player.

JET remains separate from storage policy. Iris currently authenticates JET as a
whole-file stream and rejects ranges/streaming hooks. The optional JET step in
the diagram describes the intended extension, not a currently supported
combination: each known-length range content gets a fresh key/IV, and its
authentication tag must be verified before `payloadVerified()`. The deferred
receipt and BUNDLE handover remain unchanged. Plaintext local checkpoints do
not permit reuse of an existing GCM record or key/IV for a new range.

The scheduler originates from
[AnyKeep PR #156](https://github.com/Ri0n/AnyKeep/pull/156), reviewed at
`db77d42ef791225839d03ecb0c62cd06462b31e3`; Psi keeps its own storage format and
existing transports.

## Validation

`tests/filesharing` covers merged out-of-order ranges, one payload plus one
sidecar, restart, late checksums, conflicting announcements, corruption,
invalidation of a complete hash span, explicit repair of only missing holes,
worker-thread hashing, source selection, active-file retention, quotas,
cancellation, admission, saves and bounded-transfer validation.

With bundled Iris, `filesharing_jingle_session` exchanges actual ICE/DTLS/SCTP
data between two loopback clients. Three queued ranges use one session and two
`content-add` exchanges; without BUNDLE they use three sessions. A canceled
queued request does not start. Finished predecessors retire while their
successor remains live, and both endpoints eventually destroy their sessions.
The test skips when the required backend is unavailable.

Qite playback tests cover a delayed HTTP response, switching replay to a
completed local file, and stopping on source integrity failure until an explicit
retry. Live multi-peer throughput and WebEngine playback still need an end-to-end
check with actual peers. Enable `psi.filesharing.chunks.debug=true` in Qt logging
rules to inspect fetch offsets, lengths and errors.
