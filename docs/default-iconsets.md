# Default system and roster artwork

Both applications embed the same `iconsets.qrc`. The client pack owns
`psi.svg` and `psiplus.svg`. At startup the system iconset selects the
application emblem (`psi/main`) and the separate profile banner (`psi/logo`).
Custom themes can override them. Request the desired size when rendering.
The numbered logo names remain compatibility aliases for plugins.
`psi/psiplus_logo` always denotes Psi+ for the Cleaner plugin.

The roster uses `clients/psi` and `clients/psiplus` according to the remote
client name, independent of the local build.
See [Client icons in the roster](client-icons.md) for discovery, matching rules,
custom packs and troubleshooting.

## Contact and room participant tooltips

Named inline symbols use the same scale (1.3 em) and bottom alignment as
graphic emoji in mixed chat messages. SVGs render at the display pixel
density and bitmaps only shrink. Explicit dimensions and alignment take
precedence. Contact and transport status overrides keep their own artwork.

For moods, activities and room affiliations, a pack can provide a single
emoji in the icon's `<text>` element, optionally with the emoji presentation
selector U+FE0F. Tooltips use it when the platform emoji font supports the
glyph. Keep the graphic for other views and for systems missing the glyph.
An SVG override always takes precedence.

## Sources

* Tigase, Inc. client icons. The [Stork](https://github.com/tigase/stork/blob/1d892d6cf42dee19eee45e0d7883d4ae8d84fc85/graphics/app_logo.svg)
  (AGPL v3) and [Beagle](https://github.com/tigase/beagle-im/blob/9b57687cfdc7ec75b605209faec2b047fc299d41/logo.svg)
  (GPL v3) SVGs use flat fills for small sizes. The [Siskin](https://github.com/tigase/siskin-im/blob/d77818f97597e0ea12c4004b91851776ab71e3b1/SiskinIM/Assets.xcassets/appLogo.imageset/1024.png)
  (GPL v3) mark was redrawn in SVG. Each file links to its source and license.
* [blabber.im Android logo](https://github.com/Neustradamus/blabber.im/blob/4c9d5db979e0a814f7d2ff8b8fc2ca9ea4d75731/art/logo_android.png)
  by the blabber.im contributors. The simplified SVG adaptation uses the
  same [CC BY-SA 4.0 license](https://creativecommons.org/licenses/by-sa/4.0/).
* [Sawim NE launcher icon](https://github.com/gerc99/SawimNE/blob/99b376ace9e164b1ec108179c4ed41e338d4c08b/Sawim/src/main/res/drawable-xxxhdpi/ic_launcher.png)
  by the Sawim NE contributors. The simplified SVG adaptation uses the
  same [GPL v2 license](https://github.com/gerc99/SawimNE/blob/99b376ace9e164b1ec108179c4ed41e338d4c08b/COPYING).
* The gold and silver stars use Jason Kim's original star artwork from
  [Psi+ maintenance](https://github.com/psi-plus/maintenance/tree/baa7434de96c9114108b624ebe75fa54c7fa57fd/artwork)
  (`psi_star.svg`, also available as `psi_star.ai`). The state badges and
  winter hat follow the Stellar3 set by Remko Tronçon. The Psi and Psi+
  marks use `psi.svg` and `psi-plus.svg` from the same artwork directory.
* The icons below adapt KDE Oxygen artwork by the Oxygen Team, including
  David Vignoni, from Rischio Cinico's
  [Oxygen SVG pack for Psi](https://github.com/psi-im/resources/blob/e4e54a06c0e0906ad88191f980f513121e9ff12f/iconsets/system/oxygen-svg.jisp).
  The adaptations use logical dimensions, simplified paths and gradients,
  and omit editor data, unsupported effects and embedded bitmaps.
  Original authors retain their copyrights and license terms.
* The microphone icons adapt Sergei Ilinykh's
  [MatterLeast microphone](https://github.com/Ri0n/MatterLeast/blob/8c431feae0a803128b1abac6474d9bae95b3c98b/img/voice-microphone.svg)
  (LGPL-3.0-or-later) with separate idle and recording colors.
* The send arrow adapts Sergei Ilinykh's
  [MatterLeast mobile send icon](https://github.com/Ri0n/matterleast/blob/b9326724689b65a09438b0c94e4c3ad642501dc0/sources/mobile/icons/send.svg)
  (MIT) with a neutral stroke for light and dark palettes.
* The existing OMEMO, XMPP and topic artwork keeps its original credits.
  Other new artwork is drawn for Psi. The original Crystal and Stellar3
  credits in the manifests also cover the retained PNG animation strips.

## Updating the icons

Use the intended logical size for the root width and height, usually 16,
and keep a viewBox for scaling. Preserve the old action identifiers.
PNG strips use square frames played by `Anim`. Linux and Haiku install the
appropriate SVG desktop icon. Linux uses the scalable hicolor directory.

Run `bundledPsiLogos` and `bundledIcons` in `mam_emoji_support_test` to load both packs
and check the scalable and legacy rendering paths.

## Oxygen source files

| System SVG | Oxygen archive entry |
| --- | --- |
| `action_paste_and_send.svg` | `common/edit-paste.svgz` |
| `action_templates_edit.svg` | `common/document-edit.svgz` |
| `activity.svg` | `applications-toys.svgz` |
| `addx.svg` | `common/list-add.svgz` |
| `advanced.svg` | `preferences/preferences-other.svgz` |
| `appearance.svg` | `preferences/preferences-desktop-color.svgz` |
| `apply.svg` | `common/dialog-ok-apply.svgz` |
| `arrow_down.svg` | `common/arrow-down.svgz` |
| `arrow_left.svg` | `common/arrow-left.svgz` |
| `arrow_right.svg` | `common/arrow-right.svgz` |
| `arrow_up.svg` | `common/arrow-up.svgz` |
| `avcall.svg` | `chat/call-start.svgz` |
| `cancel.svg` | `common/dialog-cancel.svgz` |
| `chatclear.svg` | `common/draw-eraser.svgz` |
| `close.svg` | `common/dialog-close.svgz` |
| `cm_check.svg` | `common/checkbox.svgz` |
| `cm_uncheck.svg` | `common/checkbox2.svgz` |
| `enable-groups.svg` | `main/view-group.svgz` |
| `events.svg` | `common/dialog-warning.svgz` |
| `eye_blue.svg` | `users/layer-visible-on.svgz` |
| `gstreamer-logo-50.svg` | `logos/gstreamer-logo.svg` |
| `help.svg` | `main/help-contextual.svgz` |
| `info.svg` | `common/dialog-information.svgz` |
| `jabber.svg` | `im-jabber.svgz` |
| `key.svg` | `encryption/gpg-yes.svg` |
| `key_bad.svg` | `encryption/gpg-bad.svg` |
| `key_disabled.svg` | `encryption/gpg-no.svg` |
| `key_unknown.svg` | `encryption/gpg-unknown.svg` |
| `mood.svg` | `help-feedback.svgz` |
| `notification_chat_delivery_ok.svg` | `chat/notification_chat_delivered.svgz` |
| `notification_chat_info.svg` | `common/dialog-information.svgz` |
| `notification_chat_receive.svg` | `chat/notification_chat_receive.svgz` |
| `notification_chat_send.svg` | `chat/notification_chat_send.svgz` |
| `notification_chat_time.svg` | `clock.svgz` |
| `ok.svg` | `common/dialog-ok.svgz` |
| `options.svg` | `preferences/configure.svgz` |
| `play.svg` | `chat/media-playback-start.svgz` |
| `play_sounds.svg` | `preferences/preferences-desktop-sound.svgz` |
| `plugins.svg` | `preferences/preferences-plugin.svgz` |
| `publish_tune.svg` | `audio-volume-high.svgz` |
| `quit.svg` | `main/application-exit.svgz` |
| `reload.svg` | `common/view-refresh.svgz` |
| `remove.svg` | `common/trash-empty.svgz` |
| `save.svg` | `common/document-save.svgz` |
| `send.svg` | `send/mail-message.svgz` |
| `share_file.svg` | `send/mail-folder-outbox.svgz` |
| `smile.svg` | `chat/smile.svgz` |
| `start-chat.svg` | `view-conversation-balloon.svgz` |
| `stop.svg` | `users/process-stop.svgz` |
| `time.svg` | `clock.svgz` |
| `vcard.svg` | `users/view-pim-contacts.svgz` |
| `voice.svg` | `chat/call-start.svgz` |
| `whiteboarding/add_text.svg` | `whiteboarding/insert-text.svgz` |
| `whiteboarding/draw_circles.svg` | `whiteboarding/draw-circle.svgz` |
| `whiteboarding/draw_ellipses.svg` | `whiteboarding/draw-ellipse.svgz` |
| `whiteboarding/draw_lines.svg` | `whiteboarding/draw-line.svgz` |
| `whiteboarding/draw_paths.svg` | `whiteboarding/draw-path.svgz` |
| `whiteboarding/draw_rectangles.svg` | `whiteboarding/draw-rectangle.svgz` |
| `whiteboarding/erase.svg` | `common/draw-eraser.svgz` |
| `whiteboarding/group.svg` | `whiteboarding/object-group.svgz` |
| `whiteboarding/rotate.svg` | `whiteboarding/transform-rotate.svgz` |
| `whiteboarding/save.svg` | `common/document-save.svgz` |
| `whiteboarding/scale.svg` | `whiteboarding/transform-scale.svgz` |
| `whiteboarding/select.svg` | `whiteboarding/edit-select.svgz` |
| `whiteboarding/translate.svg` | `whiteboarding/transform-move.svgz` |
| `whiteboarding/ungroup.svg` | `whiteboarding/object-ungroup.svgz` |
| `xml.svg` | `tools/utilities-terminal.svgz` |
