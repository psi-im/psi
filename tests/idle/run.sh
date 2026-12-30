#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
set -eu
export LIBGL_ALWAYS_SOFTWARE=1 XDG_SESSION_TYPE=wayland
export XDG_RUNTIME_DIR=$(mktemp -d)
cd "$XDG_RUNTIME_DIR"
case "$1" in
    kwin) /usr/local/bin/kwin_wayland --x11-display "$DISPLAY" --width 900 --height 700 --socket wayland-0 >server.log 2>&1 & ;;
    sway) echo 'xwayland disable' >sway.conf; WLR_BACKENDS=x11 WLR_RENDERER=pixman sway -c "$PWD/sway.conf" >server.log 2>&1 & ;;
    mutter) mutter --nested --wayland --no-x11 >server.log 2>&1 & ;;
esac
server=$!
trap 'tail -10 server.log; kill "$server" 2>/dev/null || true' EXIT
for i in {1..60}; do
    if [[ -S wayland-0 || -S wayland-1 ]]; then break; fi
    sleep .2
done
sleep 2
export WAYLAND_DISPLAY=$(find . -name 'wayland-*' -type s -printf '%f' | head -1)
wayland-info >info
grep -E 'ext_idle|wl_seat|idle_inhibit' info
xdotool mousemove 200 150 click 1
xdotool windowfocus "$(xdotool getmouselocation --shell | sed -n s/^WINDOW=//p)"

# Psi has no focused window. Drive the nested compositor from its parent.
QT_QPA_PLATFORM=wayland WAYLAND_DEBUG=client /tmp/idle-test >sample.out 2>trace & task=$!
at_tick() {
    until grep -q "^$1 " sample.out; do
        kill -0 "$task" || { tail -20 trace; exit 1; }
        sleep .1
    done
}
at_tick 6
xdotool key a
at_tick 10
xdotool mousemove 220 170
at_tick 15
WAYLAND_DEBUG=client mpv --no-config --vo=wlshm --no-audio --stop-screensaver=yes --length=12 \
    'av://lavfi:testsrc=size=320x200:rate=10' >player.log 2>&1 & player=$!
# The inhibitor starts on an idle seat. Provide real activity during playback too.
at_tick 20
xdotool mousemove 230 180
wait "$player" || { tail -20 player.log; exit 1; }
at_tick 92
xdotool key b
wait "$task" || { tail -15 trace; exit 1; }
cat sample.out
grep -E 'ext_idle_notification_v1.*(idled|resumed)|get_.*idle_notification' trace || true
grep -F 'VO: [wlshm]' player.log | cut -c1-80
grep 'create_inhibitor' player.log
grep 'idle_inhibitor_v1.*destroy' player.log
if [[ $1 != mutter ]]; then
    grep -Eq 'get_(input_)?idle_notification' trace
    grep -Eq 'ext_idle_notification_v1.*resumed' trace
fi
# v1 exposes the compositor's policy. Sway suspends idle notifications during
# playback. A nested Mutter may lack a session screensaver service.
awk -v wm="$1" '
    $1==6 && $2>=3 {initial=1}
    $1>=7 && $1<=8 && $2<=1 && $2>=0 {keyboard=1}
    $1>=11 && $1<=12 && $2<=1 && $2>=0 {mouse=1}
    $1==19 && $2>=0 && (wm!="sway" || $2==0) {video=1}
    $1==25 && $2>=0 && (wm=="mutter" || $2==0) {during=1}
    $1==34 && $2>=3 && (wm=="mutter" || $2<=8) {after=1}
    $1==92 && $2>=60 {minute=1}
    $1>=93 && $1<=94 && $2>=0 && $2<=1 {resume=1}
    $1==102 && $2>=2 && $2<=6 {restart=1}
    END {exit !(initial && keyboard && mouse && video && during && after && minute && resume && restart)}
' sample.out
