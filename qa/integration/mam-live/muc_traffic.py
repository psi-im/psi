#!/usr/bin/env python3
"""Real Psi/Prosody traffic regression for a large MUC with advertised metadata."""
import argparse
import base64
import hashlib
import os
from pathlib import Path
import re
import subprocess
import time
import xml.etree.ElementTree as ET
from xml.sax.saxutils import quoteattr

from muc_runtime import FixtureClient, profile

COUNT = 64


def check_roster_cache(path, room, contact):
    root = ET.parse(path).getroot()
    cached = {jid.text.split("/", 1)[0] for jid in root.findall(".//{*}roster-cache/*/{*}jid") if jid.text}
    assert contact in cached, "ordinary roster contact with no subscription was lost"
    assert room not in cached, "joined room persisted as a roster contact"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--psi", type=Path, required=True)
    parser.add_argument("--probe", type=Path, required=True)
    parser.add_argument("--port", type=int, default=55324)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=False)
    room = f"traffic-{time.time_ns()}@conference.localhost"
    fixtures = []
    process = None
    try:
        owner = FixtureClient(args.port, "user02", "ci-pass-02", "traffic-owner")
        fixtures.append(owner)
        owner.send(f"<presence to={quoteattr(room + '/Owner')}><x xmlns='http://jabber.org/protocol/muc'/></presence>")
        owner.until(b"110")
        owner.send(f"<iq to={quoteattr(room)} type='set' id='config'><query xmlns='http://jabber.org/protocol/muc#owner'>"
                   "<x xmlns='jabber:x:data' type='submit'/></query></iq>")
        owner.iq("config")
        for number in range(COUNT):
            peer = FixtureClient(args.port, "user02", "ci-pass-02", f"traffic-{number}")
            fixtures.append(peer)
            nick = f"Guest{number:03d}"
            # Several occupants share a valid-format but previously unseen
            # caps key. Every guest advertises a different PHOTO hash, except
            # the final guest which has no advertised photo at all.
            caps = base64.b64encode(hashlib.sha1(f"fixture-caps-{number // 4}".encode()).digest()).decode()
            photo = hashlib.sha1(f"fixture-photo-{number}".encode()).hexdigest()
            avatar = (f"<x xmlns='vcard-temp:x:update'><photo>{photo}</photo></x>"
                      if number != COUNT - 1 else "")
            peer.send(f"<presence to={quoteattr(room + '/' + nick)}>"
                      f"<c xmlns='http://jabber.org/protocol/caps' node='https://psi.test/fixture' hash='sha-1' ver='{caps}'/>"
                      f"{avatar}<x xmlns='http://jabber.org/protocol/muc'><history maxstanzas='0'/></x></presence>")
            peer.until(b"110")
        bookmarks = FixtureClient(args.port, resource="traffic-bookmarks")
        fixtures.append(bookmarks)
        bookmarks.send("<iq type='set' id='bookmarks'><query xmlns='jabber:iq:private'>"
                       f"<storage xmlns='storage:bookmarks'><conference jid={quoteattr(room)} autojoin='true' name='Traffic'>"
                       "<nick>Reader</nick></conference></storage></query></iq>")
        bookmarks.iq("bookmarks")
        # A real contact with subscription=none must survive the same snapshot.
        contact = "user02@localhost"
        bookmarks.send("<iq type='set' id='contact'><query xmlns='jabber:iq:roster'>"
                       f"<item jid={quoteattr(contact)} name='Contact'/></query></iq>")
        bookmarks.iq("contact")

        for mode in ("disabled", "enabled"):
            out = args.output / mode
            out.mkdir()
            root = out / "profile"
            profile(root, args.port, "traffic")
            config = root / "profiles" / "traffic" / "options.xml"
            enabled = "true" if mode == "enabled" else "false"
            text = config.read_text().replace("<height>900</height>", "<height>420</height>")
            text = text.replace("<ui><tabs>", f"<service-discovery><enable-entity-capabilities type='bool'>true</enable-entity-capabilities></service-discovery>"
                                f"<ui><chat><avatars><show type='bool'>{enabled}</show></avatars></chat><tabs>")
            text = text.replace("<muc><hide-on-autojoin", f"<muc><userlist><avatars><show type='bool'>{enabled}</show></avatars>"
                                f"<show-client-icons type='bool'>{enabled}</show-client-icons></userlist><hide-on-autojoin")
            config.write_text(text)
            log = out / "psi.log"
            control = out / "control"
            control.write_text("top")
            env = dict(os.environ, PSIDATADIR=str(root.resolve()), QT_QPA_PLATFORM="offscreen",
                       QT_LOGGING_RULES="psi.muc.metadata.debug=true;psi.history.debug=true",
                       QT_PLUGIN_PATH=str(args.probe.resolve()) + os.pathsep + os.environ.get("QT_PLUGIN_PATH", ""),
                       QT_QPA_GENERIC_PLUGINS="mam-history-probe", MAM_RUNTIME_PROBE_MODE="muc-traffic",
                       MUC_TRAFFIC_CONTROL=str(control.resolve()))
            with log.open("w") as output:
                process = subprocess.Popen([str(args.psi.resolve()), "--profile=traffic"], env=env,
                                           stdout=output, stderr=subprocess.STDOUT)
                try:
                    def wait(check, description, timeout=90):
                        deadline = time.monotonic() + timeout
                        while time.monotonic() < deadline and process.poll() is None:
                            if check():
                                return
                            time.sleep(.1)
                        raise RuntimeError(f"timeout: {description}; see {log}")

                    def state():
                        ready = False
                        visible = set()
                        view_mode = ""
                        total = 0
                        requests = []
                        for line in log.read_text(errors="replace").splitlines():
                            # Psi appends source location after the Qt message. It is
                            # not part of the final occupant nickname.
                            line = re.sub(r" \([^\r\n]*:\d+, [^\r\n]*\)$", "", line)
                            if f"MUC_METADATA_READY {room} " in line:
                                ready = True
                            match = re.search(r"MUC_TRAFFIC_VISIBLE mode=(\w+) total=(\d+) nicks=(.*)$", line)
                            if match:
                                view_mode, total, nicks = match.groups()
                                total = int(total)
                                visible = set(nicks.split(",")) if nicks else set()
                            match = re.search(r"MUC_METADATA_IQ (disco|vcard) (\S+)", line)
                            if match and match[2].startswith(room + "/"):
                                kind, target = match.groups()
                                nick = target.split("/", 1)[1]
                                if not nick.startswith("Guest"):
                                    continue
                                assert ready, f"metadata IQ before self-presence: {line}"
                                assert nick in visible, f"metadata IQ for invisible occupant {nick}: {visible}"
                                assert mode == "enabled", f"disabled metadata still queried: {line}"
                                requests.append((kind, nick, view_mode))
                        return ready, total, visible, view_mode, requests

                    wait(lambda: state()[0] and state()[1] >= COUNT + 1 and state()[2],
                         "initial roster complete with visible rows")
                    ready, total, visible, _, _ = state()
                    assert len(visible) < total, "fixture must include offscreen participants"
                    if mode == "disabled":
                        time.sleep(5)
                        assert not state()[4], "disabled metadata generated network traffic"
                    else:
                        wait(lambda: {kind for kind, _, _ in state()[4]} == {"disco", "vcard"},
                             "visible avatars and client icons produce demand")
                        top_visible = state()[2]
                        control.write_text("bottom")
                        wait(lambda: state()[3] == "bottom" and state()[2] - top_visible, "scroll to new occupants")
                        wait(lambda: any(view == "bottom" and nick not in top_visible
                                         for _, nick, view in state()[4]), "demand follows scrolling")
                        requests = state()[4]
                        caps_nodes = [int(nick[5:]) // 4 for kind, nick, _ in requests if kind == "disco"]
                        assert len(caps_nodes) == len(set(caps_nodes)), "repeated discovery of the same caps node"
                        assert all(nick != f"Guest{COUNT - 1:03d}" for kind, nick, _ in requests if kind == "vcard"), "no PHOTO hash but requested vCard"
                    requests = state()[4]
                    print(f"MUC_TRAFFIC_RESULT=success mode={mode} total={total} requests={len(requests)}", flush=True)
                finally:
                    process.terminate()
                    try:
                        process.wait(timeout=5)
                    except subprocess.TimeoutExpired:
                        process.kill()
                        process.wait()
                    exit_code = process.returncode
                    process = None
                # Iris handles SIGTERM through the same quit path as the toolbar.
                assert exit_code == 0, "Psi did not exit cleanly with the room open"
                check_roster_cache(config.with_name("accounts.xml"), room, contact)
    finally:
        if process is not None:
            process.kill()
            process.wait()
        for fixture in reversed(fixtures):
            try:
                fixture.close()
            except OSError:
                pass


if __name__ == "__main__":
    main()
