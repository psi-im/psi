# Windows native chat UI regression fixes

Validated on 2026-12-06, Windows x64, MSVC 19.44, Qt 6.12.0.

| Original failure | Cause and correction |
| --- | --- |
| Quote bar negative pixel assertion | The sampled text glyph had the same colour as a quote bar. Sample above glyph ink, and convert logical coordinates to image pixels using the screenshot DPR. Bar presence/absence and clipboard semantics remain checked. |
| Modern light/dark hover state after deactivation | WindowDeactivate can arrive while isActiveWindow() still reports true on Windows. Clear row hover on that event itself. Explicitly establish the activation transition in the fixture. |
| Message action opacity over padding/children | The hide timer only checked the toolbar, although row padding belongs to the same hover session. Check the pointer against the toolbar and the active row. Expose/activate the test window and cross the row boundary to avoid a cursor left at the same position by a preceding test. |
| Delivery check pixel alignment | Cosmetic pen width was in device pixels while stroke geometry was in logical pixels. Transform the path and use a logical-width pen so stroke/caps scale with DPR. Compare rounded expected/observed pixel rows and allow one physical raster row for text hinting versus vector antialiasing. |

The full-suite notice-clock fixture also establishes window exposure/activation
before simulating hover, so a delayed native deactivation cannot cancel the
synthetic hover session.

## Validation

- Complete native chat widget suite: **221 passed, 0 failed, 0 skipped** on both the Windows and offscreen Qt platforms.
- Original failing cases pass; RTT stable-slot, final-body handoff, search/history
  and scroll regressions are included in the complete run.
- Quote/delivery checks pass with QT_SCALE_FACTOR 1, 1.25, 1.5 and 2, including
  multiple timestamp font sizes. No Windows display settings were changed.
- Complete native Psi Release executable rebuilt.
- No new runtime dependencies. The changed APIs are available on the supported
  Qt 5 / Qt 6.4 baselines; this full UI suite was executed on Qt 6.12 only.

## References and investigation

- [Qt 6.12 high DPI coordinate model](https://doc.qt.io/qt-6.12/highdpi.html)
- [QTextEdit cursorRect uses viewport coordinates](https://doc.qt.io/qt-6.12/qtextedit.html#cursorRect)
- [QPen cosmetic versus transformed pens](https://doc.qt.io/qt-6.12/qpen.html#isCosmetic)
- [QFontMetrics integer rounding](https://doc.qt.io/qt-6.12/qfontmetrics.html)
- [Window events](https://doc.qt.io/qt-6.12/qevent.html)
- [Qt Test window-exposure helpers](https://doc.qt.io/qt-6.12/qtest.html#qWaitForWindowExposed)

The public Qt 6.11.1 release notes mention QTBUG-145731 (integer metric rounding
for baseline-aligned inline objects). It was reviewed as related context; the
local failures were reproduced and diagnosed directly, without assuming that
upstream issue was their cause or requiring a Qt update.
