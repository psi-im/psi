# OpenPGP provider migration

Legacy OpenPGP (XEP-0027) is body-only encryption, not an authenticated
message-signing or full-stanza protocol. Preserve its established wire
format and existing key bindings. Do not confuse it with XEP-0373/0374.

## Stage 1: provider message path

- Register `openpgp` through the plugin encryption API, like OTR.
- Use Iris sessions for message encrypt/decrypt and normal failure handling.
- Preserve the existing account and contact key bindings and signed presence
  verification during the transition. The provider queries the existing
  account information host; no new persistent key store is introduced.
- Keep the released old plugin working until the locked binary plugin release
  includes the new provider. Never route an explicitly selected method
  to plaintext.
- Run the real OpenPGP integration scenario against the provider-enabled
  plugin revision and verify the method is registered, not the old path.

## Stage 2: remove legacy implementation

After the new binary plugin release and integration test are validated, move
remaining presence verification and key management to the plugin, preserve
the existing key settings through the migration, and remove the old
OpenPGP message queue, direct GnuPG send/decrypt path, duplicated utilities,
and special chat/controller branches. Verify old profiles, key assignment,
plugin enable/disable, plaintext prevention, MAM and Carbons.

Do not release the provider-enabled plugin to an older Psi host which
rejects the `openpgp` provider ID. Coordinate plugin and application releases.
