# mod_muc_stay

This optional Prosody 13 module runs on **the account's VirtualHost**. It keeps a directed XEP-0045 presence for each explicitly selected room. A disconnected account appears online in that room, even after the last device logs out. The module does not sign in a client or publish contact-list presence. No changes are needed on the room service, but the service must allow multiple resources of the same account under one nickname for interactive use.

## Setup

Install this directory under a Prosody plugin path. Enable the following modules alongside the existing ones on the account host.

```lua
VirtualHost "example.org"
    modules_enabled = { "pep"; "private"; "bookmarks"; "muc_stay" }
    muc_stay_max_rooms = 50
    muc_stay_ping_interval = 120
```

Use persistent PEP storage. Enable MAM on the MUC component if you control it and want history while disconnected. Test with a disposable account before enabling this on a shared host.

In Psi, edit a conference bookmark, specify a nickname and select **Stay online on server (join here on demand)** under **Auto join**. Open the room normally to join with that nick. Closing Psi leaves the server resource in place. Change the mode to **Never** or delete the bookmark to release it. An already open client session can still be in the room until you close it.

## Protocol and limits

The account host advertises the private feature `https://psi-im.org/protocol/muc-stay/0` via disco. Psi publishes this opt-in inside a private XEP-0402 item.

```xml
<conference xmlns="urn:xmpp:bookmarks:1" autojoin="false">
  <nick>Sam</nick>
  <extensions><stay xmlns="https://psi-im.org/protocol/muc-stay/0"/></extensions>
</conference>
```

* Standard autojoin alone never enables server presence. Legacy XML bookmarks cannot express this choice. A client that discards the extension when rewriting a bookmark disables the server resource.
* The module maintains a bounded per-user index of room IDs and dedicated full JIDs. It rereads the bookmark at startup. The optional room password is sent to the room in the join request. The module never needs the account password. The resource prefix `muc-stay-` is reserved.
* Saving the bookmark confirms storage only. A room can reject entry, for example because the nickname is taken. Toggle the mode off and back on after fixing the issue. The server respects kicks and bans. Self-pings check for lost occupancy.
* The room and the account server still exchange traffic. The client avoids the room roster and live presence stream until it actually joins. Opening a room uses normal MUC roster delivery and existing Psi history handling. Clients can fetch missed public messages only within the room's MAM permissions and retention window.
* This is presence only. The server resource discards its message copies. It does not provide push, unread counts, or private-message delivery. **Private messages sent to the nick while no real client is joined can be lost.** Use the account JID for reliable direct messaging. A persistent nick is visible to room occupants and may disclose the account JID under the room's usual anonymity rules.
* The room chooses the visible status when several resources share the same nick. The server resource reports available with no status text. The module does not emulate a device's capabilities.

## Integration tests

Run as a regular user with Prosody 13, Python 3 and GNU timeout available. The test creates disposable accounts, a loopback server and a persistent room. It restarts Prosody twice. Set an absolute path to the built client to include the offscreen Psi autojoin test.

```sh
PSI_BIN=/absolute/path/to/psi bash contrib/prosody/mod_muc_stay/tests/run.sh
```
