#!/usr/bin/env python3
"""Manual live test: real Psi plugin, two accounts on loopback Prosody."""
import argparse
import os
from pathlib import Path
import signal
import subprocess
import tempfile
import time
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "qa/integration/mam-live"))
from muc_runtime import FixtureClient, profile

def stop(process):
    if process is None or process.poll() is not None:
        return
    os.killpg(process.pid, signal.SIGTERM)
    try:
        process.wait(timeout=5)
    except subprocess.TimeoutExpired:
        os.killpg(process.pid, signal.SIGKILL)
        process.wait(timeout=5)

def run(args, mode, incoming):
    name = f"{mode}-{'incoming' if incoming else 'outgoing'}"
    logs = args.output / name
    logs.mkdir(parents=True, exist_ok=False)
    # A real roster IQ; the peer need not be subscribed because the UI shows
    # offline contacts. No server-side synthetic stanza or mock account.
    seed = FixtureClient(args.port)
    try:
        seed.send("<iq type='set' id='otr-roster'><query xmlns='jabber:iq:roster'>"
                  "<item jid='user02@localhost' name='UI Test Peer'/></query></iq>")
        seed.iq("otr-roster")
    finally:
        seed.close()
    with tempfile.TemporaryDirectory(prefix="psi-otr-prosody-") as temporary:
        base = Path(temporary)
        profile(base, args.port, "default")
        (base / "psirc").write_text("[General]\nlast_profile=default\nauto_open=true\nlast_lang=en\n")
        plugins = base / "plugins"
        plugins.mkdir()
        (plugins / args.plugin.name).symlink_to(args.plugin.resolve(strict=True))
        (base / "profiles/default/options.xml").write_text(
            '<options xmlns="http://psi-im.org/options" version="1.6"><plugins><auto-load>'
            '<otr type="bool">true</otr></auto-load></plugins><ui><contactlist><show>'
            '<offline-contacts type="bool">true</offline-contacts></show></contactlist></ui></options>')
        env = dict(os.environ, HOME=str(base), PSIDATADIR=str(base),
                   XDG_CONFIG_HOME=str(base / "xdg/config"), XDG_DATA_HOME=str(base / "xdg/data"),
                   XDG_CACHE_HOME=str(base / "xdg/cache"), QT_QPA_PLATFORM="offscreen",
                   QT_STYLE_OVERRIDE="serverless-ui-probe", QT_PLUGIN_PATH=str(args.probe.resolve()),
                   LANG="C.UTF-8", PSI_UI_OTR_TEST="1", PSI_UI_OTR_PROSODY="1",
                   PSI_UI_CHAT_TEST="1", PSI_UI_PEER_NAME="UI Test Peer")
        env.pop("PSI_UI_OTR_INCOMING_TEST", None)
        if incoming:
            env["PSI_UI_OTR_INCOMING_TEST"] = "1"
        peer = psi = None
        try:
            with (logs / "peer.log").open("w") as output:
                peer = subprocess.Popen([str(args.peer.resolve()), str(args.port), mode],
                                        env=env, stdout=output, stderr=subprocess.STDOUT, start_new_session=True)
                deadline = time.monotonic() + 30
                while "PEER-READY" not in (logs / "peer.log").read_text():
                    if peer.poll() is not None or time.monotonic() >= deadline:
                        raise RuntimeError("Peer did not authenticate")
                    time.sleep(.05)
            with (logs / "psi.log").open("w") as output:
                psi = subprocess.Popen(["dbus-run-session", "--", str(args.psi.resolve()), "--profile=default"],
                                       env=env, stdout=output, stderr=subprocess.STDOUT, start_new_session=True)
                if psi.wait(timeout=60):
                    raise RuntimeError("Psi exited unsuccessfully")
            app_log = (logs / "psi.log").read_text()
            peer_log = (logs / "peer.log").read_text()
            for marker in ("UI-PROBE OTR SETTINGS", "UI-PROBE OTR MESSAGES", "UI-PROBE PASS"):
                if marker not in app_log:
                    raise RuntimeError(f"Missing Psi assertion: {marker}")
            if "PEER-OTR-MESSAGE-OK" not in peer_log or peer.poll() is not None:
                raise RuntimeError("Peer did not verify the encrypted round trip")
            print(f"OTR_PROSODY_PASS={name}", flush=True)
        except Exception:
            for log in logs.glob("*.log"):
                print(f"--- {log} ---\n{log.read_text()}", flush=True)
            raise
        finally:
            stop(psi)
            stop(peer)

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("psi", "peer", "probe", "plugin", "output"):
        parser.add_argument("--" + key, type=Path, required=True)
    parser.add_argument("--port", type=int, default=55323)
    parser.add_argument("--mode", choices=("qca", "libotr"), required=True)
    parser.add_argument("--incoming", action="store_true")
    args = parser.parse_args()
    run(args, args.mode, args.incoming)

if __name__ == "__main__":
    main()
