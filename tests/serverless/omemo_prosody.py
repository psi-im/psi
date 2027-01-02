#!/usr/bin/env python3
"""Two real Psi GUI clients; fresh accounts and keys, OMEMO, OpenPGP or OTR."""
import argparse
import base64
import hashlib
import json
from datetime import datetime, timezone
import os
from pathlib import Path
import re
import sqlite3
import struct
import urllib.parse
import urllib.request
import zlib
import subprocess
import sys
import tempfile
import time
import xml.etree.ElementTree as ET
from xml.sax.saxutils import quoteattr

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "qa/integration/mam-live"))
from muc_runtime import FixtureClient, profile
from otr_prosody import roster_subscription, stop

# HistoryEventFactory::encode uses 1 for originLocal and 2 for remote.
EDB_OUTGOING = 1
EDB_INCOMING = 2


def fixture(port, user):
    return FixtureClient(port, user, "ci-pass-" + user[-2:], "omemo-fixture")


def roster_empty(client):
    client.send("<iq type='get' id='empty-roster'><query xmlns='jabber:iq:roster'/></iq>")
    return not ET.fromstring(client.iq("empty-roster")).findall(".//{jabber:iq:roster}item")


def prepare_file_room(clients, solo=False):
    room = "files@rooms.localhost"
    owner = clients[0]
    owner.send(f"<presence to='{room}/Setup'><x xmlns='http://jabber.org/protocol/muc'/></presence>")
    owner.until(b"110")
    owner.send(f"<iq type='set' to='{room}' id='configure'><query xmlns='http://jabber.org/protocol/muc#owner'>"
               "<x xmlns='jabber:x:data' type='submit'>"
               "<field var='FORM_TYPE' type='hidden'><value>http://jabber.org/protocol/muc#roomconfig</value></field>"
               "<field var='muc#roomconfig_persistentroom'><value>1</value></field>"
               "<field var='muc#roomconfig_membersonly'><value>1</value></field>"
               "<field var='muc#roomconfig_whois'><value>anyone</value></field>"
               "</x></query></iq>")
    owner.iq("configure")
    owner.send(f"<iq type='get' to='{room}' id='room-info'>"
               "<query xmlns='http://jabber.org/protocol/disco#info'/></iq>")
    info = ET.fromstring(owner.iq("room-info"))
    if not any(f.get("var") == "urn:xmpp:occupant-id:0"
               for f in info.iter("{http://jabber.org/protocol/disco#info}feature")):
        raise RuntimeError("The encrypted correction fixture requires XEP-0421")
    owner.send(f"<iq type='set' to='{room}' id='grant'><query xmlns='http://jabber.org/protocol/muc#admin'>"
               "<item jid='user02@localhost' affiliation='owner'/></query></iq>")
    owner.iq("grant")
    owner.send(f"<presence to='{room}/Setup' type='unavailable'/>")
    owner.until(b"</presence>")
    for client, nick in zip(clients, ("Alice",) if solo else ("Alice", "Bob")):
        client.send("<iq type='set' id='bookmarks'><query xmlns='jabber:iq:private'>"
                    f"<storage xmlns='storage:bookmarks'><conference jid='{room}' autojoin='true' name='Files'>"
                    f"<nick>{nick}</nick></conference></storage></query></iq>")
        client.iq("bookmarks")


def verify_upload_limit(client, inputs):
    # Ensure the component really advertises the test limit and accepts a small slot.
    client.send("<iq type='get' to='upload.localhost' id='upload-info'>"
                "<query xmlns='http://jabber.org/protocol/disco#info'/></iq>")
    info = ET.fromstring(client.iq("upload-info"))
    ns = "urn:xmpp:http:upload:0"
    if not any(f.get("var") == ns for f in info.iter("{http://jabber.org/protocol/disco#info}feature")):
        raise RuntimeError("HTTP Upload was not advertised")
    limits = [int(field.findtext("{jabber:x:data}value")) for field in info.iter("{jabber:x:data}field")
              if field.get("var") == "max-file-size"]
    sizes = [path.stat().st_size for path in inputs.values()]
    if not limits or set(limits) != {512} or min(sizes) <= max(limits):
        raise RuntimeError(f"Expected oversized test files, got sizes={sizes}, limits={limits}")
    client.send("<iq type='get' to='upload.localhost' id='small-slot'>"
                "<request xmlns='urn:xmpp:http:upload:0' filename='probe.bin' size='32' "
                "content-type='application/octet-stream'/></iq>")
    slot = ET.fromstring(client.iq("small-slot")).find(f"{{{ns}}}slot")
    if slot is None or slot.find(f"{{{ns}}}put") is None or slot.find(f"{{{ns}}}get") is None:
        raise RuntimeError("Upload service did not grant a small slot")
    print(f"OMEMO_UI_UPLOAD_LIMIT limit={limits[0]} sizes={sizes}", flush=True)


def upload_path(url):
    parsed = urllib.parse.urlsplit(url)
    if (parsed.scheme != "https" or parsed.netloc != "localhost:55324"
            or not parsed.path.startswith("/file_share/") or parsed.fragment):
        raise RuntimeError("Unexpected upload server or path")
    return parsed.path


def stream_digest(stream):
    digest = hashlib.sha256()
    for chunk in iter(lambda: stream.read(256 * 1024), b""):
        digest.update(chunk)
    return digest.digest()


def send_file_source(alice, path):
    size = path.stat().st_size
    mime = "image/png" if path.suffix == ".png" else "application/octet-stream"
    ns = "{urn:xmpp:http:upload:0}"
    alice.send("<iq type='get' to='upload.localhost' id='original-slot'>"
               f"<request xmlns='urn:xmpp:http:upload:0' filename='{path.name}' size='{size}' "
               f"content-type='{mime}'/></iq>")
    slot = ET.fromstring(alice.iq("original-slot")).find(ns + "slot")
    put = slot.find(ns + "put")
    original = slot.find(ns + "get").attrib["url"]
    upload_path(original)
    upload_path(put.attrib["url"])
    headers = {h.attrib["name"]: h.text for h in put.findall(ns + "header")
               if h.attrib["name"].lower() in ("authorization", "cookie", "expires")}
    headers.update({"Content-Type": mime, "Content-Length": str(size)})
    with path.open("rb") as data:
        digest = stream_digest(data)
        data.seek(0)
        request = urllib.request.Request(put.attrib["url"], data, headers, method="PUT")
        with urllib.request.urlopen(request, timeout=60) as response:
            response.read()
    alice.send("<message to='user02@localhost/psi-runtime' type='chat' id='original-file'>"
               "<body>forward-caption</body><file-sharing xmlns='urn:xmpp:sfs:0' disposition='inline' id='1'>"
               f"<file xmlns='urn:xmpp:file:metadata:0'><name>{path.name}</name><media-type>{mime}</media-type>"
               f"<size>{size}</size><hash xmlns='urn:xmpp:hashes:2' algo='sha-256'>{base64.b64encode(digest).decode()}</hash></file>"
               f"<sources><url-data xmlns='http://jabber.org/protocol/url-data' target={quoteattr(original)}/>"
               "</sources></file-sharing></message>")
    return original, digest


def receive_file_copy(carol):
    # Only use the URL from the new outer share, without Alice's slot or Bob's cache.
    while True:
        raw = carol.until(b"</message>")
        stanza = ET.fromstring(raw[raw.rindex(b"<message"):])
        if stanza.get("from", "").split("/")[0] != "user02@localhost":
            continue
        shares = stanza.findall("{urn:xmpp:sfs:0}file-sharing")
        if not shares:
            continue
        share, = shares
        source, = share.findall("{urn:xmpp:sfs:0}sources/{http://jabber.org/protocol/url-data}url-data")
        target = source.attrib["target"]
        upload_path(target)
        with urllib.request.urlopen(target, timeout=10) as response:
            return raw, target, stream_digest(response)


