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
