#!/usr/bin/env python3
"""Run a real PsiAccount against a disposable loopback Prosody 13 server."""
import argparse
from contextlib import contextmanager
import json
import os
from pathlib import Path
import re
import socket
import subprocess
import sys
import tempfile
import time
import uuid
import xml.etree.ElementTree as ET

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "mam-live"))
from muc_runtime import profile

CASES = ("automatic", "explicit", "revoked", "disabled", "custom", "legacy", "reconnect")


@contextmanager
def running(command, log, **kwargs):
    with log.open("wb") as output:
        process = subprocess.Popen(command, stdout=output, stderr=subprocess.STDOUT, **kwargs)
        try:
            yield process
        finally:
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()


def prepare(root, mode, port):
    account = str(uuid.uuid4())
    (root / "data").mkdir()
    (root / "certs").mkdir()
    cert = root / "certs/localhost.crt"
    key = root / "localhost.key"
    subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes",
                    "-days", "1", "-subj", "/CN=localhost", "-addext", "subjectAltName=DNS:localhost",
                    "-keyout", key, "-out", cert], check=True, stderr=subprocess.PIPE)
    profile(root, port, "recovery")
    path = root / "profiles/recovery/accounts.xml"
    ns = "{http://psi-im.org/options}"
    ET.register_namespace("", ns[1:-1])
    tree = ET.parse(path)
    options = tree.find(f"{ns}accounts/{ns}a0")
    options.find(ns + "id").text = "{" + account + "}"
    options.find(ns + "ssl").text = "yes"
    options.find(ns + "automatic-resource").text = str(mode != "explicit").lower()
    options.find(ns + "reconn").text = str(mode == "reconnect").lower()
    ET.SubElement(options, ns + "enable-sm", type="bool").text = str(mode != "disabled").lower()
    if mode == "custom":
        auth = ET.SubElement(options, ns + "custom-auth")
        ET.SubElement(auth, ns + "use", type="bool").text = "true"
        ET.SubElement(auth, ns + "authid", type="QString").text = "user01"
    tree.write(path)
    extensions = '' if mode == "legacy" else '"sasl2", "sasl2_sm", "sasl2_fast",'
    config = root / "prosody.cfg.lua"
    config.write_text(f'''
data_path = {json.dumps(str(root / "data"))}
pidfile = {json.dumps(str(root / "server.pid"))}
plugin_paths = {{ {json.dumps(str(HERE))} }}
interfaces = {{ "127.0.0.1" }}
c2s_ports = {{ {port} }}
c2s_require_encryption = true
authentication = "internal_hashed"
modules_enabled = {{ "roster", "saslauth", "tls", "disco", "smacks",
                     {extensions} "account_recovery" }}
modules_disabled = {{ "s2s" }}
log = {{ info = "*console" }}
VirtualHost "localhost"
account_id = "{account}"
recovery_case = "{mode}"
ssl = {{ key = {json.dumps(str(key))}, certificate = {json.dumps(str(cert))} }}
''')
    subprocess.run(["prosodyctl", "--config", config, "register", "user01", "localhost", "ci-pass-01"],
                   check=True, timeout=15)
    return config


def expected(mode):
    events = []
    if mode not in ("explicit", "legacy"):
        events.append("bind2")
    if mode in ("automatic", "explicit", "revoked", "reconnect"):
        events.append("request-token")
    events += ["sasl1" if mode == "legacy" else "regular", "roster", "presence"]
    if mode == "disabled":
        return events + ["live-reply", "done"]
    if mode == "reconnect":
        return events + ["suspended"] + events + ["live-reply", "done"]
    events += ["probe", "suspended"]
    if mode == "legacy":
        events += ["sasl1", "standalone-resume"]
    else:
        events += ["resume", "regular" if mode == "custom" else "fast"]
    if mode == "revoked":
        events += ["rejected", "resume", "request-token", "regular"]
    return events + ["resumed", "queued-reply", "live-reply", "done"]


@contextmanager
def start_server(root, mode):
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        port = sock.getsockname()[1]
    config = prepare(root, mode, port)
    log = root / "server.log"
    with running(["prosody", "-F", "--config", config], log) as server:
        deadline = time.monotonic() + 10
        while True:
            try:
                socket.create_connection(("127.0.0.1", port), timeout=1).close()
                break
            except OSError:
                if server.poll() is not None or time.monotonic() > deadline:
                    raise RuntimeError("Prosody failed to start")
                time.sleep(.1)
        yield server, log


def run(psi, root, mode):
    with start_server(root, mode) as (server, log):
        env = dict(os.environ, PSIDATADIR=str(root), QT_QPA_PLATFORM="offscreen", HOME=str(root))
        with running([psi, "--profile=recovery"], root / "psi.log", env=env) as client:
            deadline = time.monotonic() + 55
            while time.monotonic() < deadline:
                events = re.findall(r"ACCOUNT_TEST ([\w-]+)", log.read_text(errors="replace"))
                if server.poll() is not None or client.poll() is not None:
                    raise RuntimeError(f"Premature exit, observed {events}")
                if events and events[-1] == "done":
                    if events != expected(mode):
                        raise AssertionError(f"Expected {expected(mode)}, observed {events}")
                    print(mode, *events, flush=True)
                    return
                time.sleep(.1)
            raise TimeoutError(f"Expected {expected(mode)}, observed {events}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--psi", type=Path, required=True)
    parser.add_argument("--case", choices=CASES)
    args = parser.parse_args()
    for mode in ([args.case] if args.case else CASES):
        with tempfile.TemporaryDirectory(prefix="psi-recovery-") as directory:
            root = Path(directory)
            try:
                run(args.psi.resolve(), root, mode)
            except Exception:
                for log in root.glob("*.log"):
                    print(log.name, log.read_text(errors="replace")[-2500:], file=sys.stderr)
                raise


if __name__ == "__main__":
    main()
