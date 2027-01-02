"""Verify persistent visibility from a separate account on a real Prosody MUC."""
from pathlib import Path
import os
import subprocess
import sys
import time
import xml.etree.ElementTree as ET

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "mod_muc_jingle" / "tests"))
from integration import Client, MUC, PORT

ROOM = "test@conference.localhost"
NS = "https://psi-im.org/protocol/muc-stay/0"
NODE = "urn:xmpp:bookmarks:1"


def save(client, nick="Alice", stay=True, room=ROOM, auto=False):
    marker = f"<extensions><stay xmlns='{NS}'/></extensions>" if stay else ""
    client.send(f"""<iq type="set" id="save"><pubsub xmlns="http://jabber.org/protocol/pubsub">
        <publish node="{NODE}"><item id="{room}"><conference xmlns="{NODE}" autojoin="{int(auto)}">
        <nick>{nick}</nick>{marker}</conference></item></publish>
        <publish-options><x xmlns="jabber:x:data" type="submit">
        <field var="FORM_TYPE" type="hidden"><value>http://jabber.org/protocol/pubsub#publish-options</value></field>
        <field var="pubsub#persist_items"><value>true</value></field>
        <field var="pubsub#max_items"><value>max</value></field>
        <field var="pubsub#send_last_published_item"><value>never</value></field>
        <field var="pubsub#access_model"><value>whitelist</value></field>
        </x></publish-options></pubsub></iq>""")
    client.result("save")


def online(observer, nick="Alice", offline=False):
    p = observer.receive("presence", f"{ROOM}/{nick}")
    assert p.get("type") == ("unavailable" if offline else None), ET.tostring(p)
    if not offline:
        assert p.find("{*}show") is None, ET.tostring(p)


def observe(resource):
    bob = Client("bob", resource)
    bob.send(f"<presence to='{ROOM}/Bob'><x xmlns='{MUC}'/></presence>")
    online(bob)
    online(bob, "Bob")
    return bob


def check_psi(alice):
    # The control room proves Psi loaded and acted on the same PEP snapshot.
    control = "control@conference.localhost"
    owner = Client("bob", "control")
    owner.join(control, "Bob")
    owner.configure(control, False)
    save(alice, stay=False, room=control, auto=True)
    sys.path.insert(0, str(Path(__file__).resolve().parents[4] / "qa/integration/mam-live"))
    from muc_runtime import profile
    root = Path(os.environ["LAB_DIR"]) / "profile"
    profile(root, PORT, "stay", "alice", "ci-alice")
    env = dict(os.environ, PSIDATADIR=str(root), QT_QPA_PLATFORM="offscreen")
    with (root / "psi.log").open("w") as log:
        process = subprocess.Popen([os.environ["PSI_BIN"], "--profile=stay"], env=env, stdout=log, stderr=log)
        try:
            owner.socket.settimeout(15)
            p = owner.receive("presence", f"{control}/Alice")
            assert p.get("type") is None, ET.tostring(p)
            time.sleep(.5)
            assert process.poll() is None
            # A fresh moderator sees all sessions of the same nick.
            check = Client("bob", "audit")
            check.send(f"<presence to='{ROOM}/Bob'><x xmlns='{MUC}'/></presence>")
            p = check.receive("presence", f"{ROOM}/Alice")
            items = p.findall(f"{{{MUC}#user}}x/{{{MUC}#user}}item")
            assert len(items) == 1 and "/muc-stay-" in items[0].get("jid", ""), ET.tostring(p)
            check.socket.close()
            print("PASS: Psi autojoined the control but did not join the persistent room")
        except Exception:
            print((root / "psi.log").read_text()[-1500:])
            raise
        finally:
            process.terminate()
            process.wait(5)
            owner.socket.close()


def main():
    if not __debug__:
        raise RuntimeError("Run without Python optimization")
    for attempt in range(100):
        try:
            bob = Client("bob", "first")
            break
        except ConnectionRefusedError:
            if attempt == 99:
                raise
            time.sleep(.05)
    if sys.argv[1] == "create":
        bob.join(ROOM, "Bob")
        bob.configure(ROOM, False)
        alice = Client("alice", "desktop")
        alice.send("<iq type='get' id='info' to='localhost'><query xmlns='http://jabber.org/protocol/disco#info'/></iq>")
        assert alice.result("info").find(f".//{{*}}feature[@var='{NS}']") is not None
        save(alice, "NotOnline", stay=False)
        save(alice)
        assert bob.receive("presence").get("from") == ROOM + "/Alice"
        alice.join(ROOM, "Alice")
        alice.socket.close()
        observer = observe("second")
        observer.send(f"<message to='{ROOM}' type='groupchat'><body>while disconnected</body></message>")
        observer.receive("message", f"{ROOM}/Bob")
        print("PASS: ordinary MUC observer sees Alice online after client disconnect")
    elif sys.argv[1] == "kicked":
        time.sleep(1.5)
        bob.send(f"<presence to='{ROOM}/Bob'><x xmlns='{MUC}'/></presence>")
        p = bob.receive("presence")
        while not p.get("from", "").startswith(ROOM + "/"):
            p = bob.receive("presence")
        assert p.get("from") == ROOM + "/Bob", ET.tostring(p)
        print("PASS: restart did not undo a kick")
    else:
        time.sleep(1.5)
        observer = observe("second")
        print("PASS: restored without Alice logging in after server restart")
        alice = Client("alice", "phone")
        alice.send(f"""<iq type='set' id='mam' to='{ROOM}'><query xmlns='urn:xmpp:mam:2' queryid='history'/></iq>""")
        result = alice.receive("message", ROOM)
        assert result.find(".//{urn:xmpp:mam:2}result") is not None, ET.tostring(result)
        assert result.find(".//{jabber:client}body").text == "while disconnected", ET.tostring(result)
        alice.result("mam")
        print("PASS: MAM recovered the message without joining")
        if "PSI_BIN" in os.environ:
            check_psi(alice)
        save(alice, "NewNick")
        online(observer, offline=True)
        online(observer, "NewNick")
        save(alice, stay=False)
        online(observer, "NewNick", True)
        save(alice)
        online(observer)
        alice.send(f"""<iq type='set' id='remove'><pubsub xmlns='http://jabber.org/protocol/pubsub'>
            <retract node='{NODE}'><item id='{ROOM}'/></retract></pubsub></iq>""")
        alice.result("remove")
        online(observer, offline=True)
        print("PASS: nickname change, opt-out and bookmark retraction")
        save(alice)
        online(observer)
        alice.send(f"""<iq type='set' id='purge'><pubsub xmlns='http://jabber.org/protocol/pubsub#owner'>
            <purge node='{NODE}'/></pubsub></iq>""")
        alice.result("purge")
        online(observer, offline=True)
        print("PASS: purging the bookmark node releases the server resource")
        save(alice)
        online(observer)
        observer.send(f"""<iq type='set' id='kick' to='{ROOM}'><query xmlns='{MUC}#admin'>
            <item nick='Alice' role='none'/></query></iq>""")
        observer.result("kick")
        print("PASS: moderator removed the persistent participant")


if __name__ == "__main__":
    main()
