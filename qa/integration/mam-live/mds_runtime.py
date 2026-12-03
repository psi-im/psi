#!/usr/bin/env python3
"""XEP-0490 MUC smoke test: real Psi, a second resource, and a room sender."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import time
import xml.etree.ElementTree as ET
from xml.sax.saxutils import quoteattr

from muc_runtime import FixtureClient, profile

NODE = "urn:xmpp:mds:displayed:0"
SID = "{urn:xmpp:sid:0}stanza-id"
PUBSUB = "{http://jabber.org/protocol/pubsub}"
OPTIONS = {
    "pubsub#persist_items": "true",
    "pubsub#max_items": "max",
    "pubsub#send_last_published_item": "never",
    "pubsub#access_model": "whitelist",
}


def send_room(sender, room, number):
    msgid = f"mds-{number}"
    sender.send(f"<message to={quoteattr(room)} type='groupchat' id='{msgid}'>"
                f"<body>MDS message {number}</body></message>")
    prefix = sender.until(f"<body>MDS message {number}</body>".encode())
    stanza = prefix[prefix.rfind(b"<message"):] + sender.until(b"</message>")
    message = ET.fromstring(stanza)
    sid = next((e for e in message.findall(SID) if e.get("by") == room), None)
    assert sid is not None and sid.get("id"), f"room did not assign a stanza-id: {stanza!r}"
    assert sid.get("id") != msgid, "fixture must distinguish sender and room IDs"
    return sid.get("id")


def state(phone, room):
    phone.send(f"<iq type='get' id='mds-get'><pubsub xmlns='{PUBSUB[1:-1]}'>"
               f"<items node='{NODE}'><item id={quoteattr(room)}/></items></pubsub></iq>")
    try:
        result = ET.fromstring(phone.iq("mds-get"))
    except RuntimeError as exc:
        if "item-not-found" in str(exc):
            return None
        raise
    for item in result.iter(PUBSUB + "item"):
        if item.get("id") == room:
            sid = item.find(f"{{{NODE}}}displayed/{SID}")
            assert sid is not None and sid.get("by") == room, "incorrect MUC stanza-id issuer"
            return sid.get("id")
    return None


def publish(phone, room, uid):
    fields = "".join(f"<field var='{k}'><value>{v}</value></field>" for k, v in OPTIONS.items())
    phone.send(f"<iq type='set' id='mds-publish'><pubsub xmlns='{PUBSUB[1:-1]}'>"
               f"<publish node='{NODE}'><item id={quoteattr(room)}><displayed xmlns='{NODE}'>"
               f"<stanza-id xmlns='urn:xmpp:sid:0' by={quoteattr(room)} id={quoteattr(uid)}/>"
               "</displayed></item></publish><publish-options><x xmlns='jabber:x:data' type='submit'>"
               "<field var='FORM_TYPE' type='hidden'><value>http://jabber.org/protocol/pubsub#publish-options</value>"
               f"</field>{fields}</x></publish-options></pubsub></iq>")
    phone.iq("mds-publish")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--psi", type=Path, required=True)
    parser.add_argument("--probe", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--port", type=int, default=55323)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=False)
    room = f"mds-{time.time_ns()}@conference.localhost"
    sender = FixtureClient(args.port, "user02", "ci-pass-02", "mds-sender")
    phone = FixtureClient(args.port, resource="mds-phone")
    process = None
    log = args.output / "psi.log"
    control = args.output / "control"
    try:
        sender.send(f"<presence to={quoteattr(room + '/Sender')}><x xmlns='http://jabber.org/protocol/muc'/></presence>")
        sender.until(b"110")
        sender.send(f"<iq to={quoteattr(room)} type='set' id='config'><query xmlns='http://jabber.org/protocol/muc#owner'>"
                    "<x xmlns='jabber:x:data' type='submit'/></query></iq>")
        sender.iq("config")
        phone.send("<iq type='set' id='bookmarks'><query xmlns='jabber:iq:private'>"
                   f"<storage xmlns='storage:bookmarks'><conference jid={quoteattr(room)} autojoin='true' name='MDS'>"
                   "<nick>Reader</nick></conference></storage></query></iq>")
        phone.iq("bookmarks")
        profile(args.output / "profile", args.port, "mds")
        env = dict(os.environ, PSIDATADIR=str((args.output / "profile").resolve()),
                   QT_QPA_PLATFORM="offscreen", QT_LOGGING_RULES="psi.history.debug=true",
                   QT_PLUGIN_PATH=str(args.probe.resolve()) + os.pathsep + os.environ.get("QT_PLUGIN_PATH", ""),
                   QT_QPA_GENERIC_PLUGINS="mam-history-probe", MAM_RUNTIME_PROBE_MODE="displayed-sync",
                   MDS_PROBE_CONTROL=str(control.resolve()))
        control.write_text("active")
        with log.open("w") as output:
            process = subprocess.Popen([str(args.psi.resolve()), "--profile=mds"], env=env,
                                       stdout=output, stderr=subprocess.STDOUT)

            def wait(check, description, timeout=45):
                deadline = time.monotonic() + timeout
                while time.monotonic() < deadline and process.poll() is None:
                    if check():
                        return
                    time.sleep(.2)
                raise RuntimeError(f"timeout: {description}; see {log}")

            def report(mode, last=None, unread=None):
                rows = re.findall(r"MDS_PROBE mode=(\w+) last=(\d+) unread=(\d+) boundary=(\d+)",
                                  log.read_text(errors="replace"))
                if not rows:
                    return False
                actual_mode, actual_last, actual_unread, _ = rows[-1]
                return (actual_mode == mode and (last is None or int(actual_last) == last)
                        and (unread is None or int(actual_unread) == unread))

            wait(lambda: report("active") and "archiveReady= true" in log.read_text(errors="replace"),
                 "Psi joined the room")
            first = send_room(sender, room, 1)
            wait(lambda: state(phone, room) == first, "Psi published room SID without markable")
            print("MDS_RUNTIME publication=ok", flush=True)
            control.write_text("inactive")
            wait(lambda: report("inactive", 1, 0), "room inactive")
            # Let the actual window deactivation commit its unread boundary.
            time.sleep(.3)
            second = send_room(sender, room, 2)
            third = send_room(sender, room, 3)
            wait(lambda: report("inactive", 3, 2), "two unread messages")
            assert state(phone, room) == first, "inactive room published a new cursor"
            publish(phone, room, second)
            wait(lambda: report("inactive", 3, 1), "partial remote read")
            publish(phone, room, first)
            publish(phone, room, "nonexistent-room-uid")
            time.sleep(.5)
            assert report("inactive", 3, 1), "stale or unknown cursor changed unread count"
            publish(phone, room, third)
            wait(lambda: report("inactive", 3, 0), "final remote read")
            print("MDS_RUNTIME_RESULT=success publication=ok partial=ok stale=ok remote=ok", flush=True)
    finally:
        if process is not None:
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
        phone.close()
        sender.close()


if __name__ == "__main__":
    main()
