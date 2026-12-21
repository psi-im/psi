# Shared long-list implementation

The native timeline uses MatterLeast's MIT-licensed `LongListCore`, `ScrollMomentum` and Widgets adapter. The upstream snapshot is [MatterLeast de836011](https://github.com/Ri0n/matterleast/commit/de836011f86bb14b09f6a23faa64c5de77e8f146). Keep the five shared source files in sync rather than maintaining separate geometry or scrolling engines. Psi-specific MAM and EDB policy stays in `MamChatWidget` and its history source.

## Post-fork audit and retained semantics

The initial Psi import was #997, and the missing layout adapter was added in #1009. The intervening Psi changes are:

- `4c5dc132`: centre-relative resize anchors, deferred width measurement and viewport-relative widget residency with a 1.5 s resize grace period. Expose these as opt-in adapter policies; the original upstream top anchor and recent-widget budget remain the defaults.
- `63ad0aab`: normalized high-resolution angle deltas and Wayland notched wheels with pixel deltas. Use the accelerated MatterLeast wheel/page momentum for discrete input while native touchpad deltas remain one-to-one.
- `ffb71b31` and `0e275205`: custom hover color and reset on window deactivation. Use the shared virtual overlay color and hover reset rather than adding another hover owner.
- `628bc8f5`: preserve measured geometry when the same payload is evicted, grow the Fenwick index incrementally for small tail appends, and do not reset pending logical range requests on an append. Keep the linear upstream rebuild for bulk geometry changes.

Momentum demand only enlarges transport requests in the direction of movement; it does not materialize every prefetched row or bypass Psi's source permission gates. A post-scroll step signal covers asynchronous wheel/page movement and attempts at an unmoving boundary without interpreting geometry changes as user gestures.

The common core and adapter changes should be reviewed and tested in both repositories before declaring the files identical. CI exercises the core, original Psi geometry regressions, and selected upstream widget tests; the application-specific MAM tests remain in Psi.
