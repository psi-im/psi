# Shared long-list implementation

The native timeline uses MatterLeast's MIT-licensed `LongListCore`, `ScrollMomentum` and Widgets adapter. An earlier shared snapshot was [MatterLeast de836011](https://github.com/Ri0n/matterleast/commit/de836011f86bb14b09f6a23faa64c5de77e8f146). Keep the six shared source files in sync rather than maintaining separate geometry or scrolling engines. Psi-specific MAM and EDB policy stays in `MamChatWidget` and its history source.

## Current adapter contract

The [six shared files](../AGENTS.md#shared-long-list-sources) use the same relative paths under `src/` here and `sources/` in MatterLeast. Psi supplies cached row heights for the current width. MatterLeast uses uniform estimates. Tail growth consults the estimator only for new rows. A structural insert can remap unmeasured estimates. In both projects, all lists use the current list font's line spacing per wheel line, independently of row height. Qt retains control of line count, fractional steps and page limits.

Rows receive their viewport width before the first show. The shared adapter also supports MatterLeast's optional leading spacer, stable visible neighbor on reorder, row-specific hover bounds and momentum-aware message navigation. Psi keeps its own residency, resize, hover and history policies.

## Post-fork audit and retained semantics

The initial Psi import was #997, and the missing layout adapter was added in #1009. The intervening Psi changes are:

- `4c5dc132`: centre-relative resize anchors, deferred width measurement and viewport-relative widget residency with a 1.5 s resize grace period. The adapter defaults to Top and the upstream recent-widget budget. Top retains the first visible row at its pixel offset, Center retains the central row’s relative position, and Bottom retains the last visible row’s clipping at the lower edge. A locked target or explicit live-tail intent takes priority. Psi selects Center with viewport-relative residency.
- `63ad0aab`: normalized high-resolution angle deltas and Wayland notched wheels with pixel deltas. Psi opts into notch normalization while the default adapter preserves upstream pixel precedence and rounding. Use the accelerated MatterLeast wheel/page momentum for discrete input while native touchpad deltas remain one-to-one.
- `ffb71b31` and `0e275205`: custom hover color and reset on window deactivation. Use the shared virtual overlay color and hover reset rather than adding another hover owner.
- `628bc8f5`: preserve measured geometry when the same payload is evicted, grow the Fenwick index incrementally for small tail appends, and do not reset pending logical range requests on an append. Keep the linear upstream rebuild for bulk geometry changes.

Momentum demand only enlarges transport requests in the direction of movement; it does not materialize every prefetched row or bypass Psi's source permission gates. A post-scroll step signal covers asynchronous wheel/page movement and attempts at an unmoving boundary without interpreting geometry changes as user gestures.

The common core and adapter changes should be reviewed and tested in both repositories before declaring the files identical. CI exercises the core, original Psi geometry regressions, and selected upstream widget tests; the application-specific MAM tests remain in Psi.
