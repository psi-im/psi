#!/usr/bin/env python3
"""Measure real Psi memory and recover silently lost membership on Prosody."""
import argparse
import csv
import json
import os
from pathlib import Path
import re
import sqlite3
import subprocess
import time
import xml.etree.ElementTree as ET
from xml.sax.saxutils import quoteattr

from muc_runtime import FixtureClient, profile

NS = "urn:psi:test:muc-loss:0"
READER = "user01@localhost/psi-runtime"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--psi", type=Path, required=True)
    parser.add_argument("--probe", type=Path, required=True)
    parser.add_argument("--port", type=int, default=55324)
    parser.add_argument("--mode", choices=("alerts", "private-plaintext", "invite-rejoin", "recovery", "forced-removal", "memory", "session-only"), required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--messages", type=int, default=10000)
    parser.add_argument("--refill", type=int, default=2500)
    parser.add_argument("--spacing-ms", type=float, default=0)
    parser.add_argument("--direct", action="store_true", help="Use a one-to-one chat instead of a MUC")
    args = parser.parse_args()
    if args.direct and args.mode not in ("memory", "session-only"):
        parser.error("--direct requires a history measurement mode")
    if args.messages < 250 or args.refill < 250 or args.spacing_ms < 0:
        parser.error("use at least 250 messages and nonnegative pacing")
    args.output.mkdir(parents=True, exist_ok=False)
    room = f"rc-{time.time_ns()}@conference.localhost"
    peer = "user02@localhost" if args.direct else room
    # Direct fixtures share the server account with other modes. Distinguish
    # new deliveries from any prior MAM results during dialog startup.
    tag = f"{time.time_ns()}" if args.direct else ""
    id_prefix = f"rc-{tag}-" if tag else "rc-"
    persisted = args.mode in ("memory", "invite-rejoin")
    sender = FixtureClient(args.port, "user02", "ci-pass-02", "rc-owner")
    bookmarks = None
    process = None
    log = args.output / "psi.log"
    command_id = 0
    try:
        if not args.direct:
            bookmarks = FixtureClient(args.port, resource="rc-bookmarks")
            sender.send(f"<presence to={quoteattr(room + '/Owner')}><x xmlns='http://jabber.org/protocol/muc'/></presence>")
            sender.until(b"110")
            sender.send(f"<iq to={quoteattr(room)} type='set' id='config'><query xmlns='http://jabber.org/protocol/muc#owner'>"
                        "<x xmlns='jabber:x:data' type='submit'/></query></iq>")
            sender.iq("config")
            bookmarks.send("<iq type='set' id='bookmarks'><query xmlns='jabber:iq:private'>"
                           f"<storage xmlns='storage:bookmarks'><conference jid={quoteattr(room)} autojoin='true' name='RC'>"
                           "<nick>Reader</nick></conference></storage></query></iq>")
            bookmarks.iq("bookmarks")
        profile(args.output / "profile", args.port, "rc")
        accounts = args.output / "profile" / "profiles" / "rc" / "accounts.xml"
        if persisted and not args.direct:
            # MUC local history is opt-in, even when account logging is on.
            accounts.write_text(accounts.read_text().replace("</a0>",
                f'<muc-history-rooms type="QStringList"><item>{room}</item></muc-history-rooms></a0>'))
        if args.direct and not persisted:
            accounts.write_text(accounts.read_text().replace('<log type="bool">true</log>',
                                                              '<log type="bool">false</log>'))
        options = args.output / "profile" / "profiles" / "rc" / "options.xml"
        config = options.read_text().replace("<muc><hide-on-autojoin",
                           '<muc><hide-when-closing type="bool">false</hide-when-closing><hide-on-autojoin')
        if args.direct:
            config = config.replace('<auto-join type="bool">true</auto-join>', '<auto-join type="bool">false</auto-join>')
        options.write_text(config)
        control = args.output / "control"
        control.write_text("idle")
        env = dict(os.environ, RC_RUNTIME_CONTROL=str(control.resolve()), PSIDATADIR=str((args.output / "profile").resolve()),
                   QT_QPA_PLATFORM="offscreen", QT_LOGGING_RULES="psi.history.debug=true",
                   RC_RUNTIME_ROOM=room,
                   RC_RUNTIME_DIRECT=peer if args.direct else "", RC_RUNTIME_TAG=tag,
                   QT_PLUGIN_PATH=str(args.probe.resolve()) + os.pathsep + os.environ.get("QT_PLUGIN_PATH", ""),
                   QT_QPA_GENERIC_PLUGINS="mam-history-probe", MAM_RUNTIME_PROBE_MODE="rc-runtime",
                   PSI_RC_MUC_PING_INTERVAL_MS="3000" if args.mode == "recovery" else "0")
        with log.open("w") as output:
            process = subprocess.Popen([str(args.psi.resolve()), "--profile=rc"], env=env,
                                       stdout=output, stderr=subprocess.STDOUT)

            def wait(check, description, timeout=60):
                deadline = time.monotonic() + timeout
                while time.monotonic() < deadline and process.poll() is None:
                    if check():
                        return
                    time.sleep(.025 if timeout <= 5 else .15)
                raise RuntimeError(f"timeout: {description}; exit={process.poll()}; see {log}")

            def text():
                return log.read_text(errors="replace")

            def membership(action="check"):
                nonlocal command_id
                command_id += 1
                ident = f"rc-control-{command_id}"
                sender.send(f"<iq to={quoteattr(room)} type='set' id='{ident}'>"
                            f"<control xmlns='{NS}' action='{action}' jid={quoteattr(READER)}/></iq>")
                result = ET.fromstring(sender.iq(ident))
                state = result.find(f"{{{NS}}}state")
                assert state is not None, result
                return state.get("joined") == "true"

            def send_batch(first, last):
                # Unique 1 KiB bodies. Drain room echoes in bounded groups
                # so the fixture cannot accumulate an unbounded socket buffer.
                for start in range(first, last + 1, 25):
                    end = min(last, start + 24)
                    for number in range(start, end + 1):
                        payload = f"RC sample {number} " + (f"{tag} " if tag else "") + ("sample payload " * 70)
                        recipient, kind = (READER, "chat") if args.direct else (room, "groupchat")
                        sender.send(f"<message to={quoteattr(recipient)} type='{kind}' id='{id_prefix}{number}'>"
                                    f"<body>{payload}</body></message>")
                        if args.spacing_ms:
                            time.sleep(args.spacing_ms / 1000)
                    if args.direct:
                        ident = f"rc-sent-{end}"
                        sender.send(f"<iq to='localhost' type='get' id='{ident}'><ping xmlns='urn:xmpp:ping'/></iq>")
                        sender.iq(ident)
                    else:
                        sender.until(f"RC sample {end} ".encode())

            def send_from_composer(number):
                payload = f"RC sample {number} {tag} from the direct composer"
                control.write_text(f"send:{payload}")
                sender.until(payload.encode())
                wait(lambda: rendered(number), "direct outgoing echo rendered")

            def rendered(number):
                reports = re.findall(r"RC_MUC_PROBE last=(\d+) widgets=(\d+)", text())
                return bool(reports and int(reports[-1][0]) >= number)

            if args.direct:
                def direct_online():
                    nonlocal command_id
                    command_id += 1
                    ident = f"rc-reader-{command_id}"
                    sender.send(f"<iq to={quoteattr(READER)} type='get' id='{ident}'>"
                                "<ping xmlns='urn:xmpp:ping'/></iq>")
                    try:
                        sender.iq(ident)
                    except RuntimeError:
                        return False
                    return True

                wait(direct_online, "account answers XMPP ping")
                control.write_text("join:direct")
                wait(lambda: "timeline-created" in text(), "direct chat opened")
            else:
                wait(membership, "initial real server membership")
                wait(lambda: "archiveReady= true" in text(), "native room ready")
            if args.mode == "alerts":
                for action in ("clear", "open"):
                    control.write_text(f"background:{action}")
                    wait(lambda: f"RC_MUC_BACKGROUND {action}" in text(), "room in background")
                    sender.send(f"<message to={quoteattr(room)} type='groupchat' id='highlight-{action}'>"
                                f"<body>Reader: highlight for {action}</body></message>")
                    sender.until(f"highlight for {action}".encode())
                    control.write_text(f"alert:{action}")
                    wait(lambda: f"RC_MUC_ALERT_HANDLED {action}" in text(), f"room notification {action}")
                print("RC_MUC_ALERTS=success", flush=True)
                return
            if args.mode == "private-plaintext":
                # Keep the room open and address its owner by occupant JID.
                control.write_text("join:private")
                wait(lambda: text().count("timeline-created") >= 2, "private chat opened")
                payload = "Plaintext from the room private composer"
                control.write_text(f"send:{payload}")
                received = sender.until(payload.encode()) + sender.until(b"</message>")
                message = ET.fromstring(received[received.rindex(b"<message"):])
                assert message.get("type") == "chat", received
                assert message.get("from") == room + "/Reader", received
                assert any(child.tag.rsplit("}", 1)[-1] == "body" and child.text == payload
                           for child in message), received
                control.write_text("check-private-notices")
                wait(lambda: "RC_MUC_PRIVATE_NOTICES=success" in text(), "private encryption notice routing")
                print("RC_MUC_PRIVATE_PLAINTEXT=success", flush=True)
                return
            send_batch(1, 20)
            wait(lambda: rendered(20), "initial room message delivery")
            if args.mode == "recovery":
                assert not membership("forget"), "server did not forget Psi occupant"
                wait(membership, "automatic rejoin after silent membership loss")
                wait(lambda: text().count("room-joined") >= 2, "client completed the new room join")
                send_batch(21, 21)
                wait(lambda: rendered(21), "message delivered after rejoin")
                print("RC_MUC_RECOVERY=success", flush=True)
                return

            if args.mode == "forced-removal":
                # Use the normal Prosody MUC admin role change (XEP-0045
                # status 307), not a fabricated client-side presence.
                for cycle in (1, 2):
                    ident = f"rc-kick-{cycle}"
                    sender.send(f"<iq to={quoteattr(room)} type='set' id='{ident}'>"
                                "<query xmlns='http://jabber.org/protocol/muc#admin'>"
                                "<item nick='Reader' role='none'><reason>RC forced removal</reason>"
                                "</item></query></iq>")
                    sender.iq(ident)
                    wait(lambda: not membership(), "server removed occupant")
                    wait(lambda: f"RC_MUC_KICKED count={cycle}" in text(),
                         "client disabled composer and displayed kick")
                    if cycle == 2:
                        control.write_text("close")
                        wait(lambda: "RC_MUC_DESTROYED" in text(), "kicked room object destroyed")
                    command = f"join:{cycle}"
                    control.write_text(command)
                    wait(lambda: f"RC_MUC_JOIN_REQUEST {command}" in text(), "normal Join dialog accepted")
                    wait(membership, "manual rejoin without reconnecting account")
                    wait(lambda: text().count("room-joined") >= cycle + 1, "client completed rejoin")
                    wait(lambda: f"RC_MUC_COMPOSER_READY {command}" in text(), "composer re-enabled")
                    send_batch(20 + cycle, 20 + cycle)
                    wait(lambda: rendered(20 + cycle), "live message after manual rejoin")
                print("RC_MUC_FORCED_REMOVAL=success existing-and-reopened", flush=True)
                return

            database = args.output / "profile" / "profiles" / "rc" / "history" / "history.db"

            if args.mode == "invite-rejoin":
                guest = FixtureClient(args.port, "user03", "ci-pass-03", "guest")
                try:
                    control.write_text("invite:user03@localhost")
                    invitation = guest.until(b"<invite") + guest.until(b"</message>")
                    assert room.encode() in invitation and b"muc#user" in invitation, invitation
                finally:
                    guest.close()

                # A later persisted room message is a barrier for the outgoing write.
                send_batch(21, 21)
                wait(lambda: rendered(21), "room message after invitation")

                def committed():
                    with sqlite3.connect(database) as db:
                        return db.execute("SELECT 1 FROM events WHERE m_text LIKE 'RC sample 21 %'").fetchone()

                wait(committed, "message committed after invitation")
                control.write_text("close:invite")
                wait(lambda: "RC_MUC_DESTROYED" in text(), "original room dialog destroyed")
                wait(lambda: not membership(), "server confirmed room departure")
                with sqlite3.connect(database) as db:
                    contact, date, stamp = db.execute(
                        "SELECT c.id,e.date,e.history_date_ms FROM contacts c JOIN events e ON e.contact_id=c.id "
                        "WHERE c.jid=? AND e.m_text LIKE 'RC sample 21 %'", (room,)).fetchone()
                    outgoing = db.execute("SELECT id,type FROM events WHERE contact_id=? AND direction=1",
                                          (contact,)).fetchall()
                    assert not outgoing, f"invitation stored in room history: {outgoing}"

                    # Simulate an older profile. Only the valid local control can
                    # prove that the reopened timeline actually read this page.
                    for kind, direction, source, target, body in (
                            (0, 1, READER, room, None),
                            (9, 2, room + "/Owner", READER, "Local history control")):
                        extra = json.dumps({"psi:message": {"version": 1, "from": source, "to": target}})
                        db.execute("INSERT INTO events(contact_id,date,history_date_ms,type,direction,m_text,extra_data) "
                                   "VALUES(?,?,?,?,?,?,?)", (contact, date, stamp, kind, direction, body, extra))

                control.write_text("join:invite")
                wait(membership, "server confirmed room rejoin")
                wait(lambda: text().count("room-joined") >= 2, "new dialog joined the room")
                control.write_text("check-invite-history")
                wait(lambda: "RC_MUC_INVITE_HISTORY_OK" in text(), "local message without phantom author")
                send_batch(22, 22)
                wait(lambda: rendered(22), "live message after invitation and rejoin")
                print("RC_MUC_INVITE_REJOIN=success", flush=True)
                return

            def stored(distinct=False):
                with sqlite3.connect(f"file:{database.resolve()}?mode=ro", uri=True, timeout=.25) as db:
                    condition = " AND e.m_text LIKE ?" if persisted else ""
                    body = f"RC sample % {tag} %" if tag else "RC sample %"
                    params = (peer, body) if persisted else (peer,)
                    count = "count(DISTINCT e.m_text)" if distinct else "count(*)"
                    return db.execute(f"SELECT {count} FROM events e JOIN contacts c ON c.id=e.contact_id "
                                      f"WHERE c.jid=?{condition}", params).fetchone()[0]

            def memory():
                values = {}
                for line in Path(f"/proc/{process.pid}/smaps_rollup").read_text().splitlines():
                    match = re.match(r"^(Rss|Pss|Private_Clean|Private_Dirty):\s+(\d+) kB", line)
                    if match:
                        values[match[1]] = int(match[2])
                return {"rss_kib": values["Rss"], "pss_kib": values["Pss"],
                        "private_kib": values["Private_Clean"] + values["Private_Dirty"]}

            sample_id = 0

            def snapshot(stage):
                nonlocal sample_id
                sample_id += 1
                command = f"stats:{stage}-{sample_id}"
                control.write_text(command)
                pattern = re.compile(r"RC_MODEL_STATS " + re.escape(command) + r" ([^\n]+)")
                wait(lambda: pattern.search(text()), f"snapshot {stage}", timeout=5)
                fields = re.findall(r"(\w+)=(\d+)", pattern.search(text())[1])
                return {key: int(value) for key, value in fields}

            def capture(stage, count, stats, elapsed_ms=0, delivery_ms=0):
                row = {"stage": stage, "messages_sent": count, "drain_ms": elapsed_ms,
                       "delivery_ms": delivery_ms, "stored_messages": stored(), **stats, **memory()}
                print("RC_HISTORY_SNAPSHOT " + " ".join(f"{key}={value}" for key, value in row.items()), flush=True)
                rows.append(row)
                return row

            retired_fields = ("rows", "pending_writes", "edb_handles", "live_history_commits", "live_message_events")

            def drain(stage, count, delivery_ms=0, join_replay=False, delivered=None, require_retired=False):
                started = last_progress = time.monotonic()
                last_delivered = -1
                stats = snapshot(stage)
                if delivered is None:
                    capture(f"{stage}-delivered", count, stats, delivery_ms=delivery_ms)
                queue_fields = ("append_gui_queued", "append_worker_queued", "append_worker_active",
                                "append_transaction_size", "append_gui_completions", "pending_writes",
                                "pending_reads", "pending_other_writes", "requests_queued")
                while True:
                    assert stats["append_failed"] == 0, stats
                    # EDB completion is delivered before QObject::deleteLater()
                    # destroys the handle and releases its acknowledgement.
                    # In teardown scenarios wait for both, not just SQL drain.
                    # A leaked object still fails the bounded polling deadline.
                    if stats["append_submitted"] == stats["append_delivered"] \
                            and not any(stats[key] for key in queue_fields) \
                            and (not require_retired or not any(stats[key] for key in retired_fields)):
                        elapsed = round((time.monotonic() - started) * 1000)
                        row = capture(f"{stage}-settled", count, stats, elapsed, delivery_ms)
                        if join_replay:
                            # A room without stanza IDs can redeliver its
                            # last four messages as ordinary delayed stanzas.
                            assert stored(distinct=True) == count, row
                            assert count <= row["stored_messages"] <= count + 4, row
                        else:
                            assert row["stored_messages"] == (count if persisted else 0), row
                        return row
                    now = time.monotonic()
                    if stats["append_delivered"] != last_delivered:
                        last_delivered = stats["append_delivered"]
                        last_progress = now
                    assert now - last_progress < 8 and now - started < 30, (
                        f"append queue or teardown failed to settle (require_retired={require_retired}): {stats}")
                    stats = snapshot(stage)

            def bounded(stats, expected):
                # The probe has a small viewport and no active selection/search.
                bound = 100 + stats["materialized"] + stats.get("payload_pins", 0)
                assert stats["resident_messages"] <= bound, stats
                if persisted:
                    assert stats["committed_messages"] >= expected, stats
                else:
                    # Informational room rows are not message payloads.
                    assert stats["resident_messages"] == stats["session_only_messages"], stats
                    assert stats["rows"] <= bound + 4, stats

            def retired(stats, timeline=1):
                assert stats["timeline"] == timeline, stats
                for field in retired_fields:
                    assert stats[field] == 0, stats

            rows = []
            previous = 20
            try:
                checkpoints = {20, 250, 1000, 2500, 5000, 7500, 10000, args.messages}
                checkpoints.update(range(15000, args.messages, 5000))
                for target in sorted(n for n in checkpoints if n <= args.messages):
                    start = time.monotonic()
                    if target > previous:
                        send_batch(previous + 1, target)
                        wait(lambda: rendered(target), f"rendered message {target}", timeout=180)
                    stats = drain(f"loaded-{target}", target, round((time.monotonic() - start) * 1000))
                    bounded(stats, target)
                    previous = target
                if not persisted:
                    if args.direct:
                        previous += 1
                        send_from_composer(previous)
                        bounded(drain("sent-session-only", previous), previous)
                    print(f"RC_HISTORY_SESSION_ONLY=success messages={previous} stored=0", flush=True)
                    return
                control.write_text("seek:1")
                wait(lambda: "RC_MUC_SEEK_OK sample=1" in text(), "restore evicted first live message from EDB")
                print(f"RC_HISTORY_RETENTION=success messages={previous} restored=1", flush=True)

                for cycle in range(1, 4):
                    command = f"clear:{cycle}"
                    control.write_text(command)
                    wait(lambda: f"RC_MUC_CLEARED {command}" in text(), "clear completed")
                    retired(drain(f"cleared-{cycle}", previous, require_retired=True))
                    target = previous + args.refill
                    start = time.monotonic()
                    send_batch(previous + 1, target)
                    wait(lambda: rendered(target), f"rendered refill {target}", timeout=180)
                    bounded(drain(f"refill-{cycle}", target, round((time.monotonic() - start) * 1000)), args.refill)
                    previous = target

                def retire_during_write(command, marker):
                    nonlocal previous
                    # Hold the actual SQLite writer slot just long enough to
                    # put one real delivery in the asynchronous append path.
                    # Keep this below the worker's existing busy timeout.
                    with sqlite3.connect(database, timeout=.5) as lock:
                        lock.execute("BEGIN IMMEDIATE")
                        before = snapshot("before-active-write")["append_submitted"]
                        previous += 1
                        send_batch(previous, previous)
                        wait(lambda: rendered(previous), "message while writer slot is held", timeout=1)
                        active = snapshot("active-write")
                        assert active["append_submitted"] == before + 1, active
                        assert active["append_delivered"] < active["append_submitted"], active
                        control.write_text(command)
                        wait(lambda: marker in text(), command, timeout=1)
                        delivered = capture(f"{command}-delivered", previous, snapshot(command))
                        assert delivered["append_delivered"] < delivered["append_submitted"], delivered
                    return drain(command, previous, delivered=delivered, require_retired=True)

                active_clear = retire_during_write("clear:active", "RC_MUC_CLEARED clear:active")
                retired(active_clear)
                active_close = retire_during_write("close:active", "RC_MUC_DESTROYED")
                retired(active_close, timeline=0)
                if not args.direct:
                    wait(lambda: not membership(), "server confirmed room departure")
                control.write_text("join:history")
                if args.direct:
                    wait(lambda: text().count("timeline-created") >= 2, "direct chat reopened")
                else:
                    wait(membership, "room reopened after active writes drained")
                previous += 1
                send_batch(previous, previous)
                wait(lambda: rendered(previous), "delivery after reopening history")
                drain("reopened", previous, join_replay=not args.direct)
                if args.direct:
                    previous += 1
                    send_from_composer(previous)
                    drain("sent-persisted", previous)
                    with sqlite3.connect(f"file:{database.resolve()}?mode=ro", uri=True) as db:
                        direction = db.execute("SELECT direction FROM events WHERE m_text=?", (
                            f"RC sample {previous} {tag} from the direct composer",)).fetchall()
                    assert direction == [(1,)], direction
                print("RC_HISTORY_MEASUREMENT=success", flush=True)
            finally:
                if rows:
                    with (args.output / "lifecycle.csv").open("w", newline="") as file:
                        fields = list(dict.fromkeys(key for row in rows for key in row))
                        writer = csv.DictWriter(file, fieldnames=fields)
                        writer.writeheader()
                        writer.writerows(rows)
    finally:
        if process is not None:
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
        if bookmarks:
            bookmarks.close()
        sender.close()


if __name__ == "__main__":
    main()
