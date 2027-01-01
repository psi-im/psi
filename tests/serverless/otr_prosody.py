#!/usr/bin/env python3
"""Manual live test: real Psi plugin, two accounts on loopback Prosody."""
import argparse
import os
import re
from pathlib import Path
import signal
import subprocess
import tempfile
import time
import sys
import xml.etree.ElementTree as ET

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

def wait_presence(client, kind):
    pattern = re.compile(rb"<presence\b[^>]*\btype=['\"]" + kind.encode() + rb"['\"][^>]*>")
    while True:
        match = pattern.search(client.buffer)
        if match:
            client.buffer = client.buffer[match.end():]
            return
        data = client.socket.recv(65536)
        if not data:
            raise RuntimeError("Roster fixture stream closed")
        client.buffer += data

def roster_subscription(client, jid):
    # A roster GET marks the resource as interested in roster updates.
    # Verify the server's persisted state rather than relying on delivery
    # of a subscription acknowledgement to this particular resource.
    client.send("<iq type='get' id='roster-check'><query xmlns='jabber:iq:roster'/></iq>")
    roster = ET.fromstring(client.iq("roster-check"))
    for item in roster.findall(".//{jabber:iq:roster}item"):
        if item.get("jid") == jid:
            return item.get("subscription", "none")
    return "none"

def wait_subscription(client, jid, expected):
    deadline = time.monotonic() + 10
    while True:
        actual = roster_subscription(client, jid)
        if actual == expected:
            return
        if time.monotonic() >= deadline:
            raise RuntimeError(f"Roster {jid}: expected {expected}, got {actual}")
        time.sleep(.05)

def seed_roster(port, password):
    alice = FixtureClient(port, password=password)
    bob = None
    try:
        bob = FixtureClient(port, "user02", "ci-pass-02", "otr-fixture")
        roster_subscription(alice, "user02@localhost")
        roster_subscription(bob, "user01@localhost")
        alice.send("<iq type='set' id='otr-roster'><query xmlns='jabber:iq:roster'>"
                   "<item jid='user02@localhost' name='UI Test Peer'/></query></iq>")
        alice.iq("otr-roster")
        alice.send("<presence to='user02@localhost' type='subscribe'/>")
        wait_presence(bob, "subscribe")
        bob.send("<presence to='user01@localhost' type='subscribed'/>")
        wait_subscription(bob, "user01@localhost", "from")
        wait_subscription(alice, "user02@localhost", "to")
        bob.send("<presence to='user01@localhost' type='subscribe'/>")
        wait_presence(alice, "subscribe")
        alice.send("<presence to='user02@localhost' type='subscribed'/>")
        wait_subscription(alice, "user02@localhost", "both")
        wait_subscription(bob, "user01@localhost", "both")
        print("OTR_PROSODY_ROSTER_READY", flush=True)
    finally:
        if bob:
            bob.close()
        alice.close()

def run(args, mode, incoming):
    name = f"{mode}-{'incoming' if incoming else 'outgoing'}"
    logs = args.output / name
    logs.mkdir(parents=True, exist_ok=False)
    password = "ci-pass-01" + args.password_suffix
    seed_roster(args.port, password)
    with tempfile.TemporaryDirectory(prefix="psi-otr-prosody-") as temporary:
        base = Path(temporary)
        profile(base, args.port, "default", password=password)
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
        env.pop("PSI_UI_OTR_LEGACY_TEST", None)
        if mode == "libotr":
            env["PSI_UI_OTR_LEGACY_TEST"] = "1"
        env.pop("PSI_UI_OTR_INCOMING_TEST", None)
        if incoming:
            env["PSI_UI_OTR_INCOMING_TEST"] = "1"
        # Legacy peers do not advertise XMPP OTR capabilities. Exercise the
        # managed plaintext discovery path in this existing live scenario.
        env.pop("PSI_UI_TEST_OTR_DISCOVERY", None)
        require_discovery = bool(os.environ.get("PSI_UI_REQUIRE_OTR_DISCOVERY"))
        if require_discovery and incoming and mode == "libotr":
            env["PSI_UI_TEST_OTR_DISCOVERY"] = "1"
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
                command = [str(args.psi.resolve()), "--profile=default"]
                if args.gdb:
                    command = ["gdb", "--batch", "--return-child-result",
                               "-ex", "set pagination off",
                               "-ex", "set debuginfod enabled off",
                               "-ex", "set disable-randomization off",
                               "-ex", "run", "-ex", "thread apply all bt",
                               "--args", *command]
                psi = subprocess.Popen(["dbus-run-session", "--", *command],
                                       env=env, stdout=output, stderr=subprocess.STDOUT, start_new_session=True)
                if psi.wait(timeout=60):
                    raise RuntimeError("Psi exited unsuccessfully")
            app_log = (logs / "psi.log").read_text()
            peer_log = (logs / "peer.log").read_text()
            for marker in ("UI-PROBE OTR SETTINGS", "UI-PROBE OTR MESSAGES",
                           "UI-PROBE RTT BODY-ONLY PAUSED", "UI-PROBE PASS"):
                if marker not in app_log:
                    raise RuntimeError(f"Missing Psi assertion: {marker}")
            if require_discovery and "Encryption discovery managed: otr" not in app_log:
                raise RuntimeError("The OTR plugin did not use the controller-managed discovery contract")
            if env.get("PSI_UI_TEST_OTR_DISCOVERY") and "PEER-OTR-DISCOVERY-OK" not in peer_log:
                raise RuntimeError("Legacy peer did not receive the expected discovery indication")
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
    parser.add_argument("--password-suffix", choices=("=", "*"), default="",
                        help="Suffix used when registering the disposable user01 account for #622")
    parser.add_argument("--incoming", action="store_true")
    parser.add_argument("--gdb", action="store_true", help="Capture backtraces if Psi crashes")
    args = parser.parse_args()
    run(args, args.mode, args.incoming)

if __name__ == "__main__":
    main()
