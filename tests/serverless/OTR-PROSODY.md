# Live OTR through Prosody

Automatically runs on pull requests changing the encryption controller or
its own/shared runtime test infrastructure. Otherwise use Actions → Encryption
Prosody runtime → Run workflow, with suite otr or all. The plugins source commit
from the dependency lock is used by default, with an optional revision
override. OTR shares one Psi build with OMEMO and OpenPGP. Ordinary platform
CI does not run this live suite.

The real Psi executable loads the real plugin. Alice uses a disposable
profile and the existing GUI probe. Bob is an independent Iris XMPP
connection with either the existing QCA-OTR peer or a libotr 4.1.1 peer
(using libotr's public messaging API and independently generated keys).
Both initiation directions run against fresh loopback-only Prosody servers.
Two queued sends, authenticated replies, absence of plaintext on the wire
at the peer, and UI rendering/selection are asserted. Logs are retained
on failure. The legacy peer is libotr itself, not a historical Psi binary.
It sends no EME or XEP-0364 advertisement. Its authenticated HTML reply
contains both escaped literal markup and a formatted span; the GUI probe
requires the literal tags to survive and the formatting tags to disappear.
The QCA peer continues to assert literal XEP-0364 payload rendering.

This is a first smoke suite, not a full replay, reconnect, multi-resource,
SMP, or cross-platform interoperability suite. No production code hooks.
