# Contact settings

Each PsiAccount owns one ContactSettings object. Call it from the GUI thread.
Use an existing canonical bare JID. Never truncate a room occupant JID to
store a private preference for the person behind a nickname.

## OMEMO rooms

Choose OMEMO in the room encryption menu, then Extra → OMEMO version.
On a legacy-only server choose the profile first, then enable OMEMO.
Default removes the override and currently selects OMEMO 2. A saved selection
applies to outgoing messages for this account and room, including after
leaving and rejoining. A profile change cancels pending room sends. Incoming
messages can use either profile. Legacy protects the message body only.
Corrections and operations requiring full-content protection fail.

The roster paint path can read typed values such as
`account->contactSettings()->roomProfile(jid.bare())` synchronously. Keep
frequent reads in sparse typed columns. A missing entry returns the default
without allocating a row. The core uses the empty owner namespace.

## Plugins

Implement ContactSettingsAccessor and list it in Q_INTERFACES. The host
binds the namespace to the plugin's short name. The integer account handle
is resolved to a live PsiAccount before every operation.

```cpp
using Life = ContactSettingsAccessingHost::Lifetime;
host->setContactOption(account, bare, "highlight", false, Life::Roster);
const auto overrideValue = host->contactOption(account, bare, "highlight");
bool highlight = overrideValue.isValid() ? overrideValue.toBool() : globalHighlight;
host->setContactOption(account, bare, "highlight", QVariant()); // reset
```

Values may be bool, signed or unsigned 32/64-bit integers, double, QString,
QStringList, QByteArray or QDateTime. Keep them small. All overrides are
resident in memory. Do not store secrets. contactOptionChanged reports
changes to this plugin's keys while enabled.

- Session lasts for the lifetime of the account object, including reconnects.
- Roster ends on a server removal or absence from a successful full refresh.
- Persistent survives roster removal and room exit.
- Expiring takes an absolute UTC deadline in milliseconds since epoch.
  Reads stop returning the value at the deadline. Physical cleanup is periodic.

Removing the account discards all scopes. Replacing a persistent value with
a session value deletes its persisted copy.

## Persistence

The profile data directory holds one contacts-<hex account ID>.sqlite file
per account with persisted overrides. Opening an existing account loads its
values once. The first mutation starts a 150 ms batch window. The worker
commits an SQLite transaction with WAL and synchronous FULL. Failed changes
are merged behind newer edits and retried. Normal shutdown waits for pending
work. A crash can lose edits that have not committed. A successful setter
means the in-memory override was accepted. Call flush() only at a durability
boundary where blocking is acceptable.

## RTT sharing

The outgoing RTT flag belongs to the account and a direct roster contact's
bare JID. A deliberate toggle enables sharing across resources and future
chats. Removing the contact clears the opt-in and revokes queued deliveries.
A missing setting means off. Non-roster chats keep their window-local choice.
Self chats, rooms and room occupants do not use this preference.

Once sharing is enabled under encryption, the saved setting requires encryption.
Opening the conversation in plaintext leaves the action unchecked. Explicitly
turning it on there grants fresh consent. The RTT controller still verifies
capabilities, connection, destination and full-content protection on delivery.
Only the policy is stored. Drafts and incoming packets stay out of this store.

## Upgrading existing profiles

Back up the entire profile with Psi closed. Include the contacts-*.sqlite
files when moving a profile. Older releases cannot read these overrides.

The first account load imports the following preferences from accounts.xml.
A single transaction commits the rows and the import marker. Only then may
the next account save omit the old fields. An interrupted save can leave
stale XML, which the marker prevents from overwriting newer choices.
If an existing database cannot be read, the selector shows an unavailable
policy until a choice is made for this session. Psi keeps the XML for retry
and does not write to the unreadable database.

- Always Visible uses a roster-scoped set. A cold or incomplete roster
  snapshot does not remove entries.
