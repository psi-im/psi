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

## Existing local data and migration boundaries

This inventory describes the Psi core and the plugin sources pinned at 1.6.11.
It does not migrate the following data.

| Data | Existing owner and key | Recommendation |
| --- | --- | --- |
| Always visible | `PsiAccount::Private::updateContacts`, `accounts.xml` / `always-visible-contacts`, per account and bare JID | Good first roster-scoped migration. The list currently gets searched for each contact. |
| Selected encryption method | `PsiEncryptionController::selectedMethods_`, `accounts.xml` / `encryption-methods` | Persistent. Preserve the difference between absent and explicitly empty (plaintext). |
| Compatibility encryption flags | `syncLegacySelection`, account PGP enabled/disabled lists and `PsiOmemoStorage` tables `enabled_buddies` and `disabled_buddies` | The selector still writes legacy flags. Migrate the selector and its fallback policy together. Never infer a choice from an absent key alone. |
| Local room history | `BookmarkManager`, account `muc-history-rooms` | A per-room flag. Preserve the current bookmark removal semantics. |
| Local autojoin and exceptions | Account `muc-bookmarks` and `muc-bookmarks-ignore` | Coordinate with server bookmarks. A local entry may contain a nick in the resource. |
| Manual avatar | `AvatarCache::importManualAvatar` in `src/avatars.cpp`, bare JID shared across the profile | Keep image data in the avatar cache. Decide whether overrides should remain shared before moving any reference. |
| Resource selection exceptions | `PsiChatDlg` reads the profile-wide comma-separated `options.ui.chat.default-jid-mode-ignorelist` | A bare-JID exception to automatic resource selection. Keep its profile-wide scope unless explicitly changing the behavior. |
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
