# Desktop idle integration

The Wayland idle workflow builds the same Idle and IdlePlatform sources as Psi.
It runs a separate session bus and nested X11 display for each compositor.
The test client starts without a window. Only the parent X server receives
synthetic keyboard and pointer events. No input is injected into the host session.

The fixture checks startup on an idle seat, repeated start calls, crossing one
minute, resumption, stopping and restarting. A missing display and session bus
must produce an unavailable sample, never an inferred idle or active status.
The test also builds without the Wayland binding.

A visible mpv window plays generated silent test video. Check the Wayland trace
for both creation and destruction of its inhibitor. Version 1 reports the
compositor's view of idle, which can differ from time since physical input.
Sway suspends its v1 idle count during playback. KWin may keep an already
idle seat idle. Psi rechecks an idle v1 seat with an overlapping watch.
The test also injects movement during playback and verifies
that idle counting works again after the player exits. Version 2 uses
input-only notifications. Standalone Mutter provides a D-Bus idle counter,
but without a desktop screensaver service it cannot enforce the inhibitor.

This tests the source of auto-away and last-activity data. It does not log in
to an XMPP account or test a physical desktop's power management.