def cached_image(base, role, plain):
    for path in (base / role / "profiles/default/shares").rglob("*"):
        try:
            if path.is_file() and path.stat().st_size == len(plain) and path.read_bytes() == plain:
                return True
        except FileNotFoundError:
            continue
    return False


def devices_ready(client, wire_profile, minimum=1):
    node = ("eu.siacs.conversations.axolotl.devicelist" if wire_profile == "legacy"
            else "urn:xmpp:omemo:2:devices")
    client.send(f"<iq type='get' id='devices-check'><pubsub xmlns='http://jabber.org/protocol/pubsub'>"
                f"<items node='{node}'/></pubsub></iq>")
    try:
        response = ET.fromstring(client.iq("devices-check"))
    except RuntimeError:
        return False
    return len({e.get("id") for e in response.iter() if e.tag.endswith("}device") and e.get("id")}) >= minimum


def signed_presence_ready(client, user, require_signature=True):
    # The resource must have sent initial available presence, not merely
    # answered disco after binding. The latter can precede account readiness.
    expected = f"{user}@localhost/psi-runtime".encode()
    pattern = re.compile(rb"<presence\b[^>]*(?:/>|>[\s\S]*?</presence>)")
    deadline = time.monotonic() + 20
    old_timeout = client.socket.gettimeout()
    try:
        while time.monotonic() < deadline:
            match = pattern.search(client.buffer)
            if match:
                raw = match.group()
                client.buffer = client.buffer[match.end():]
                presence = ET.fromstring(raw)
                if (presence.get("from", "").encode() == expected
                        and presence.get("type", "available") == "available"):
                    if require_signature:
                        signatures = presence.findall("{jabber:x:signed}x")
                        if len(signatures) != 1 or not (signatures[0].text or "").strip():
                            raise RuntimeError(f"{user}: expected exactly one nonempty OpenPGP presence signature")
                    return presence
                continue
            client.socket.settimeout(max(.1, deadline - time.monotonic()))
            data = client.socket.recv(65536)
            if not data:
                raise RuntimeError(f"{user}: fixture disconnected while waiting for signed presence")
            client.buffer += data
        raise RuntimeError(f"{user}: initial signed presence not received")
    finally:
        client.socket.settimeout(old_timeout)


def wait_for(predicate, label, processes, timeout=45):
    deadline = time.monotonic() + timeout
    while not predicate():
        exited = [(process.pid, process.returncode) for process in processes if process.poll() is not None]
        if exited:
            raise RuntimeError(f"Psi exited while waiting for {label}: {exited}")
        if time.monotonic() >= deadline:
            raise RuntimeError(f"Timed out waiting for {label}")
        time.sleep(.1)


def gpg_env(home):
    runtime = home.parent / ("runtime-" + home.name)
    runtime.mkdir(mode=0o700, exist_ok=True)
    return dict(os.environ, HOME=str(home.parent), GNUPGHOME=str(home),
                XDG_RUNTIME_DIR=str(runtime))


def gpg(home, *args, data=None, check=True):
    return subprocess.run(["gpg", "--homedir", str(home), "--batch", *args],
                          input=data, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                          env=gpg_env(home), check=check, timeout=30)


def generate_key(home, identity):
    home.mkdir(parents=True, mode=0o700)
    gpg(home, "--pinentry-mode", "loopback", "--passphrase", "",
        "--quick-generate-key", identity, "rsa2048", "sign,encrypt", "0")
    listing = gpg(home, "--with-colons", "--list-secret-keys").stdout.decode()
    key_id = next(line.split(":")[4] for line in listing.splitlines() if line.startswith("sec:"))
    return key_id, gpg(home, "--armor", "--export", key_id).stdout


def test_png(role):
    # A real PNG with a distinct, deterministic pixel pattern for each sender.
    width, height = 48, 32
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    seed = 43 if role == "alice" else 97
    pixels = b"".join(
        b"\0" + bytes((x * 7 + y * 13 + seed + channel * 41) % 256
                       for x in range(width) for channel in range(3))
        for y in range(height))
    return (b"\x89PNG\r\n\x1a\n"
            + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(pixels)) + chunk(b"IEND", b""))


def shared_room(args, base, clients, processes, env):
    # Both standalone clients have exited. Reuse their trusted identities and
    # sessions in one profile, without copying any room history or UI state.
    # The roster probes were disconnected before the direct chat exchange.
    for user in ("user01", "user02"):
        clients.append(fixture(args.port, user))
    prepare_file_room(clients)
    home = base / "alice"
    ns = "{http://psi-im.org/options}"
    account_file = Path("profiles/default/accounts.xml")
    xml = ET.parse(base / "alice.xml")
    accounts = xml.getroot().find(ns + "accounts")
    bob = ET.parse(base / "bob.xml").getroot().find(ns + "accounts/" + ns + "a0")
    bob.tag = ns + "a1"
    accounts.append(bob)
    xml.write(home / account_file, encoding="utf-8")
    source, = (base / "bob").rglob("omemo-mam-bob.sqlite")
    target, = home.rglob("omemo-mam-runtime.sqlite")
    with sqlite3.connect(source) as db, sqlite3.connect(target.with_name(source.name)) as dest:
        db.backup(dest)

    contacts, = (base / "bob").rglob("contacts-*.sqlite")
    with sqlite3.connect(contacts) as db, sqlite3.connect(target.with_name(contacts.name)) as dest:
        db.backup(dest)

    # Use the exact same accounts on restart. Let Psi persist its own options.
    login = (home / account_file).read_bytes()
    legacy = "eu.siacs.conversations.axolotl"
    clients[0].send(f"<iq type='get' id='before'><pubsub xmlns='http://jabber.org/protocol/pubsub'>"
                    f"<items node='{legacy}.devicelist'/></pubsub></iq>")
    ids = [el.attrib["id"] for el in ET.fromstring(clients[0].iq("before")).iter("{"+legacy+"}device")]
    if not ids or not devices_ready(clients[0], args.profile):
        raise RuntimeError("Missing initial OMEMO devices")

    log = args.output / "shared.log"
    with log.open("w") as output:
        process = subprocess.Popen(["dbus-run-session", "--", str(args.psi.resolve()), "--profile=default"],
                                   env=dict(env, PSI_UI_OMEMO_ROLE="shared"),
                                   stdout=output, stderr=subprocess.STDOUT, start_new_session=True)
        processes.append(process)
        if process.wait(timeout=135) or "UI-PROBE SHARED ROOM PASS" not in log.read_text():
            raise RuntimeError("Two-account OMEMO room failed")
    print("OMEMO_SHARED_ROOM_PASS", flush=True)
    if args.profile == "legacy":
        # The separate account cleanup regression verifies both sets of PEP nodes.
        return
    (home / account_file).write_bytes(login)
    log = args.output / "cleanup-restart.log"
    with log.open("w") as output:
        process = subprocess.Popen(["dbus-run-session", "--", str(args.psi.resolve()), "--profile=default"],
                                   env=dict(env, PSI_UI_OMEMO_ROLE="cleanup-restart"),
                                   stdout=output, stderr=subprocess.STDOUT, start_new_session=True)
        processes.append(process)
        if process.wait(timeout=135) or "UI-PROBE OMEMO ACCOUNT PASS" not in log.read_text():
            raise RuntimeError("Account OMEMO settings did not survive restart")
    nodes = ["urn:xmpp:omemo:2:devices", "urn:xmpp:omemo:2:bundles", legacy + ".devicelist"]
    nodes.extend(legacy + ".bundles:" + device for device in ids)
    for node in nodes:
        clients[0].send(f"<iq type='get' id='after'><pubsub xmlns='http://jabber.org/protocol/pubsub'>"
                        f"<items node='{node}'/></pubsub></iq>")
        try:
            clients[0].iq("after")
        except RuntimeError as error:
            if "item-not-found" in str(error):
                continue
            raise
        raise RuntimeError(f"Unexpected OMEMO node after restart: {node}")
    if not all(devices_ready(clients[1], profile) for profile in ("legacy", "omemo2")):
        raise RuntimeError("Cleanup affected the second account")
    print("OMEMO_ACCOUNT_CLEANUP_PASS", flush=True)


