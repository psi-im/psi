#!/bin/bash
set -euo pipefail
export XDG_RUNTIME_DIR=$(mktemp -d)
export LC_ALL=C
if [[ $1 == pulse ]]; then
    pulseaudio --daemonize=yes --exit-idle-time=-1 --log-target=file:"$PWD/pulse.log" -n \
        -L module-native-protocol-unix -L 'module-null-sink sink_name=bench format=s16le rate=44100 channels=1 channel_map=mono' \
        -L 'module-suspend-on-idle timeout=3'
else
    pipewire >pw.log 2>&1 &
    sleep 1
    wireplumber >wp.log 2>&1 &
    pipewire-pulse >pulse.log 2>&1 &
    sleep 3
    pactl load-module module-null-sink sink_name=bench format=s16le channels=1 channel_map=mono rate=44100
    sleep 1
fi
pactl set-default-sink bench
pactl info
pactl list short sinks
export PULSE_SINK=bench
python3 -u test.py "$1"