- Encryption methods persist across roster removal. An explicit empty method
  means plaintext. Keep unknown plugin IDs even while the plugin is missing.
  Only absent choices consult the legacy PGP and OMEMO lists and defaults.
  OMEMO imports its two buddy lists separately when its database opens.
  The old tables remain intact. Keys and device trust stay in their own stores.
- Room history logging survives leaving a room. Removing the bookmark
  still clears the flag. This preference does not move or delete messages.

### Device-local conference bookmarks

Only the two local autojoin overrides move into contact settings. They have
their own import marker so profiles upgraded before this change still import
both lists. The key is the canonical bare room JID within one account.
An absent row follows the server. A local-only entry keeps its optional
nickname, including slashes, and takes precedence over an exclusion. As
before, the current server bookmark supplies the actual join nickname and
password. The stored local nickname is never copied over a server edit.

Roster changes and temporary absence from the server list do not clear
overrides. Explicitly removing the bookmark locally clears its override and
history preference. If contact settings cannot be read, skip automatic joins
because a local exclusion could be missing. Manual joins remain available.

### Automatic resource selection

For direct roster chats, toggling AutoJID stores an account-specific
override until roster removal. Toggling back to the profile default removes
it. The profile default still includes the editable comma-separated
`options.ui.chat.default-jid-mode-ignorelist` for current and future accounts.
Selecting a specific resource in a chat window remains temporary. Room
occupants never share a preference under the room address.

### Direct message history

Open **Save chat history** in the contact menu. **Use account setting** removes
the override. **Always** enables local logging even on an account with logging
off. **Never** disables future local writes, including MAM page persistence,
and asks the server to avoid archiving outgoing messages using XEP-0334.
The hint permits offline delivery and cannot force remote archiving policy.
Stronger no-store hints still apply. Prior history stays intact. Overrides
survive removing the contact. Rooms and private occupants retain their own
policies.

Plugins can implement HistoryAccessor to enqueue a short local text note
for a bare JID. The host enforces the effective history policy, labels the
source, limits the text to 4096 UTF-16 code units and caps retention at seven
days. The history worker commits the deadline with the note, then purges due
notes at startup and once per minute. Notes do not acquire MAM identities.

## Other local data

| Data | Existing owner and key | Recommendation |
| --- | --- | --- |
| Manual avatar | `AvatarCache::importManualAvatar` in `src/avatars.cpp`, bare JID shared across the profile | Keep image data in the avatar cache. Decide whether overrides should remain shared before moving any reference. |
| Custom status icons | `PsiIconset` applies `options.iconsets.custom-status` regular expressions to bare JIDs | Keep matching rules separate from individual overrides. |
| Roster snapshot and groups | `UserAccount::toOptions` in `src/psi_profiles.cpp`, `roster-cache` and `group-state` | Separate server snapshot and group UI state. |
| Key bindings and trust | Account `pgp-key-bindings`, OMEMO device storage and OTR identity storage | Keep in identity-aware stores. A room nickname is not a durable identity. |
| History, MAM state and files | `EDBSqlite`, `HistoryArchive`, file and avatar caches | Keep indexed data and content in their own stores. |

### Plugin review

- Watcher stores JIDs, enabled flags and sound files in parallel plugin lists.
  Preserve profile-wide defaults when introducing per-account overrides.
- History Keeper stores `clear-history-for` as JIDs. Its cleanup opens individual
  `.history` files, whereas `EDBSqlite` uses `history.db`. Moving the flag alone
  would leave SQLite messages untouched. Define account scope and archive
  behavior before implementing any deletion.
- Stop Spam stores account-qualified `UnblockedByAccount` exceptions and a
  separate rule list. Its existing expiration is based on a shared timestamp.
  Per-entry expiry would change behavior.
- Auto Reply and Message Filter include list or rule semantics. Keep pattern
  matching and rule order separate from exact bare-JID preferences.
