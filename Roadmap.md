# RC: avoid optional MUC join traffic

- [x] Separate Iris caps observation from discovery (iris#220).
- [x] Defer optional requests until available self-presence status 110.
- [x] Resolve visible roster/chat avatars via the existing hash cache; preserve unbound MUC blobs.
- [x] Pace visible metadata requests and recheck visibility before sending queued vCard IQs.
- [ ] Audit account/room lifecycle, nick reuse, pending requests and feature-dependent explicit discovery.
- [x] Add actual outgoing IQ diagnostics and a 64-occupant Prosody regression for initial roster, viewport scrolling, repeated caps and disabled icons.
- [ ] Verify the runtime regression on CI and extend it to cached reconnect and delayed replies.
- [ ] Update Iris release/API floor after validation and explicit release approval.
