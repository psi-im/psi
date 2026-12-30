#!/bin/bash
set -eu
export LIBGL_ALWAYS_SOFTWARE=1 XDG_SESSION_TYPE=wayland
export XDG_RUNTIME_DIR=$(mktemp -d)
cd "$XDG_RUNTIME_DIR"
case "$1" in
    kwin) /usr/local/bin/kwin_wayland --x11-display "$DISPLAY" --width 900 --height 700 --socket wayland-0 >server.log 2>&1 & ;;
    sway) echo 'xwayland disable' >sway.conf; WLR_BACKENDS=x11 WLR_RENDERER=pixman sway -c "$PWD/sway.conf" >server.log 2>&1 & ;;
    mutter) mutter --nested --wayland --no-x11 >server.log 2>&1 & ;;
esac
c=$!
trap 'tail -10 server.log; kill "$c" 2>/dev/null || true' EXIT
for i in {1..60}; do test -S wayland-0 -o -S wayland-1 && break; sleep .2;done
sleep 2
export WAYLAND_DISPLAY=$(find . -name 'wayland-*' -type s -printf '%f' |head -1)
wayland-info >info
grep -E 'ext_idle|wl_seat|idle_inhibit' info
xdotool mousemove 200 150 click 1
xdotool windowfocus "$(xdotool getmouselocation --shell | sed -n s/^WINDOW=//p)"
QT_QPA_PLATFORM=wayland WAYLAND_DEBUG=client /tmp/idle-test >sample.out 2>trace & task=$!
sleep 6.5
xdotool key a
sleep 4
xdotool mousemove 220 170
sleep 5
WAYLAND_DEBUG=client mpv --no-config --vo=wlshm --no-audio --stop-screensaver=yes --length=8 \
    'av://lavfi:testsrc=size=320x200:rate=10' >player.log 2>&1 & player=$!
wait "$player" || tail -20 player.log
wait "$task" || { tail -15 trace; exit 1; }
cat sample.out
grep -E 'ext_idle_notification_v1.*(idled|resumed)|get_.*idle_notification' trace || true
grep -E 'create_inhibitor|idle_inhibitor_v1.*destroy|VO:' player.log |cut -c1-155 || true
awk '$1==6 && $2>=3{initial=1} $1==7 && $2<=1 && $2>=0{k=1} $1==11 && $2<=1 && $2>=0{m=1}
     $1==30 && $2>=3{after=1} $1==37 && $2>=2 && $2<=6{restart=1}
     END{exit !(initial&&k&&m&&after&&restart)}' sample.out