def run(args, base):
    logs = args.output
    logs.mkdir(parents=True, exist_ok=True)
    barriers = base / "barriers"
    barriers.mkdir()
    roles = {"alice": "user01", "bob": "user02"}
    if args.self_chat:
        roles["bob"] = roles["alice"]
    processes = []
    clients = []
    keyrings = {}
    ox = args.profile == "openpgp-ox"
    pgp = ox or args.profile == "openpgp"
    require_key_filter = pgp and os.environ.get("PSI_UI_REQUIRE_OPENPGP_FILTER") == "1"
    otr = args.profile == "otr"
    history = not pgp and not otr and (args.history or args.session_only)
    session_only = history and args.session_only
    jingle = args.no_upload or args.over_limit or args.muc_jingle
    files = args.files or jingle
    file_inputs = {}
    renamed_inputs = {}
    if files:
        inputs = base / "file-inputs"
        inputs.mkdir()
        for role in roles:
            file_inputs[role] = inputs / f"omemo-test-{role}.png"
            file_inputs[role].write_bytes(test_png(role))
            if args.profile == "omemo2" and not jingle:
                renamed_inputs[role] = inputs / f"omemo-test-{role}-renamed.png"
                renamed_inputs[role].write_bytes(file_inputs[role].read_bytes())
    try:
        if (pgp or otr) and not args.plugin:
            raise RuntimeError(f"{args.profile} requires the real plugin library")
        if pgp:
            if not args.plugin:
                raise RuntimeError("OpenPGP requires the real plugin library")
            keys = {}
            for role, user in roles.items():
                keyrings[role] = base / role / ".gnupg"
                keys[role] = generate_key(keyrings[role], f"{role} <{user}@localhost>")
                if ox:
                    gpg(keyrings[role], "--pinentry-mode", "loopback", "--passphrase", "",
                        "--allow-freeform-uid", "--quick-add-uid", keys[role][0], f"xmpp:{user}@localhost")
                    keys[role] = (keys[role][0], gpg(keyrings[role], "--armor", "--export", keys[role][0]).stdout)
            for role, other in (("alice", "bob"), ("bob", "alice")):
                gpg(keyrings[role], "--import", data=keys[other][1])
            keyrings["import"] = base / "import-key"
            import_id, import_key = generate_key(keyrings["import"], "Import probe <import@localhost>")
            if require_key_filter:
                keyrings["mixed"] = base / "mixed-key"
                mixed_id, mixed_key = generate_key(keyrings["mixed"], "Mixed import probe <mixed@localhost>")
        for user in dict.fromkeys(roles.values()):
            clients.append(fixture(args.port, user))
        if args.muc_jingle or args.solo_muc:
            prepare_file_room(clients, args.solo_muc)
        if args.over_limit:
            verify_upload_limit(clients[0], file_inputs)
        if not all(roster_empty(client) for client in clients):
            raise RuntimeError("Expected two strangers with empty rosters")
        for role, user in roles.items():
            home = base / role
            profile(home, args.port, "default", user, "ci-pass-" + user[-2:])
            if args.self_chat:
                path = home / "profiles/default/accounts.xml"
                path.write_text(path.read_text().replace("psi-runtime", "psi-" + role))
            if args.shared_muc:
                # The standard fixture gives both independent profiles the same ID.
                ns = "{http://psi-im.org/options}"
                path = home / "profiles/default/accounts.xml"
                tree = ET.parse(path)
                account = tree.getroot().find(ns + "accounts/" + ns + "a0")
                account.find(ns + "name").text = role
                # Exercise the real account XML reader, including explicit plaintext.
                methods = ET.SubElement(account, ns + "encryption-methods")
                for i, (jid, method) in enumerate((("migration@localhost", "absent-plugin"),
                                                    ("plain@localhost", ""))):
                    entry = ET.SubElement(methods, ns + f"m{i}")
                    ET.SubElement(entry, ns + "key", type="QString").text = jid
                    ET.SubElement(entry, ns + "method", type="QString").text = method
                for key, jid in (("pgp-enabled-chats", "plain@localhost"),
                                 ("muc-bookmarks", "local@rooms.localhost/Nick/One"),
                                 ("muc-bookmarks-ignore", "ignored@rooms.localhost"),
                                 ("muc-history-rooms", "archived@rooms.localhost")):
                    group = ET.SubElement(account, ns + key, type="QStringList")
                    ET.SubElement(group, ns + "item").text = jid
                if role == "bob":
                    account.find(ns + "id").text = "mam-bob"
                ET.register_namespace("", "http://psi-im.org/options")
                tree.write(path, encoding="utf-8")
                # Keep the initial autologin settings independent of shutdown.
                (base / (role + ".xml")).write_bytes(path.read_bytes())
            (home / "psirc").write_text("[General]\nlast_profile=default\nauto_open=true\nlast_lang=en\n")
            # Alice overrides the opposite account policy for Bob. Bob inherits.
            if history and role == "alice":
                path = home / "profiles/default" / ("contacts-" + b"mam-runtime".hex() + ".sqlite")
                with sqlite3.connect(path) as db:
                    db.execute("CREATE TABLE prefs(owner TEXT,name TEXT,jid TEXT,life INTEGER,expires INTEGER,"
                               "data BLOB,PRIMARY KEY(owner,name,jid)) WITHOUT ROWID")
                    # QDataStream Qt_5_15 QVariant(bool), persistent scope.
                    value = struct.pack(">IB?", 1, 0, not session_only)
                    db.execute("INSERT INTO prefs VALUES('', 'chat.store-history', 'user02@localhost', 2, 0, ?)",
                               (value,))
            if history and (session_only == (role == "bob")):
                account_path = home / "profiles/default/accounts.xml"
                account_xml = account_path.read_text()
                assert '<log type="bool">true</log>' in account_xml
                account_path.write_text(account_xml.replace('<log type="bool">true</log>',
                                                           '<log type="bool">false</log>'))
            path = home / "profiles/default/options.xml"
            xml = ET.fromstring(path.read_text())
            ns = "{http://psi-im.org/options}"
            options = xml.find(ns + "options")
            if files or args.forward:
                chat_options = ET.SubElement(options.find(ns + "ui"), ns + "chat")
                ET.SubElement(chat_options, ns + "show-previews", type="bool").text = "true"
                limit = 0 if args.forward and args.profile == "omemo2" else 1024 * 1024
                ET.SubElement(chat_options, ns + "auto-download-size", type="int").text = str(limit)
            if args.muc_jingle:
                if role == "alice":
                    tabs = options.find(ns + "ui/" + ns + "tabs")
                    tabs.find(ns + "use-tabs").text = "true"
                    ET.SubElement(tabs, ns + "grouping", type="QString").text = "M"
                muc = options.find(ns + "ui/" + ns + "muc")
                ET.SubElement(muc, ns + "roster-width", type="int").text = "0"
                ET.SubElement(muc, ns + "hide-when-closing", type="bool").text = "false"
                ET.SubElement(muc, ns + "show-previews", type="bool").text = "true"
                ET.SubElement(muc, ns + "auto-download-size", type="qlonglong").text = str(1024 * 1024)
            subscriptions = ET.SubElement(options, ns + "subscriptions")
            ET.SubElement(subscriptions, ns + "automatically-allow-authorization", type="bool").text = "true"
            ET.register_namespace("", "http://psi-im.org/options")
            if pgp or otr:
                plugins = home / "plugins"
                plugins.mkdir()
                (plugins / args.plugin.name).symlink_to(args.plugin.resolve(strict=True))
                autoload = ET.SubElement(ET.SubElement(xml, ns + "plugins"), ns + "auto-load")
                ET.SubElement(autoload, ns + ("otr" if otr else "openpgp"), type="bool").text = "true"
            if pgp:
                pgp_options = ET.SubElement(options, ns + "pgp")
                ET.SubElement(pgp_options, ns + "auto-assign", type="bool").text = "true"
                account_path = home / "profiles/default/accounts.xml"
                accounts = ET.fromstring(account_path.read_text())
                account = accounts.find(ns + "accounts/" + ns + "a0")
                ET.SubElement(account, ns + "pgp-secret-key-id", type="QString").text = keys[role][0]
                account_path.write_text(ET.tostring(accounts, encoding="unicode"))
            path.write_text(ET.tostring(xml, encoding="unicode"))
            env = dict(os.environ, HOME=str(home), PSIDATADIR=str(home),
                       XDG_CONFIG_HOME=str(home / "xdg/config"), XDG_DATA_HOME=str(home / "xdg/data"),
                       XDG_CACHE_HOME=str(home / "xdg/cache"), QT_QPA_PLATFORM="offscreen",
                       QT_STYLE_OVERRIDE="serverless-ui-probe", QT_PLUGIN_PATH=str(args.probe.resolve()),
                       LANG="C.UTF-8", PSI_UI_OMEMO_ROLE=role,
                       PSI_UI_OMEMO_PROFILE=args.profile, PSI_UI_OMEMO_BARRIERS=str(barriers),
                       QT_LOGGING_RULES="psi.omemo.trust.debug=true")
            if args.forward:
                env["PSI_UI_FORWARD"] = "1"
                if args.forward_large:
                    env["PSI_UI_FORWARD_SAVE"] = str(base / "chosen-copy.bin")
            if args.self_chat:
                env["PSI_UI_SELF_CHAT"] = "1"
                if role == "bob":
                    # Serialize initial publication to avoid racing two empty PEP lists.
                    wait_for(lambda: devices_ready(clients[0], args.profile), "first device", processes)
            if args.shared_muc and role == "alice":
                shared_env = env.copy()
            if history:
                env["PSI_UI_OMEMO_HISTORY"] = "1"
            if jingle:
                env["QT_LOGGING_RULES"] += ";psi.media.source.info=true"
            if files:
                env["PSI_UI_OMEMO_FILE"] = str(file_inputs[role])
            if args.muc_jingle:
                env["PSI_UI_HIDDEN_MUC_ROSTER"] = "1"
            if args.muc_jingle and role == "alice":
                env["PSI_UI_CLIPBOARD_PNG"] = str(base / "clipboard.png")
                if Path("/dev/shm").is_dir() and os.access("/dev/shm", os.W_OK):
                    env["TMPDIR"] = "/dev/shm"
            if renamed_inputs:
                env["PSI_UI_OMEMO_RENAMED_FILE"] = str(renamed_inputs[role])
            if otr:
                env["QT_LOGGING_RULES"] += ";psi.rtt.delivery.debug=true"
            if pgp:
                env.update({key: gpg_env(keyrings[role])[key]
                            for key in ("HOME", "GNUPGHOME", "XDG_RUNTIME_DIR")})
                env["QT_LOGGING_RULES"] += ";psi.openpgp.provider.debug=true;psi.rtt.delivery.debug=true"
                # Sign using exactly the environment inherited by the plugin,
                # not just a separately invoked gpg --homedir command.
                probe = subprocess.run(
                    ["dbus-run-session", "--", "gpg", "--no-tty", "--armor",
                     "--always-trust", "--detach-sign", "--default-key", "0x" + keys[role][0]],
                    input=b"OpenPGP signing preflight", env=env, capture_output=True, timeout=30)
                if probe.returncode or b"-----BEGIN PGP SIGNATURE-----" not in probe.stdout:
                    raise RuntimeError(f"{role}: GnuPG signing preflight failed: {probe.stderr.decode(errors='replace')}")
                print(f"OPENPGP_UI_SIGNING_PREFLIGHT={role}", flush=True)
                # Independent temp files as well as independent keyrings.
                temp = home / "tmp"
                temp.mkdir()
                env["TMPDIR"] = str(temp)
            command = [str(args.psi.resolve()), "--profile=default"]
            if files:
                # Capture a native backtrace instead of losing the process
                # exit cause behind a generic wait_for failure.
                command = ["gdb", "--batch", "--return-child-result",
                           "-ex", "set pagination off",
                           "-ex", "set debuginfod enabled off",
                           "-ex", "set disable-randomization off",
                           "-ex", "run", "-ex", "thread apply all bt",
                           "--args", *command]
                env["QT_LOGGING_RULES"] += ";psi.media.*.debug=true"
            with (logs / (role + ".log")).open("w") as output:
                process = subprocess.Popen(["dbus-run-session", "--", *command],
                                           env=env, stdout=output, stderr=subprocess.STDOUT,
                                           start_new_session=True)
                processes.append(process)
                print(f"PSI_UI_PROCESS role={role} pid={process.pid}", flush=True)

        def marker(text):
            return all(text in (logs / (role + ".log")).read_text() for role in roles)

        if args.self_chat:
            wait_for(lambda: devices_ready(clients[0], args.profile, 2), "two own devices", processes)
            clients.pop().close()
            (barriers / "chat").touch()
            wait_for(lambda: marker("SELF CHAT READY"), "two self chats", processes)
            (barriers / "plain").touch()
            wait_for(lambda: marker("SELF CHAT PLAIN"), "plaintext on both resources", processes)
            (barriers / "encrypt").touch()
            wait_for(lambda: marker("SELF CHAT ENCRYPTED"), "decrypted text on both resources", processes)
            expected = {"self-chat-plain": False, "omemo-ui-self-chat": True}

            def committed(role):
                path = base / role / "profiles/default/history/history.db"
                with sqlite3.connect(f"file:{path.resolve()}?mode=ro", uri=True) as db:
                    rows = db.execute(
                        "SELECT e.m_text,e.direction,e.extra_data,e.message_flags FROM events e JOIN contacts c ON c.id=e.contact_id "
                        "WHERE c.jid='user01@localhost' AND e.m_text IN (?,?)", tuple(expected)).fetchall()
                if len(rows) != len({r[0] for r in rows}):
                    raise RuntimeError(f"{role}: duplicate self-chat history")
                for body, direction, extras, flags in rows:
                    if role == "bob" and not (flags & 2):  # MessageState::Delivered
                        return False
                    if direction != EDB_OUTGOING or bool(json.loads(extras or "{}").get("psi:encrypted")) != expected[body]:
                        raise RuntimeError(f"{role}: incorrect direction or encryption for {body}")
                return len(rows) == 2

            wait_for(lambda: all(committed(role) for role in roles), "outgoing self-chat rows", processes)
            (barriers / "verify").touch()
            wait_for(lambda: marker("SELF CHAT VERIFIED"), "stable single UI copies", processes)
            for role in roles:
                if not committed(role):
                    raise RuntimeError("Self-chat history changed")
            print("SELF_CHAT_PASS=" + args.profile, flush=True)
            return

        if pgp or otr:
            for client, (role, user) in zip(clients, roles.items()):
                presence = signed_presence_ready(client, user, require_signature=pgp)
                if pgp:
                    signature = presence.find("{jabber:x:signed}x").text.strip()
                    status = presence.findtext("status", presence.findtext("{jabber:client}status", ""))
                    with tempfile.TemporaryDirectory() as tmp:
                        signed = Path(tmp) / "status.asc"
                        signed.write_text("-----BEGIN PGP SIGNATURE-----\n\n" + signature
                                          + "\n-----END PGP SIGNATURE-----\n")
                        verified = gpg(keyrings[role], "--status-fd", "1", "--verify", str(signed), "-",
                                       data=status.encode(), check=False)
                    if (verified.returncode or not any(
                            line.startswith("[GNUPG:] VALIDSIG ") and line.split()[2].endswith(keys[role][0])
                            for line in verified.stdout.decode().splitlines())):
                        raise RuntimeError(f"{role}: invalid signature for actual presence status")
            print("OPENPGP_UI_SIGNED_PRESENCE_READY" if pgp else "OTR_UI_PRESENCE_READY", flush=True)
        else:
            wait_for(lambda: all(devices_ready(client, args.profile) for client in clients),
                     "real PEP device lists", processes, 60)
        (barriers / "add").touch()
        wait_for(lambda: marker("UI-PROBE OMEMO ADD READY"), "both Add Contact dialogs", processes)
        (barriers / "submit").touch()
        wait_for(lambda: marker("UI-PROBE OMEMO ADDED"), "both add actions", processes)
        wait_for(lambda: roster_subscription(clients[0], "user02@localhost") == "both"
                 and roster_subscription(clients[1], "user01@localhost") == "both",
                 "mutual presence authorization", processes)
        if pgp:
            # Neither client has this third public key. The real plugin must
            # import it from an incoming chat stanza into each isolated keyring.
            for role in roles:
                if gpg(keyrings[role], "--list-keys", import_id, check=False).returncode == 0:
                    raise RuntimeError(f"{role}: unexpected preexisting import probe key")
            from xml.sax.saxutils import escape
            for client, user in zip(clients, ("user02", "user01")):
                client.send(f"<message to='{user}@localhost/psi-runtime' type='chat'>"
                            f"<body>{escape(import_key.decode())}</body></message>")
            wait_for(lambda: all(gpg(keyrings[role], "--list-keys", import_id, check=False).returncode == 0
                                 for role in roles), "OpenPGP plugin automatic public key import", processes)
            if require_key_filter:
                mixed_prefix = "Please keep this key description."
                mixed_body = mixed_prefix + "\n" + mixed_key.decode()
                for client, user in zip(clients, ("user02", "user01")):
                    client.send(f"<message to='{user}@localhost/psi-runtime' type='chat'>"
                                f"<body>{escape(mixed_body)}</body></message>")
                wait_for(lambda: all(gpg(keyrings[role], "--list-keys", mixed_id, check=False).returncode == 0
                                     for role in roles), "mixed message public key import", processes)

                def preserved_key_message(role):
                    database = base / role / "profiles/default/history/history.db"
                    try:
                        with sqlite3.connect(f"file:{database.resolve()}?mode=ro", uri=True, timeout=.25) as db:
                            rows = db.execute(
                                "SELECT m_text FROM events WHERE direction=? "
                                "AND m_text LIKE '%-----BEGIN PGP PUBLIC KEY BLOCK-----%'",
                                (EDB_INCOMING,)).fetchall()
                    except sqlite3.OperationalError:
                        return False
                    if not any(row[0].startswith(mixed_prefix) for row in rows):
                        return False
                    if len(rows) != 1:
                        raise RuntimeError(f"{role}: expected only the mixed key message in history")
                    return True

                for role in roles:
                    wait_for(lambda: preserved_key_message(role), f"{role} preserved key description", processes)
                print("OPENPGP_UI_KEY_FILTER_PASS", flush=True)
            print("OPENPGP_UI_IMPORT_PASS", flush=True)
        for client in clients:
            client.close()
        clients.clear()
        missing_forwards = []

        def check_forward(phase):
            wait_for(lambda: marker("FORWARD READY " + phase), phase + " chats ready for forwarding", processes)
            (barriers / ("forward-" + phase)).touch()
            wait_for(lambda: "FORWARD SUBMITTED " + phase in (logs / "bob.log").read_text(),
                     phase + " sender chose the recipient", processes, 15)
            # Record both outcomes before failing so broken plaintext forwarding
            # does not mask a separate failure in the encrypted path.
            deadline = time.monotonic() + 8
            while not marker("FORWARD VERIFIED " + phase):
                if time.monotonic() >= deadline:
                    missing_forwards.append(phase)
                    break
                time.sleep(0.1)
            print(f"FORWARD_RESULT profile={args.profile} phase={phase} both_verified={phase not in missing_forwards}",
                  flush=True)
            (barriers / ("forward-" + phase + "-done")).touch()

        (barriers / "chat").touch()
        if args.forward:
            check_forward("plain")
            wait_for(lambda: marker("FORWARD READY file"), "plaintext file forwarding", processes)
            # Introduce the third contact only after the original two-party test.
            for user in ("user01", "user02", "user03"):
                clients.append(fixture(args.port, user))
            alice, bob, carol = clients
            if not roster_empty(carol):
                raise RuntimeError("Expected a fresh third account")
            bob.send("<presence to='user03@localhost' type='subscribe'/>")
            carol.until(b"subscribe")
            carol.send("<presence to='user02@localhost' type='subscribed'/>")
            wait_for(lambda: roster_subscription(bob, "user03@localhost") == "to",
                     "Bob can select Carol", processes)
            if args.forward_large:
                source = base / "forward.bin"
                with source.open("wb") as output:
                    output.write(b"original")
                    output.seek(128 * 1024 * 1024)
                    output.write(b"!")
                carol.socket.settimeout(480)
            else:
                data = test_png("alice")
                source = base / "forward.png"
                source.write_bytes(data)
            original, digest = send_file_source(alice, source)
            if not args.forward_large and args.profile == "legacy":
                wait_for(lambda: cached_image(base, "bob", data), "Bob received original bytes", processes)
            (barriers / "forward-file").touch()
            wait_for(lambda: "FORWARD FILE CONFIRMED" in (logs / "bob.log").read_text(),
                     "Bob confirmed the upload to Carol", processes)
            raw, target, received = receive_file_copy(carol)
            if (upload_path(original) == upload_path(target) or upload_path(original).encode() in raw
                    or raw.count(b"forward-caption") != 1 or received != digest):
                raise RuntimeError("Forwarded file did not have an independent URL, single caption and matching bytes")
            if args.forward_large:
                with (base / "chosen-copy.bin").open("rb") as saved:
                    if stream_digest(saved) != digest or b"chosen-copy.bin" in raw:
                        raise RuntimeError("External save changed bytes or leaked the local filename")
                if any(base.glob(".psi-forward-*")):
                    raise RuntimeError("External forwarding left a partial copy")
                print("FORWARD_LARGE_PASS", flush=True)
            for client in clients:
                client.close()
            clients.clear()
            print("FORWARD_FILE_THREE_ACCOUNTS_PASS", flush=True)
            (barriers / "forward-file-done").touch()
        wait_for(lambda: marker("UI-PROBE OMEMO CHAT READY"), "both new chats", processes)
        (barriers / "send").touch()
        if otr:
            wait_for(lambda: marker("UI-PROBE OTR RTT SESSION READY"), "both established OTR sessions", processes)
            (barriers / "rtt").touch()
            wait_for(lambda: marker("UI-PROBE OTR RTT DRAFT RECEIVED BEFORE SEND"),
                     "both authenticated OTR drafts before Send", processes)
            (barriers / "edit-rtt").touch()
            wait_for(lambda: marker("UI-PROBE OTR RTT EDIT RECEIVED BEFORE SEND"),
                     "both authenticated OTR edits before Send", processes)
            (barriers / "commit-rtt").touch()
        if ox:
            wait_for(lambda: marker("UI-PROBE OX RTT DRAFT RECEIVED BEFORE SEND"),
                     "both authenticated drafts before Send", processes, 45)
            (barriers / "commit-rtt").touch()
        wait_for(lambda: marker("UI-PROBE OMEMO ROUNDTRIP"), "trust approval and encrypted replies", processes, 75)
        if args.forward:
            check_forward("encrypted")
        for role in roles:
            log = (logs / (role + ".log")).read_text()
            if pgp:
                if not ox and "UI-PROBE RTT BODY-ONLY PAUSED" not in log:
                    raise RuntimeError("OpenPGP live-text pause was not tested")
                if "UI-PROBE OPENPGP SIGNED PRESENCE" not in log:
                    raise RuntimeError(f"{role}: signed presence did not assign the peer key")
                content = "full content" if ox else "body"
                if f"encrypted {content} through provider" not in log or f"decrypted {content} through provider" not in log:
                    raise RuntimeError(f"{role}: native OpenPGP provider path was not exercised")
            elif otr:
                if "UI-PROBE OTR RTT FINAL REPLACED DRAFT" not in log:
                    raise RuntimeError(f"{role}: OTR final did not replace the remote draft")
            elif log.count("UI-PROBE OMEMO TRUST") != 1:
                raise RuntimeError(f"{role}: expected exactly one explicit identity approval")
        if ox:
            # Send valid OpenPGP signatures under the wrong key, and an old
            # correctly signed draft. Both must be rejected by the receiver.
            gpg(keyrings["import"], "--import", data=keys["bob"][1])
            probe = fixture(args.port, roles["alice"])
            clients.append(probe)
            for home, signer, stamp, reason in (
                (keyrings["import"], import_id, datetime.now(timezone.utc).isoformat(),
                 "The signing key does not match the assigned OpenPGP key and XMPP user ID"),
                (keyrings["alice"], keys["alice"][0], "2000-01-01T00:00:00Z",
                 "Invalid OpenPGP signcrypt payload or recipient"),
            ):
                payload = (f'<signcrypt xmlns="urn:xmpp:openpgp:0"><to jid="user02@localhost"/>'
                           f'<time stamp="{stamp}"/><payload>'
                           '<rtt xmlns="urn:xmpp:rtt:0" event="new" seq="42"><t>rejected draft</t></rtt>'
                           '</payload></signcrypt>').encode()
                cipher = gpg(home, "--no-armor", "--always-trust", "--local-user", signer,
                             "--sign", "--encrypt", "--recipient", keys["bob"][0], data=payload).stdout
                wire = base64.b64encode(cipher).decode("ascii")
                probe.send(f"<message to='user02@localhost/psi-runtime' type='chat'>"
                           f"<openpgp xmlns='urn:xmpp:openpgp:0'>{wire}</openpgp></message>")
                wait_for(lambda: reason in (logs / "bob.log").read_text(), reason, processes, 15)
            print("OPENPGP_OX_REJECTED_WRONG_SIGNER_AND_STALE_RTT", flush=True)
            # Replay the same signed payload with a different outer stanza ID,
            # then re-encrypt the same plaintext to produce a different ciphertext.
            # Both must be suppressed after successful signature/key validation.
            payload = (f'<signcrypt xmlns="urn:xmpp:openpgp:0"><to jid="user02@localhost"/>'
                       f'<time stamp="{datetime.now(timezone.utc).isoformat()}"/><payload>'
                       '<rtt xmlns="urn:xmpp:rtt:0" event="new" seq="57"><t>live replay probe</t></rtt>'
                       '</payload></signcrypt>').encode()
            def encrypt_probe(data):
                return base64.b64encode(gpg(
                    keyrings["alice"], "--no-armor", "--always-trust", "--local-user", keys["alice"][0],
                    "--sign", "--encrypt", "--recipient", keys["bob"][0], data=data).stdout).decode("ascii")

            def send_probe(wire, identifier, extra=""):
                probe.send(f"<message to='user02@localhost/psi-runtime' type='chat' id='{identifier}'>"
                           f"<openpgp xmlns='urn:xmpp:openpgp:0'>{wire}</openpgp>{extra}</message>")

            def count_marker(text):
                return (logs / "bob.log").read_text().count(text)

            decoded = "decrypted full content through provider"
            suppressed = "suppressed replayed or non-live OpenPGP RTT"
            before = count_marker(decoded)
            blocked = count_marker(suppressed)
            wire = encrypt_probe(payload)
            send_probe(wire, "fresh-rtt")
            wait_for(lambda: count_marker(decoded) > before, "first live signed RTT accepted", processes, 15)
            if count_marker(suppressed) != blocked:
                raise RuntimeError("First live signed RTT was suppressed")
            send_probe(wire, "replayed-rtt")
            wait_for(lambda: count_marker(suppressed) == blocked + 1, "same ciphertext replay suppressed", processes, 15)
            rewrapped = encrypt_probe(payload)
            if rewrapped == wire:
                raise RuntimeError("Expected distinct OpenPGP ciphertext")
            send_probe(rewrapped, "rewrapped-rtt")
            wait_for(lambda: count_marker(suppressed) == blocked + 2, "rewrapped signed payload suppressed", processes, 15)
            delayed = encrypt_probe(payload.replace(b'seq="57"', b'seq="58"'))
            send_probe(delayed, "delayed-rtt", "<delay xmlns='urn:xmpp:delay' stamp='2000-01-01T00:00:00Z'/>")
            wait_for(lambda: count_marker(suppressed) == blocked + 3, "delayed live RTT suppressed", processes, 15)
            print("OPENPGP_OX_RTT_REPLAY_PASS", flush=True)
        if history:
            (barriers / "history-start").touch()
            wait_for(lambda: marker("UI-PROBE OMEMO HISTORY TAIL"),
                     "320 real encrypted composer deliveries", processes, 120)

            if session_only:
                (barriers / "session-only").touch()
                wait_for(lambda: marker("UI-PROBE OMEMO HISTORY SESSION ONLY"),
                         "bounded encrypted session-only timeline", processes, 45)

        if history and not session_only:
            expected = {f"omemo-ui-history-{number:04d}" for number in range(1, 321)}
            anchors = {"alice": "omemo-ui-first-contact-bob",
                       "bob": "omemo-ui-first-contact-alice"}

            def committed_samples(role):
                database = base / role / "profiles/default/history/history.db"
                try:
                    with sqlite3.connect(f"file:{database.resolve()}?mode=ro", uri=True, timeout=.25) as db:
                        samples = db.execute(
                            "SELECT e.m_text,e.direction,e.extra_data FROM events e JOIN contacts c ON c.id=e.contact_id "
                            "WHERE c.jid=? AND e.m_text LIKE 'omemo-ui-history-%'",
                            (roles["bob" if role == "alice" else "alice"] + "@localhost",)).fetchall()
                        anchor = db.execute(
                            "SELECT r.stanza_id FROM events e JOIN message_revisions r ON r.event_id=e.id "
                            "JOIN contacts c ON c.id=e.contact_id WHERE c.jid=? AND e.m_text=?",
                            (roles["bob" if role == "alice" else "alice"] + "@localhost", anchors[role])).fetchall()
                except sqlite3.OperationalError:
                    return None
                if len(samples) > len(expected):
                    raise RuntimeError(f"{role}: duplicate persisted encrypted sample")
                if len(samples) != len(expected) or {row[0] for row in samples} != expected:
                    return None
                direction = EDB_OUTGOING if role == "alice" else EDB_INCOMING
                for body, stored_direction, extras in samples:
                    extra = json.loads(extras)
                    if stored_direction != direction or not extra.get("psi:encrypted"):
                        raise RuntimeError(f"{role}: sample {body} direction={stored_direction} "
                                           f"(expected {direction}), encrypted={extra.get('psi:encrypted')}, "
                                           f"protocol={extra.get('psi:encryption-protocol')}, "
                                           f"decoded={extra.get('psi:decoded')}")
                if len(anchor) != 1 or not anchor[0][0]:
                    return None
                return anchor[0][0]

            for role in roles:
                wait_for(lambda: committed_samples(role), f"{role} encrypted EDB commit", processes, 30)
            for role in roles:
                target = barriers / ("seek-" + role)
                temporary = target.with_suffix(".tmp")
                temporary.write_text(committed_samples(role))
                temporary.replace(target)
            wait_for(lambda: marker("UI-PROBE OMEMO HISTORY RESTORED"),
                     "both evicted decrypted messages restored through EDB", processes, 45)
            if not marker("UI-PROBE OMEMO HISTORY EVICTED"):
                raise RuntimeError("Missing eviction proof")
            print("OMEMO_UI_HISTORY_PASS", flush=True)

        if args.solo_muc:
            def alice_marker(label):
                return label in (logs / "alice.log").read_text()

            (barriers / "solo").touch()
            (barriers / "room-start").touch()
            wait_for(lambda: alice_marker("UI-PROBE OMEMO ROOM READY"), "Alice alone in room", processes)
            (barriers / "room-original").touch()
            wait_for(lambda: alice_marker("UI-PROBE OMEMO ROOM ORIGINAL"), "first occupant echo", processes)
            # Bob remains affiliated between visits. Check both encrypted history
            # entries from the server, including actual coverage of Bob's account.
            visitor = fixture(args.port, "user02")
            clients.append(visitor)
            room = "files@rooms.localhost/Visitor"
            for visit in range(2):
                visitor.send(f"<presence to='{room}'><x xmlns='http://jabber.org/protocol/muc'>"
                             "<history maxstanzas='1'/></x></presence>")
                visitor.until(b"110")
                packet = visitor.until(b"</message>")
                start = packet.rfind(b"<message ")
                if start < 0:
                    raise RuntimeError("Missing room history")
                message = ET.fromstring(packet[start:])
                keys = message.findall(".//{urn:xmpp:omemo:2}keys")
                if (message.get("from") != "files@rooms.localhost/Alice"
                        or not any(k.get("jid") == "user02@localhost" and len(k) for k in keys)):
                    raise RuntimeError("Missing encrypted history for absent member")
                if visit == 0:
                    first_id = message.get("id")
                    visitor.send(f"<presence to='{room}' type='unavailable'/>")
                    visitor.until(b"unavailable")
                    visitor.until(b"</presence>")
                    (barriers / "solo-last").touch()
                    wait_for(lambda: alice_marker("UI-PROBE SOLO LAST"), "last occupant echo", processes)
                elif message.get("id") == first_id:
                    raise RuntimeError("Replayed first room message instead of the last")
            print("OMEMO_SOLO_MUC_PASS first-and-last", flush=True)

        if args.muc_jingle:
            (barriers / "room-start").touch()
            wait_for(lambda: marker("UI-PROBE OMEMO ROOM READY"), "both encrypted room windows", processes)
            (barriers / "room-original").touch()
            wait_for(lambda: marker("UI-PROBE OMEMO ROOM ORIGINAL"), "original on both timelines", processes)
            (barriers / "room-edit").touch()
            wait_for(lambda: marker("UI-PROBE OMEMO ROOM CORRECTED"),
                     "one revised message on both timelines", processes)
            print("OMEMO_UI_MUC_CORRECTION_PASS", flush=True)
        if files:
            (barriers / "file-start").touch()
            wait_for(lambda: marker("UI-PROBE OMEMO FILE SENT"),
                     "encrypted file sharing dialogs completed", processes, 90)
            if not marker("UI-PROBE OMEMO FILE CANCELLED"):
                raise RuntimeError("File sharing cancellation was not exercised")

            if otr:
                wait_for(lambda: marker("UI-PROBE OTR FILE CAPTION RECEIVED"),
                         "both live OTR file captions", processes)

            def received_share(role, renamed=False):
                suffix = "-renamed" if renamed else ""
                other = "bob" if role == "alice" else "alice"
                database = base / role / "profiles/default/history/history.db"
                try:
                    with sqlite3.connect(f"file:{database.resolve()}?mode=ro", uri=True, timeout=.25) as db:
                        caption = db.execute("SELECT extra_data FROM events WHERE m_text=? AND direction=?",
                                             (f"omemo-ui-file-caption-{other}{suffix}", EDB_INCOMING)).fetchall()
                        cancelled = db.execute("SELECT count(*) FROM events WHERE m_text LIKE 'omemo-ui-file-%-cancelled'").fetchone()[0]
                        links = db.execute("SELECT m_text,extra_data FROM events WHERE direction=? "
                                           "AND m_text LIKE ? ORDER BY rowid", (EDB_INCOMING,
                                           "xmpp:%?jingle;id=psi-omemo-%" if jingle else "aesgcm://%")).fetchall()
                except sqlite3.OperationalError:
                    return None
                if otr:
                    # OTR messages carry no-permanent-store. Read only the redacted
                    # transport path from the receiver's downloader diagnostics.
                    if caption or links or cancelled:
                        raise RuntimeError(f"{role}: OTR attachment persisted in history")
                    log = (logs / (role + ".log")).read_text()
                    path = re.search(r'source selected .*QUrl\("aesgcm://localhost:55324(/file_share/[a-zA-Z0-9./_-]+)"\)', log)
                    return "https://localhost:55324" + path.group(1) if path else None
                expected = 2 if renamed else 1
                if cancelled or len(caption) > 1 or len(links) > expected:
                    raise RuntimeError(f"{role}: cancelled or duplicate encrypted file delivery")
                if not caption or len(links) < expected:
                    return None
                url, extras = links[-1]
                extra = json.loads(extras)
                if not json.loads(caption[0][0]).get("psi:encrypted") or not extra.get("psi:encrypted"):
                    raise RuntimeError(f"{role}: plaintext caption or attachment")
                parsed = urllib.parse.urlsplit(url)
                if jingle:
                    if parsed.scheme != "xmpp" or not parsed.query.startswith("jingle;id=psi-omemo-"):
                        raise RuntimeError(f"{role}: missing recipient-bound JinglePub source")
                    return url
                if parsed.scheme != "aesgcm" or parsed.hostname != "localhost" or len(parsed.fragment) != 88:
                    raise RuntimeError(f"{role}: invalid encrypted upload URL")
                if args.profile == "omemo2":
                    # Full-stanza encryption must preserve the actual SFS MIME
                    # rather than the HTTP upload's application/octet-stream.
                    sfs = extra.get("urn:xmpp:sfs:0", [])
                    selected = (renamed_inputs if renamed else file_inputs)[other]
                    names = [element.text for sharing in sfs for element in ET.fromstring(sharing).iter()
                             if element.tag.endswith("}name")]
                    if names != [selected.name]:
                        raise RuntimeError(f"{role}: expected {selected.name}, received {names}")
                    if not any(element.tag.endswith("}media-type") and element.text == "image/png"
                               for sharing in sfs for element in ET.fromstring(sharing).iter()):
                        raise RuntimeError(f"{role}: OMEMO 2 lost original image MIME")
                elif args.profile == "legacy" and not parsed.path.lower().endswith(".png"):
                    raise RuntimeError(f"{role}: legacy encrypted URL lost the image extension")
                return urllib.parse.urlunsplit(("https", parsed.netloc, parsed.path, parsed.query, ""))

            for role in roles:
                other = "bob" if role == "alice" else "alice"
                if not args.muc_jingle:
                    wait_for(lambda: received_share(role), f"{role} encrypted attachment delivery", processes, 30)
                clipboard = args.muc_jingle and other == "alice"
                plain = (base / "clipboard.png" if clipboard else file_inputs[other]).read_bytes()
                if not jingle:
                    # Inspect the bytes stored at the real XEP-0363 service,
                    # using only the transport URL, never the key fragment.
                    with urllib.request.urlopen(received_share(role), timeout=15) as response:
                        ciphertext = response.read()
                    if len(ciphertext) != len(plain) + 16 or plain in ciphertext:
                        raise RuntimeError(f"{role}: server did not store authenticated ciphertext")

                if clipboard:
                    wait_for(lambda: cached_image(base, other, plain), "sender's cached clipboard image", processes)
                wait_for(lambda: cached_image(base, role, plain), f"{role} authenticated download with exact PNG bytes", processes, 45)
            if jingle:
                wait_for(lambda: marker("Verified OMEMO JinglePub payload"),
                         "both clients verified encrypted Jingle file contents", processes, 30)
                scenario = "muc-jingle" if args.muc_jingle else "over-limit" if args.over_limit else "no-upload"
                print(f"OMEMO_UI_JINGLE_PASS profile={args.profile} scenario={scenario}", flush=True)
            if renamed_inputs:
                # Both originals have been published and cached before the second drop.
                (barriers / "file-rename").touch()
                wait_for(lambda: marker("UI-PROBE OMEMO RENAMED FILE SENT"),
                         "renamed copies sent through the file dialogs", processes, 90)
                for role in roles:
                    wait_for(lambda: received_share(role, renamed=True),
                             f"{role} renamed encrypted attachment in EDB", processes, 30)
            if args.muc_jingle:
                (barriers / "private-open").touch()
                wait_for(lambda: marker("UI-PROBE OMEMO PRIVATE READY"), "both occupant chats", processes)
                (barriers / "private-send").touch()
                wait_for(lambda: marker("UI-PROBE OMEMO PRIVATE RECEIVED"),
                         "both decrypted private messages in occupant chats", processes)
                # A third resource observes room presence before either GUI signs out.
                observer = fixture(args.port, "user01")
                clients.append(observer)
                observer.send("<presence to='files@rooms.localhost/Observer'>"
                              "<x xmlns='http://jabber.org/protocol/muc'><history maxstanzas='0'/></x></presence>")
                observer.until(b"110")
                (barriers / "room-close").touch()
                wait_for(lambda: marker("UI-PROBE MUC CLOSED"), "MUC tab and standalone window closed", processes)
                pending = {"Alice", "Bob"}
                deadline = time.monotonic() + 15
                while pending and time.monotonic() < deadline:
                    packet = observer.until(b"</presence>")
                    start = packet.rfind(b"<presence ")
                    if start < 0:
                        continue
                    presence = ET.fromstring(packet[start:])
                    if presence.get("type") == "unavailable":
                        for nick in tuple(pending):
                            if presence.get("from") == "files@rooms.localhost/" + nick:
                                pending.remove(nick)
                if pending or any(process.poll() is not None for process in processes):
                    raise RuntimeError(f"Missing exit presence before shutdown: {pending}")
                print("MUC_CLOSE_UNAVAILABLE_PASS tab=Alice window=Bob", flush=True)
            print(f"ENCRYPTED_UI_FILE_PASS profile={args.profile}", flush=True)

        (barriers / "finish").touch()
        for process in processes:
            if process.wait(timeout=15):
                raise RuntimeError("Psi exited unsuccessfully")
        if missing_forwards:
            raise RuntimeError(f"Missing forwarded messages: {missing_forwards}")
        if not marker("UI-PROBE PASS: first-contact OMEMO"):
            raise RuntimeError("Missing GUI pass marker")
        if otr or ox:
            # The GUI probe actually toggled RTT. Check the application's own
            # profile after shutdown, independently of the controller fixture.
            for role, peer in (("alice", "user02@localhost"), ("bob", "user01@localhost")):
                database, = (base / role).rglob("contacts-*.sqlite")
                with sqlite3.connect(f"file:{database.resolve()}?mode=ro", uri=True) as db:
                    rows = db.execute("SELECT jid FROM prefs WHERE owner='' AND name='rtt.sharing'").fetchall()
                    if rows != [(peer,)]:
                        raise RuntimeError(f"{role}: missing or cross-contact RTT preference: {rows}")
            print(f"RTT_ROSTER_PERSISTENCE_PASS profile={args.profile}", flush=True)
        if args.shared_muc:
            expected = {("encryption.method", "migration@localhost"), ("encryption.method", "plain@localhost"),
                        ("legacy.pgp", "plain@localhost"), ("muc.store-history", "archived@rooms.localhost"),
                        ("muc.autojoin", "local@rooms.localhost"), ("muc.autojoin", "ignored@rooms.localhost"),
                        ("import.bookmarks-v1", "-"), ("import.accounts-v1", "-")}
            for role in roles:
                database, = (base / role).rglob("contacts-*.sqlite")
                with sqlite3.connect(f"file:{database.resolve()}?mode=ro", uri=True) as db:
                    missing = expected - set(db.execute("SELECT name,jid FROM prefs WHERE owner=''"))
                    if missing:
                        raise RuntimeError(f"{role}: incomplete contact settings migration: {missing}")
            print("CONTACT_SETTINGS_MIGRATION_PASS", flush=True)
            shared_room(args, base, clients, processes, shared_env)
        if session_only:
            # Verify the actual DB after shutdown's final write barrier, not
            # only the in-process residency counters.
            for role in roles:
                database = base / role / "profiles/default/history/history.db"
                if not database.exists():
                    continue
                with sqlite3.connect(f"file:{database.resolve()}?mode=ro", uri=True) as db:
                    exists = db.execute("SELECT 1 FROM sqlite_master WHERE type='table' AND name='events'").fetchone()
                    if exists:
                        count = db.execute("SELECT count(*) FROM events WHERE m_text LIKE 'omemo-ui-%'").fetchone()[0]
                        if count:
                            raise RuntimeError(f"{role}: session-only encrypted messages reached EDB")
            print("OMEMO_UI_SESSION_ONLY_PASS", flush=True)
        print(f"{'OPENPGP' if pgp else 'OTR' if otr else 'OMEMO'}_UI_PASS={args.profile}", flush=True)
    finally:
        print("PSI_UI_EXIT_STATUS_BEFORE_CLEANUP=" + repr([(p.pid, p.poll()) for p in processes]), flush=True)
        for process in processes:
            stop(process)
        for client in clients:
            client.close()
        for keyring in keyrings.values():
            subprocess.run(["gpgconf", "--homedir", str(keyring), "--kill", "all"],
                           env=gpg_env(keyring), check=False, timeout=10)
        for log in logs.glob("*.log"):
            print(f"--- {log} ---\n{log.read_text()}", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("psi", "probe", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--port", type=int, default=55323)
    parser.add_argument("--profile", choices=("legacy", "omemo2", "openpgp", "openpgp-ox", "otr"), required=True)
    parser.add_argument("--plugin", type=Path, help="Real plugin library for OpenPGP or OTR")
    parser.add_argument("--self-chat", action="store_true")
    parser.add_argument("--forward-large", action="store_true",
                        help="Run --forward with a 128 MiB + 1 byte file and a separate save destination")
    parser.add_argument("--forward", action="store_true", help="Forward messages in a plain and then an OMEMO chat")
    parser.add_argument("--history", action="store_true",
                        help="Assert committed encrypted history eviction and restoration (OMEMO profiles)")
    parser.add_argument("--session-only", action="store_true",
                        help="Test bounded encrypted history with account logging disabled")
    parser.add_argument("--over-limit", action="store_true",
                        help="Verify JinglePub when files exceed the advertised HTTP upload limit")
    parser.add_argument("--shared-muc", action="store_true",
                        help="Verify both encrypted room echoes with two accounts in one process")
    parser.add_argument("--solo-muc", action="store_true",
                        help="Send as the first and last occupant of a members-only OMEMO room")
    parser.add_argument("--muc-jingle", action="store_true",
                        help="Share files and exchange private messages in an OMEMO 2 room without HTTP Upload")
    parser.add_argument("--no-upload", action="store_true",
                        help="Verify encrypted JinglePub transfers without HTTP Upload")
    parser.add_argument("--files", action="store_true",
                        help="Test encrypted HTTP upload/download on a TLS-enabled Prosody fixture")
    args = parser.parse_args()
    args.forward |= args.forward_large
    with tempfile.TemporaryDirectory(prefix="psi-omemo-ui-") as temporary:
        run(args, Path(temporary))


if __name__ == "__main__":
    main()
