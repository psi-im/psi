# Encrypted file sharing interoperability

## Implemented in this branch

- [x] Remove the attachment-specific OMEMO send path and explicit protocol selection.
- [x] Compose ordinary messages in the file sharing dialog; reuse private and room message delivery.
- [x] Select an available registered encryption method if the user explicitly requests protected sharing in a plaintext chat.
- [x] Use XEP-0454 standalone URLs for private encrypted attachments; send the caption separately.
- [x] Keep rich metadata inside SCE; use the explicit protected body fallback for body-only encryption.
- [x] Prevent unencrypted delivery of aesgcm URLs and exclude text transformation hooks from protected shares.
- [x] Add regressions for sensitive reference classification and Iris profile/fallback behavior.

## Outstanding validation

- [ ] Existing platform builds and encryption integration suites.
- [ ] Extend live two-client Prosody scenarios with actual HTTP upload/download, matching hashes, legacy-only and modern-only first-contact trust, and mixed devices.
- [ ] Verify behavior with independent clients, OpenPGP and OTR (including captions, multiple attachments, and cancellation).
- [ ] Verify sender local history/rendering and no cleartext key or file metadata in the outer stanza.
- [x] Merge Iris #212 and update the gitlink to the accepted Iris commit.
- [ ] Confirm the minimum compatible released Iris version (provisionally 1.6.3).
- [ ] Mixed accounts with mutually exclusive OMEMO profiles may require a broader message delivery design; a single wire stanza cannot address two incompatible profiles.
