#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
export PLUGIN_PATH=$(dirname "$PWD")
export LAB_DIR=$(mktemp -d)
pid=
mkdir -p "$LAB_DIR/certs"
stop() {
    if [[ -n "$pid" ]]; then
        kill "$pid" 2>/dev/null || true
        wait "$pid" || true
        pid=
    fi
}
cleanup() {
    local status=$?
    stop
    if ((status)); then tail -100 "$LAB_DIR/server.log" >&2 || true; fi
    rm -rf "$LAB_DIR"
}
trap cleanup EXIT
export LAB_PORT=$(python3 -c 'import socket; s=socket.socket(); s.bind(("127.0.0.1",0)); print(s.getsockname()[1])')
cfg="$LAB_DIR/prosody.cfg.lua"
configure() {
    sed -e "s|@LAB_DIR@|$LAB_DIR|g;s|@USER@|$(id -un)|;s|@PLUGIN_PATH@|$PLUGIN_PATH|;s|@PORT@|$LAB_PORT|;s|@MODULE@|$1|" prosody.cfg.lua.in > "$cfg"
}
configure ""
for user in alice bob; do
    prosodyctl --config "$cfg" register "$user" localhost "ci-$user"
done
for enabled in 0 1; do
    export WITH_MODULE=$enabled
    if ((enabled)); then configure '"muc_jingle"'; fi
    prosody -F --config "$cfg" >"$LAB_DIR/server.log" 2>&1 &
    pid=$!
    timeout 60s python3 -u integration.py
    stop
done
