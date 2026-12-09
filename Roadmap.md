# RC: avoid optional MUC join traffic

- [x] Separate Iris caps observation from discovery (iris#220).
- [x] Defer optional requests until available self-presence status 110.
- [x] Resolve visible roster/chat avatars via the existing hash cache; preserve unbound MUC blobs.
- [x] Pace visible metadata requests and recheck visibility before sending queued vCard IQs.
- [ ] Audit account/room lifecycle, nick reuse, pending requests and feature-dependent explicit discovery.
- [x] Add actual outgoing IQ diagnostics and a 64-occupant Prosody regression for initial roster, viewport scrolling, repeated caps and disabled icons.
- [ ] Verify the runtime regression on CI and extend it to cached reconnect and delayed replies.
- [ ] Update Iris release/API floor after validation and explicit release approval.

- [x] All five platform builds and XEP-0490 passed on 47f6a1c.
- [x] Disabled metadata runtime: 66 occupants, zero optional occupant IQs.
- [x] Correct log parser: remove Qt source-location suffix, not part of the nickname.
- [ ] Re-run enabled viewport traffic and scroll assertions; retain exact narrow CI trigger allowlist.

## RC membership and history measurements

- [x] Reuse the real Psi/Prosody runtime and existing Qt probe.
- [x] Inject silent loss of membership on the disposable server; verify rejoin and message delivery.
- [x] Measure RSS/PSS/private memory after 20, 250, 1000 and 2500 live messages in a separate client process.
- [x] Confirm real membership recovery and history measurement: run 48300055985, both scenarios passed.
- [x] Record the exact narrow fixture trigger in the CI contract (ordinary changes remain opt-in).
- [x] All eight workflows passed on 5b2b405, including encryption runtime.
- [ ] Record measurements and scope in #1187 / #948 / #1126; #942 forced-removal scenario is distinct.
- [ ] Decide narrowly scoped release-safe mitigation if measurements justify one.
- No changes to production ping timing or history retention policy.
- [x] Baseline private memory: 68284 KiB (20 messages), 94128 KiB (2500); 9–11 widgets.
- [ ] Measure repeated in-process clear/refill cycles and verify actual room destruction, not hiding.
