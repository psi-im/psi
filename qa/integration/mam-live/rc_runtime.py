#!/usr/bin/env python3
"""Measure real Psi memory and recover silently lost membership on Prosody."""
import argparse
import csv
import os
from pathlib import Path
import re
import statistics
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
    parser.add_argument("--mode", choices=("recovery", "forced-removal", "memory", "session-only"), required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=False)
    room = f"rc-{time.time_ns()}@conference.localhost"
    sender = FixtureClient(args.port, "user02", "ci-pass-02", "rc-owner")
    bookmarks = FixtureClient(args.port, resource="rc-bookmarks")
    process = None
    log = args.output / "psi.log"
    command_id = 0
    try:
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
        if args.mode == "memory":
            # MUC local history is opt-in, even when account logging is on.
            accounts = args.output / "profile" / "profiles" / "rc" / "accounts.xml"
            accounts.write_text(accounts.read_text().replace("</a0>",
                f'<muc-history-rooms type="QStringList"><item>{room}</item></muc-history-rooms></a0>'))
        options = args.output / "profile" / "profiles" / "rc" / "options.xml"
        options.write_text(options.read_text().replace("<muc><hide-on-autojoin",
                           '<muc><hide-when-closing type="bool">false</hide-when-closing><hide-on-autojoin'))
        control = args.output / "control"
        control.write_text("idle")
        env = dict(os.environ, RC_RUNTIME_CONTROL=str(control.resolve()), PSIDATADIR=str((args.output / "profile").resolve()),
                   QT_QPA_PLATFORM="offscreen", QT_LOGGING_RULES="psi.history.debug=true",
                   RC_RUNTIME_ROOM=room if args.mode == "forced-removal" else "",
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
                    time.sleep(.15)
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
                        payload = f"RC sample {number} " + ("sample payload " * 70)
                        sender.send(f"<message to={quoteattr(room)} type='groupchat' id='rc-{number}'>"
                                    f"<body>{payload}</body></message>")
                    sender.until(f"RC sample {end} ".encode())

            def rendered(number):
                reports = re.findall(r"RC_MUC_PROBE last=(\d+) widgets=(\d+)", text())
                return bool(reports and int(reports[-1][0]) >= number)

            wait(membership, "initial real server membership")
            wait(lambda: "archiveReady= true" in text(), "native room ready")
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

            # Observe memory after delivery, not just after the sender's echo.
            # PSS and private memory distinguish shared Qt libraries from
            # the growth of the client heap. No arbitrary pass/fail threshold
            # until the maintainer has reviewed the measured baseline.
            def memory():
                values = {}
                for line in Path(f"/proc/{process.pid}/smaps_rollup").read_text().splitlines():
                    match = re.match(r"^(Rss|Pss|Private_Clean|Private_Dirty):\s+(\d+) kB", line)
                    if match:
                        values[match[1]] = int(match[2])
                return values["Rss"], values["Pss"], values["Private_Clean"] + values["Private_Dirty"]

            def model_stats(stage):
                command = f"stats:{stage}"
                control.write_text(command)
                pattern = re.compile(r"RC_MODEL_STATS " + re.escape(command) + r" ((?:\w+=\d+ ?)+)")
                wait(lambda: pattern.search(text()), f"model stats {stage}")
                values = pattern.search(text()).group(1).strip()
                print(f"RC_MODEL_STATS {stage} {values}", flush=True)
                return {key: int(value) for key, value in (field.split("=") for field in values.split())}

            with (args.output / "memory.csv").open("w", newline="") as file:
                writer = csv.writer(file)
                writer.writerow(["messages_sent", "rss_kib", "pss_kib", "private_kib", "materialized_widgets"])
                previous = 20
                for target in (20, 250, 1000, 2500, 10000):
                    if target > previous:
                        send_batch(previous + 1, target)
                        wait(lambda: rendered(target), f"rendered message {target}", timeout=180)
                    samples = []
                    for _ in range(3):
                        time.sleep(.5)
                        samples.append(memory())
                    rss, pss, private = map(int, map(statistics.median, zip(*samples)))
                    model_stats(f"loaded-{target}")
                    reports = re.findall(r"RC_MUC_PROBE last=(\d+) widgets=(\d+)", text())
                    widgets = int(reports[-1][1])
                    writer.writerow([target, rss, pss, private, widgets])
                    file.flush()
                    print(f"RC_HISTORY_MEMORY messages={target} rss_kib={rss} pss_kib={pss} "
                          f"private_kib={private} widgets={widgets}", flush=True)
                    previous = target

            # Wait for the bounded worker append queue and trim pass, rather
            # than counting messages whose transaction has not committed yet.
            for attempt in range(30):
                stats = model_stats(f"retention-settled-{attempt}")
                bound = 100 + stats["materialized"] + 20
                if stats["resident_messages"] <= bound:
                    break
                time.sleep(1)
            else:
                raise AssertionError(f"resident payload limit not reached: {stats}")
            if args.mode == "session-only":
                assert stats["rows"] <= bound + 10, stats
                database = args.output / "profile" / "profiles" / "rc" / "history" / "history.db"
                with sqlite3.connect(database) as db:
                    stored = db.execute("SELECT count(*) FROM events e JOIN contacts c ON c.id=e.contact_id "
                                        "WHERE c.jid=?", (room,)).fetchone()[0]
                assert stored == 0, f"session-only room stored {stored} events"
                print("RC_HISTORY_SESSION_ONLY=success messages=10000 stored=0", flush=True)
                return
            assert stats["rows"] >= 10000 and stats["committed_messages"] >= 10000, stats
            control.write_text("seek:1")
            wait(lambda: "RC_MUC_SEEK_OK sample=1" in text(), "restore evicted first live message from EDB")
            print("RC_HISTORY_RETENTION=success messages=10000 restored=1", flush=True)
            # Restore tail before clear/refill, using normal scrollbar navigation
            # on subsequent new deliveries. Same process, repeated clear/refill.
            # Keep increasing
            # IDs so old render reports cannot satisfy subsequent waits.
            def lifecycle_sample(stage, cycle, count):
                samples = []
                for _ in range(5):
                    time.sleep(.5)
                    samples.append(memory())
                rss, pss, private = map(int, map(statistics.median, zip(*samples)))
                if stage != "destroyed":
                    model_stats(f"{stage}-{cycle}")
                print(f"RC_HISTORY_LIFECYCLE stage={stage} cycle={cycle} messages={count} "
                      f"rss_kib={rss} pss_kib={pss} private_kib={private}", flush=True)
                return (stage, cycle, count, rss, pss, private)

            with (args.output / "lifecycle.csv").open("w", newline="") as file:
                writer = csv.writer(file)
                writer.writerow(["stage", "cycle", "messages", "rss_kib", "pss_kib", "private_kib"])
                writer.writerow(lifecycle_sample("loaded", 0, 10000))
                for cycle in range(1, 4):
                    command = f"clear:{cycle}"
                    control.write_text(command)
                    wait(lambda: f"RC_MUC_CLEARED {command}" in text(), "clear completed")
                    writer.writerow(lifecycle_sample("cleared", cycle, 0))
                    file.flush()
                    target = previous + 2500
                    send_batch(previous + 1, target)
                    wait(lambda: rendered(target), f"rendered refill {target}", timeout=180)
                    writer.writerow(lifecycle_sample("refilled", cycle, 2500))
                    file.flush()
                    previous = target
                # Close with a populated history, not an empty model.
                control.write_text("close")
                wait(lambda: "RC_MUC_DESTROYED" in text(), "room object destroyed")
                wait(lambda: not membership(), "server confirmed room departure")
                writer.writerow(lifecycle_sample("destroyed", 3, 0))
                file.flush()
            print("RC_HISTORY_MEASUREMENT=success", flush=True)
    finally:
        if process is not None:
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
        bookmarks.close()
        sender.close()


if __name__ == "__main__":
    main()
