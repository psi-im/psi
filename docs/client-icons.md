# Client icons in the roster

Psi identifies the software used by each online resource of a contact.
Two inputs determine the icon. [client_icons.txt](../client_icons.txt) maps
a client name or capabilities node to a short key such as `anotherim`.
The active client icon pack supplies the artwork named `clients/anotherim`.
A key without artwork is ignored when the rules are loaded.

- [Identify a client](#identify-a-client) in the XML console or the caps cache.
- [Write a rule](#write-a-rule) and check which rule wins.
- [Try a local change](#try-a-local-change) without rebuilding Psi.
- [Add artwork](#add-artwork) to a pack.
- [Trace the lookup](#trace-the-lookup) from presence to the roster.
- [Diagnose a missing or incorrect icon](#diagnose-a-missing-or-incorrect-icon).

## Identify a client

1. Pick an online resource. In the **XMPP** view of the account's XML console,
   filter by its full JID, for example `alice@example.org/laptop`. A bare JID
   can mix a phone, a desktop and a web client.
2. Include presence and IQ traffic. Click **Dump Ringbuf** to inspect recent
   stanzas. The filter also applies to this dump. If the initial presence
   has already left the buffer, capture the next presence from that resource.
3. In the incoming `<presence>`, find the `<c>` element in the
   `http://jabber.org/protocol/caps` namespace. Record `node`, `hash` and
   `ver`. The following excerpts use a placeholder for the hash value.

```xml
<presence from="alice@example.org/laptop">
  <c xmlns="http://jabber.org/protocol/caps" hash="sha-1"
     node="https://www.example.org/desktop/caps" ver="HASH"/>
</presence>
```

4. Look for a `disco#info` result for that resource. Match the query node
   `node#ver` when present. Check the `software` field in the
   `urn:xmpp:dataforms:softwareinfo` form first, then the first identity's
   `name`. A client can advertise a generic identity and a specific software
   name. The software name takes precedence.

```xml
<query xmlns="http://jabber.org/protocol/disco#info"
       node="https://www.example.org/desktop/caps#HASH">
  <identity category="client" type="pc" name="Example Desktop 4.2"/>
</query>
```

5. A cached result can eliminate the IQ exchange. In that case look up
   `https://www.example.org/desktop/caps#HASH` in `caps.xml`, substituting
   the actual node and version. Check the matching `<info>` and hash algorithm.
   [PsiCapsRegistry](../src/psicapsregsitry.cpp) batches writes, so a new
   entry may take a few seconds to appear. The path is
   `ApplicationInfo::homeDir(CacheLocation)/caps.xml`. Typical locations
   include `~/.cache/psi/caps.xml` on Linux and the application directory
   under `%LOCALAPPDATA%` on Windows. Portable mode and `PSIDATADIR` can
   change the location. There is no need to clear the cache to test a rule.

Use a stable, distinctive portion of the name, such as `example desktop`.
Avoid version numbers, a user's JID, the resource name and the `ver` hash.
A software update can change the hash without changing the client.

## Write a rule

Use UTF-8, one mapping per line. Separate the icon key from the rules with
a **space**. The key is the part after `clients/` in the pack's manifest.
Use lowercase patterns because Psi lowercases the client name before lookup.
There is no comment syntax. In particular, `#` is an operator.

```text
anotherim another.im,anotherim,another im
vacuum vacuum,github#vacuum
smack-api smack,igniterealtime.org/projects/smack
spark spark,igniterealtime.org/project/spark/caps
```

These are existing mappings. The space in `another im` is part of the name.
Smack and Spark share a host, so the path distinguishes them.

| Pattern | Meaning |
| --- | --- |
| `psi+` | Starts with the literal characters `psi+`. The plus sign is ordinary text. |
| `psi#fork#plus` | Starts with `psi` and contains **both** `fork` and `plus` after the prefix, in either order. |
| `psi#fork,psi#plus` | Starts with `psi` and contains **either** substring. Repeat the prefix in each alternative. |
| `github#vacuum` | Starts with `github` and contains `vacuum` later, as in `github.com/vacuum-im/`. |

Matching is literal. There are no regular expressions, wildcards or word
boundaries. A qualifier cannot be satisfied by a substring inside the prefix.

### Which rule wins?

The following miniature pack is illustrative. Its names match the
[regression test](../tests/mamchat/EmojiSupportTest.cpp). The shipped Psi+
key is `psiplus`.

```text
psi psi,psi-im
psi-plus psi+,psi#fork,psi#plus
both psi#fork#plus
psi-ny psi#ny
```

[ClientIconRules::parse](../src/clienticonrules.h) splits each line at the
first space, then each alternative at `#`. It groups the rules by prefix.
With all four icons available the resulting map looks like this.

| Prefix | Candidates in evaluation order | Required substrings per candidate |
| --- | --- | --- |
| `psi` | `both`, `psi-plus`, `psi-plus`, `psi-ny`, `psi` | `[fork, plus]`, `[fork]`, `[plus]`, `[ny]`, `[]` |
| `psi+` | `psi-plus` | `[]` |
| `psi-im` | `psi` | `[]` |

`ClientIconRules::match` tries matching prefixes from longest to shortest.
Within a prefix, more required substrings win. Ties retain file order, then
alternative order. If every candidate fails, lookup continues with a shorter
matching prefix. The first success ends the search.

| Input | Result | Reason |
| --- | --- | --- |
| `psiplus.com` | `psi-plus` | The literal `psi+` does not match. Under `psi`, the two-part rule fails, then `plus` succeeds. |
| `psi fork` | `psi-plus` | The `fork` alternative suffices. |
| `psi plus fork` | `both` | Both qualifiers occur after `psi`. Their order is immaterial. |
| `psi ny` | `psi-ny` | A qualified rule beats the earlier plain `psi` rule. |
| `psi-im plus` | `psi` | The longer prefix `psi-im` wins before any `psi` rule is tested. |
| `psi.org` | `psi` | The neighbouring key `psi-im` does not match, so lookup continues to `psi`. |

## Try a local change

1. Copy the complete [client_icons.txt](../client_icons.txt) for your version
   to a writable location. For a quick test, reuse an installed icon. For
   example, append `example desktop` to the existing Another IM alternatives.

   ```text
   anotherim another.im,anotherim,another im,example desktop
   ```

2. In advanced options set `options.iconsets.clients-capsfile` to the absolute
   path of the copy. The file **replaces the entire mapping**. A one-line
   override hides all the other rules.
3. Restart Psi and check the resource from the earlier example. Its name
   `Example Desktop 4.2` should now select `clients/anotherim`. For a negative
   check, `Example Mobile` alone should not select that icon. A separate
   matching caps node can still supply an icon.
4. Clear the override and restart to restore the shipped rules. Editing the
   file alone does not reload it. `PsiIconset::loadClients()` caches the
   selected pack name, so switching to another pack and back also reloads it.

## Add artwork

If another client name refers to the same software, add an alternative to
the existing line. For a genuinely new icon, check the
[additional client packs](https://github.com/psi-im/resources/tree/master/iconsets/clients)
first. Keep the bundled pack small and prefer clients in active use.

For a bundled icon, follow the existing Another IM entry.

1. Put the artwork in [iconsets/clients/default](../iconsets/clients/default/).
   For SVG sizing and attribution, see [default artwork](default-iconsets.md).
2. Register its key and filename in [icondef.xml](../iconsets/clients/default/icondef.xml).

   ```xml
   <icon>
       <x xmlns='name'>clients/anotherim</x>
       <object mime='image/svg+xml'>anotherim.svg</object>
   </icon>
   ```

3. Include `<file>iconsets/clients/default/anotherim.svg</file>` in
   [iconsets.qrc](../iconsets.qrc). The case of the filename must match.
4. Add the corresponding `anotherim` line to `client_icons.txt` and rebuild.
   [psi.qrc](../psi.qrc) embeds the mapping separately from the artwork.
   Check both the intended resource and a similar client that must stay distinct.

For an external pack, register the key in that pack's manifest and select it
with `options.iconsets.clients`. Its files stay in the pack. A mapping for an
external-only key is skipped when that pack is absent.

## Trace the lookup

**Loading.** [PsiIconset::loadClients](../src/psiiconset.cpp) first loads
`clients/default`. The selected pack can replace icons by name and add new
ones. Psi registers the combined artwork with the icon factory and passes
the available short keys to the parser. This is why changing packs can
change which rules participate in matching.

The mapping file follows a different policy. Psi tries the override first,
then `client_icons.txt` in [ApplicationInfo::dataDirs()](../src/applicationinfo.cpp)
order. On Linux builds defining `SHARE_SUFF`, the application-relative
share directory comes first. Next come Qt resources (`:/client_icons.txt`),
the working directory, the user data directory and the resources directory.
The first file returning at least one line wins, even if no rule survives
parsing. An unreadable or zero-byte file allows fallback. A file containing
only blank lines can suppress all matches.

**Discovery.** Iris `CapsManager::clientName()` prefers the software field,
then the first identity name, then a name derived from the node. For example,
with [Iris #268](https://github.com/psi-im/iris/pull/268),
`https://www.psi-im.org/helloworld/caps` yields `psi-im.org/helloworld`.
Earlier builds can retain `www.` after the scheme. The original node remains
available for discovery. [PsiAccount::capsChanged](../src/psiaccount.cpp)
updates the corresponding `UserResource` when new information arrives.

**Lookup.** [UserListItem::findClient](../src/userlist.cpp) tries the lowercased
client name first. On a miss it parses the original node as a URL and tries
the host plus lowercase path, keeping a trailing `/caps`. It also retries
without a leading `www.` if necessary. This second lookup allows the Spark
rule above to match even when the derived name lost its suffix. A recognized
client name always wins. A node without a URL host cannot take this second path.

**Rendering.** `UserListItem::clients()` collects matches in sorted resource
order. [ContactListItem](../src/contactlistitem.cpp) exposes them through
`ContactListModel::ClientRole`. The [roster delegate](../src/contactlistviewdelegate.cpp)
requests `clients/<key>` from the icon factory. Ordinary contact rows show
the first available icon by default. The tooltip also uses `findClient()`
for individual resources.

## Diagnose a missing or incorrect icon

| Symptom | First check |
| --- | --- |
| No icons on contact rows | Check `options.ui.contactlist.show-client-icons` and the active pack. The room row skips these indicators. |
| Only one device appears | Enable `options.ui.contactlist.show-all-client-icons` and check each full JID separately. |
| An edit has no effect | Check the override path, restart Psi and verify which copy wins the search order. |
| All other icons disappeared | Start the override from a complete copy. Check for the warning `Failed to read client_icons.txt` if no rules loaded. |
| A specific alias is ignored | Verify the short key exists in the combined pack. Check for a longer prefix or a matching software name before debugging the node. |
| The result changes after login | Compare the initial node-derived name with the software and identity received after discovery. |

For a matcher change, run `mam_emoji_support_test clientIconLookup` from the
test executable directory. Run `mam_emoji_support_test bundledPsiLogos` to
check the bundled Psi and Psi+ marks. The matcher test uses a small in-memory
pack, so also verify new artwork in the running client.
