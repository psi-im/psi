#!/usr/bin/env python3
"""Real Psi, ordinary XEP-0045, private bookmarks and MAM. No custom server module."""
import argparse
import os
import sqlite3
from pathlib import Path
import subprocess
import tempfile
import time
import xml.etree.ElementTree as ET

from muc_runtime import FixtureClient, profile


def observed(client):
    # A ping is an ordering barrier for earlier MUC presence broadcasts.
    client.send("<iq to='localhost' type='get' id='barrier'><ping xmlns='urn:xmpp:ping'/></iq>")
    raw = client.until(b"barrier")
    prefix = raw[:raw.rfind(b"<iq")]
    end = raw[raw.rfind(b"<iq"):] + client.until(b">")
    if not end.endswith(b"/>"):
        client.until(b"</iq>")
    root = ET.fromstring(b"<root xmlns:stream='http://etherx.jabber.org/streams'>" + prefix + b"</root>")
    return [p for p in root.findall("presence") if p.get("from", "").endswith("/Reader")]


def run(psi, probe, port, root):
    rooms = [f"{kind}-{time.time_ns()}@conference.localhost" for kind in ("pinned", "demand")]
    owner = FixtureClient(port, "user02", "ci-pass-02", "observer")
    user = FixtureClient(port, resource="bookmarks")
    for room in rooms:
        owner.send(f"<presence to='{room}/Owner'><x xmlns='http://jabber.org/protocol/muc'/></presence>")
        owner.send(f"<iq to='{room}' type='set' id='config'><query xmlns='http://jabber.org/protocol/muc#owner'>"
                   "<x xmlns='jabber:x:data' type='submit'/></query></iq>")
        owner.iq("config")
    owner.send(f"<message to='{rooms[1]}' type='groupchat'><body>archive-only-marker</body></message>")
    owner.until(b"</message>")
    user.send("<iq type='set' id='bookmarks'><query xmlns='jabber:iq:private'><storage xmlns='storage:bookmarks'>"
              f"<conference jid='{rooms[0]}' autojoin='true' name='Pinned'><nick>Reader</nick></conference>"
              f"<conference jid='{rooms[1]}' autojoin='false' name='Demand'><nick>Reader</nick></conference>"
              "</storage></query></iq>")
    user.iq("bookmarks")
    user.close()
    profile(root, port, "bookmarks")
    path = root / "profiles" / "bookmarks"
    accounts = path / "accounts.xml"
    original = accounts.read_text()
    options = path / "options.xml"
    ui = options.read_text().replace("<muc><hide-on-autojoin",
                                     '<muc><hide-when-closing type="bool">false</hide-when-closing><hide-on-autojoin')
    env = dict(os.environ, PSIDATADIR=str(root), QT_QPA_PLATFORM="offscreen",
               QT_PLUGIN_PATH=str(probe) + os.pathsep + os.environ.get("QT_PLUGIN_PATH", ""),
               MUC_REMOVE_FILE=str(root / "remove"),
               QT_QPA_GENERIC_PLUGINS="mam-history-probe", MAM_RUNTIME_PROBE_MODE="room-bookmarks")
    for iteration, status in enumerate(("away", "dnd")):
        accounts.write_text(original.replace("</a0>", '<auto-same-status type="bool">true</auto-same-status>'
            f'<last-status type="QString">{status}</last-status><last-status-message type="QString">private-status'
            '</last-status-message><last-with-priority type="bool">false</last-with-priority></a0>'))
        options.write_text(ui)
        if iteration:
            env["MUC_VERIFY_RESTART"] = "1"
        log = root / "psi.log"
        with log.open("w") as output:
            proc = subprocess.Popen([str(psi), "--profile=bookmarks"], env=env, stdout=output, stderr=subprocess.STDOUT)
            try:
                deadline = time.monotonic() + 25
                while "MUC_BOOKMARK_ARCHIVE_READY" not in log.read_text(errors="replace"):
                    if proc.poll() is not None or time.monotonic() > deadline:
                        raise RuntimeError(log.read_text(errors="replace")[-2500:])
                    time.sleep(.1)
                # The GUI batches contact settings writes. Wait for the committed
                # preference and for the independent observer to see the update.
                deadline = time.monotonic() + 6
                seen = []
                while time.monotonic() < deadline:
                    seen.extend(observed(owner))
                    saved = False
                    for db in path.glob("contacts-*.sqlite"):
                        with sqlite3.connect(db) as prefs:
                            saved = prefs.execute("SELECT 1 FROM prefs WHERE name=? AND jid=?",
                                                  ("muc.keep-online", rooms[0])).fetchone()
                        if saved:
                            break
                    if saved and seen and seen[-1].find("show") is None:
                        break
                    time.sleep(.1)
                assert saved, "Missing local presence setting"
                assert seen and all(p.get("from") == rooms[0] + "/Reader" and not p.get("type") for p in seen), seen
                if not iteration:
                    assert seen[0].findtext("show") == "away", ET.tostring(seen[0])
                for p in seen[1 if not iteration else 0:]:
                    assert p.find("show") is None and not p.findtext("status"), ET.tostring(p)
                assert seen[-1].find("show") is None, [ET.tostring(p) for p in seen]
                print("PASS", status, "online while hidden, fetched archive without joining the other room")
                if iteration:
                    (root / "remove").touch()
                    deadline = time.monotonic() + 8
                    while not any(p.get("type") == "unavailable" and p.get("from") == rooms[0] + "/Reader"
                                  for p in observed(owner)):
                        if proc.poll() is not None or time.monotonic() > deadline:
                            raise RuntimeError("Deleting a pinned bookmark did not leave the room")
                        time.sleep(.1)
                    assert proc.poll() is None
                    print("PASS bookmark removal left the hidden room while Psi remained running")
            finally:
                if proc.poll() is None:
                    proc.terminate()
                proc.wait(timeout=10)
        if iteration:
            break
        deadline = time.monotonic() + 8
        while not any(p.get("type") == "unavailable" for p in observed(owner)):
            if time.monotonic() > deadline:
                raise RuntimeError("Psi disconnect did not release the room")
            time.sleep(.1)
    owner.close()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--psi", type=Path, required=True)
    parser.add_argument("--probe", type=Path, required=True)
    parser.add_argument("--port", type=int, default=55324)
    args = parser.parse_args()
    if not __debug__:
        raise RuntimeError("Run without Python optimization")
    with tempfile.TemporaryDirectory() as directory:
        run(args.psi.resolve(), args.probe.resolve(), args.port, Path(directory))
