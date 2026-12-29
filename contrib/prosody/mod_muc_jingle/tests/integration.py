#!/usr/bin/env python3
"""Exercise real c2s streams with distinct bound resources, without client plugins."""
import base64
import itertools
import os
import socket
import time
import xml.etree.ElementTree as ET

PORT = int(os.environ["LAB_PORT"])
ENABLED = os.environ["WITH_MODULE"] == "1"
JINGLE = "urn:xmpp:jingle:1"
MUC = "http://jabber.org/protocol/muc"
IDS = itertools.count()
STREAM = ("<stream:stream xmlns='jabber:client' xmlns:stream='http://etherx.jabber.org/streams'"
          " to='localhost' version='1.0'>")


class Client:
    def __init__(self, user, resource):
        self.jid = f"{user}@localhost/{resource}"
        self.socket = socket.create_connection(("127.0.0.1", PORT), 5)
        self.stream()
        auth = base64.b64encode(f"\0{user}\0ci-{user}".encode()).decode()
        self.send(f"<auth xmlns='urn:ietf:params:xml:ns:xmpp-sasl' mechanism='PLAIN'>{auth}</auth>")
        self.receive("success")
        self.stream()
        self.send("<iq type='set' id='bind'><bind xmlns='urn:ietf:params:xml:ns:xmpp-bind'>"
                  f"<resource>{resource}</resource></bind></iq>")
        assert self.result("bind").find(".//{*}jid").text == self.jid
        self.send("<presence/>")

    def stream(self):
        self.parser = ET.XMLPullParser(["end"])
        self.send(STREAM)
        self.receive("features")

    def send(self, xml):
        self.socket.sendall(xml.encode())

    def receive(self, tag, sender=None):
        while True:
            for _, el in self.parser.read_events():
                name = el.tag.split("}")[-1]
                if name == tag and (sender is None or el.get("from") == sender):
                    return el
                if name in ("iq", "failure") or (name == "presence" and el.get("type") == "error"):
                    raise AssertionError((self.jid, tag, sender, ET.tostring(el)))
            data = self.socket.recv(65536)
            if not data:
                raise EOFError(self.jid)
            self.parser.feed(data)

    def result(self, iq_id, kind="result"):
        reply = self.receive("iq")
        assert (reply.get("id"), reply.get("type")) == (iq_id, kind), ET.tostring(reply)
        return reply

    def join(self, room, nick, owner=None, public=False):
        self.nick = f"{room}/{nick}"
        self.send(f"<presence to='{self.nick}'><x xmlns='{MUC}'/></presence>")
        if owner:
            presence = self.receive("presence", owner.nick)
            item = presence.find(f"{{{MUC}#user}}x/{{{MUC}#user}}item")
            assert item is not None and bool(item.get("jid")) == public, ET.tostring(presence)
        self.receive("presence", self.nick)

    def configure(self, room, public):
        who = "anyone" if public else "moderators"
        self.send(f"<iq to='{room}' type='set' id='config'><query xmlns='{MUC}#owner'>"
                  "<x xmlns='jabber:x:data' type='submit'><field var='FORM_TYPE' type='hidden'>"
                  f"<value>{MUC}#roomconfig</value></field><field var='muc#roomconfig_whois'>"
                  f"<value>{who}</value></field></x></query></iq>")
        self.result("config")


def request(sender, dest, action, sid):
    iq_id = f"iq-{next(IDS)}"
    content = ("<content creator='initiator' name='file'>"
               "<description xmlns='urn:xmpp:jingle:apps:file-transfer:5'>"
               "<file><name>test.bin</name><size>4</size></file></description>"
               "<transport xmlns='urn:xmpp:jingle:transports:ibb:1' sid='data' block-size='4096'/>"
               "</content>")
    if action == "session-terminate":
        content = "<reason><success/></reason>"
    elif action == "transport-info":
        content = ("<content creator='initiator' name='file'>"
                   "<transport xmlns='urn:xmpp:jingle:transports:ice:0'><gathering-complete/></transport></content>")
    sender.send(f"<iq type='set' id='{iq_id}' to='{dest.nick}'>"
                f"<jingle xmlns='{JINGLE}' sid='{sid}' action='{action}'>{content}</jingle></iq>")
    return iq_id


def deliver(sender, dest, action, sid, error=False):
    iq_id = request(sender, dest, action, sid)
    iq = dest.receive("iq", sender.nick)
    assert iq.get("to") == dest.jid and iq.get("type") == "set", ET.tostring(iq)
    jingle = iq.find(f"{{{JINGLE}}}jingle")
    assert jingle.get("action") == action and jingle.get("sid") == sid
    assert sender.jid.split("/")[0] not in ET.tostring(iq, encoding="unicode")
    kind = "error" if error else "result"
    body = ("<error type='cancel'><item-not-found xmlns='urn:ietf:params:xml:ns:xmpp-stanzas'/>"
            "<unknown-session xmlns='urn:xmpp:jingle:errors:1'/></error>" if error else "")
    dest.send(f"<iq type='{kind}' to='{sender.nick}' id='{iq.get('id')}'>{body}</iq>")
    reply = sender.result(iq_id, kind)
    assert reply.get("from") == dest.nick and reply.get("to") == sender.jid


def reject(sender, dest, action, sid, condition="item-not-found"):
    reply = sender.result(request(sender, dest, action, sid), "error")
    assert reply.find(f".//{{urn:ietf:params:xml:ns:xmpp-stanzas}}{condition}") is not None, ET.tostring(reply)
    if condition == "item-not-found":
        assert reply.find(".//{urn:xmpp:jingle:errors:1}unknown-session") is not None


def ordinary_iq(sender, primary):
    # A fresh non-Jingle IQ still goes to the original primary resource.
    sender.send(f"<iq type='get' id='ping' to='{primary.nick}'><ping xmlns='urn:xmpp:ping'/></iq>")
    ping = primary.receive("iq", sender.nick)
    assert ping.find("{urn:xmpp:ping}ping") is not None
    primary.send(f"<iq type='result' to='{sender.nick}' id='{ping.get('id')}'/>")
    assert sender.result("ping").get("from") == primary.nick


def scenario(public):
    room = ("public" if public else "private") + str(int(ENABLED)) + "@conference.localhost"
    phone, desktop, peer, tablet = clients = [
        Client("alice", "phone"), Client("alice", "desktop"),
        Client("bob", "desktop"), Client("bob", "tablet")]
    try:
        phone.join(room, "A")
        phone.configure(room, public)
        desktop.join(room, "A")
        peer.join(room, "B", phone, public)
        tablet.join(room, "B", phone, public)
        deliver(desktop, peer, "session-initiate", "one")
        if not ENABLED:
            deliver(peer, phone, "session-accept", "one", error=True)
            print("BASELINE reproduced wrong device", room)
            return
        deliver(desktop, peer, "transport-info", "one")
        deliver(phone, peer, "session-initiate", "two")
        reject(tablet, desktop, "session-accept", "one")
        reject(phone, peer, "session-initiate", "one", "conflict")
        deliver(peer, desktop, "session-accept", "one")
        ordinary_iq(tablet, phone)
        deliver(peer, phone, "session-accept", "two")
        reject(desktop, peer, "session-initiate", "third", "resource-constraint")
        deliver(peer, desktop, "transport-info", "one", error=True)
        reject(phone, peer, "session-terminate", "one")
        deliver(peer, desktop, "session-terminate", "one")
        reject(peer, desktop, "transport-info", "one")
        deliver(phone, peer, "session-terminate", "two")
        deliver(tablet, phone, "session-initiate", "one")
        deliver(phone, tablet, "session-accept", "one")
        deliver(tablet, phone, "transport-info", "one")
        tablet.send(f"<presence type='unavailable' to='{tablet.nick}'/>")
        tablet.receive("presence", tablet.nick)
        tablet.join(room, "B")
        reject(phone, tablet, "transport-info", "one")
        deliver(desktop, peer, "session-initiate", "expire")
        time.sleep(3.2)
        reject(peer, desktop, "session-accept", "expire")
        print("PASS", room, "two resources per nick, interleaved sessions, cleanup and expiry")
    finally:
        for client in clients:
            client.socket.close()


if __name__ == "__main__":
    if not __debug__:
        raise RuntimeError("Run without Python optimization")
    for attempt in range(100):
        try:
            socket.create_connection(("127.0.0.1", PORT), 1).close()
            break
        except OSError:
            time.sleep(0.05)
    for mode in [False, True]:
        scenario(mode)
