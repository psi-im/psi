#!/usr/bin/env python3
"""Adapted from MatterLeast: real HTTPS, RSA manifest, SHA-256 ZIP and switch.
All private keys are disposable; no release URL or real installation is used.
"""
import argparse
import hashlib
import http.server
import io
import json
import os
from pathlib import Path
import shutil
import ssl
import subprocess
import tempfile
import threading
import time
import zipfile

OLD, NEW = "2.0", "2.1"


def run(*args):
    result = subprocess.run(list(map(str, args)), capture_output=True, text=True,
                            errors="replace", timeout=100)
    print(result.stdout, result.stderr, flush=True)
    result.check_returncode()


def openssl_path():
    path = shutil.which("openssl")
    if path:
        return path
    path = Path(os.environ.get("ProgramFiles", r"C:\Program Files")) / "Git/usr/bin/openssl.exe"
    if not path.is_file():
        raise RuntimeError("OpenSSL CLI is required for disposable HTTPS/RSA test keys")
    return str(path)


def fixture_zip(launcher, updater, stub):
    buffer = io.BytesIO()
    base = f"Psi/versions/{NEW}/Psi/bin/"
    with zipfile.ZipFile(buffer, "w", zipfile.ZIP_DEFLATED) as z:
        z.write(launcher, "Psi/PsiLauncher.exe")
        z.write(stub, base + "psi.exe")
        z.write(updater, base + "PsiUpdater.exe")
        z.writestr(base + "Qt6Core.dll", os.urandom(8192))
    return buffer.getvalue()


CASES = (
    ("valid", "apply", 1),
    ("notify-only", "skip", 0),
    ("tampered", "signature", 0),
    ("bad-signature", "signature", 0),
    ("missing-signature", "metadata", 0),
    ("bad-zip", "sha", 1),
    ("wrong-channel", "manifest", 0),
    ("same-version", "no-update", 0),
)


def make_payloads(root, port, key, raw_zip, openssl):
    payloads = {}
    for scenario, _, _ in CASES:
        version = OLD if scenario == "same-version" else NEW
        manifest = {
            "schema": 1, "platform": "windows-x64",
            "channel": "preview" if scenario == "wrong-channel" else "stable",
            "version": version, "releaseTag": version, "minimumLauncherProtocol": 1,
            "package": {
                "format": "portable-zip",
                "url": f"https://127.0.0.1:{port}/{scenario}/package.zip",
                "sha256": hashlib.sha256(raw_zip).hexdigest(), "size": len(raw_zip),
            },
        }
        raw = json.dumps(manifest, separators=(",", ":")).encode()
        path = root / f"{scenario}.json"
        sig_file = root / f"{scenario}.sig"
        path.write_bytes(raw)
        run(openssl, "dgst", "-sha256", "-sign", key, "-out", sig_file, path)
        sig = sig_file.read_bytes()
        if scenario == "tampered":
            raw = raw.replace(b'"version":"2.1"', b'"version":"2.2"')
        elif scenario == "bad-signature":
            sig = bytes([sig[0] ^ 1]) + sig[1:]
        payloads[f"/{scenario}/windows-x64.json"] = raw
        if scenario != "missing-signature":
            payloads[f"/{scenario}/windows-x64.json.sig"] = sig
        payloads[f"/{scenario}/package.zip"] = (
            raw_zip if scenario != "bad-zip" else raw_zip[:-1] + bytes([raw_zip[-1] ^ 1]))
    return payloads


def wait_for(predicate, description, timeout=40):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        try:
            if predicate():
                return
        except (FileNotFoundError, PermissionError):
            pass
        time.sleep(.15)
    raise AssertionError(f"Timed out: {description}")


def saved_link(install, launcher):
    link = install / "Saved Psi.lnk"
    # Use actual Windows ShellLink, not a simulated config entry. File paths
    # are passed through the process environment, not interpolated in a script.
    env = dict(os.environ, PSI_SMOKE_LINK=str(link), PSI_SMOKE_LAUNCHER=str(launcher))
    subprocess.run(["powershell.exe", "-NoProfile", "-Command",
                    "$ErrorActionPreference='Stop'; "
                    "$s=New-Object -ComObject WScript.Shell; "
                    "$l=$s.CreateShortcut($env:PSI_SMOKE_LINK); "
                    "$l.TargetPath=$env:PSI_SMOKE_LAUNCHER; $l.Save()"],
                   env=env, check=True, timeout=30)
    run(launcher, "--set-shortcut-app-id", link)
    return link


def launch_link(link, install, version):
    marker = install / "observed.version"
    marker.unlink(missing_ok=True)
    os.startfile(str(link))
    wait_for(lambda: marker.read_text(encoding="utf-8").strip() == version,
             f"same shortcut launched {version}")


def test_case(root, scenario, expected, expected_gets, args, cert, pubkey, port, hits):
    install = root / ("install-" + scenario)
    binary = install / "versions" / OLD / "Psi" / "bin"
    binary.mkdir(parents=True)
    launcher = install / "PsiLauncher.exe"
    shutil.copy2(args.launcher, launcher)
    shutil.copy2(args.updater, binary / "PsiUpdater.exe")
    (install / "current.version").write_text(OLD, encoding="ascii")
    app = binary / "psi.exe"
    if expected == "apply":
        shutil.copy2(args.stub, app)
        link = saved_link(install, launcher)
        launch_link(link, install, OLD)
        old_link = link.read_bytes()

        def replace_stub():
            shutil.copy2(args.probe, app)
            return True

        wait_for(replace_stub, "old stub exited")
    else:
        shutil.copy2(args.probe, app)

    env = dict(os.environ, PSI_SIGNED_SMOKE_URL=f"https://127.0.0.1:{port}/{scenario}/windows-x64.json",
               PSI_SIGNED_SMOKE_PUBLIC_KEY=pubkey.read_text(encoding="ascii"),
               PSI_SIGNED_SMOKE_TLS_CERT=str(cert), PSI_SIGNED_SMOKE_EXPECT=expected)
    result = subprocess.run([str(app)], env=env, capture_output=True, text=True,
                            errors="replace", timeout=100)
    print(f"{scenario}: exit={result.returncode}\n{result.stdout}\n{result.stderr}", flush=True)
    result.check_returncode()
    if expected == "skip":
        assert (install / "skipped.version").read_text() == NEW
    count = hits.count(f"/{scenario}/package.zip")
    if count != expected_gets:
        raise AssertionError(f"{scenario}: ZIP GET count {count}, expected {expected_gets}")
    pointer = install / "current.version"
    prepared = install / "staging/prepared.json"
    target = install / "versions" / NEW
    if expected == "apply":
        wait_for(lambda: pointer.read_text(encoding="ascii").strip() == NEW
                 and not prepared.exists() and not (install / "pending.version").exists(),
                 "native switch and health confirmation")
        assert (install / "previous.version").read_text(encoding="ascii").strip() == OLD
        assert (target / "Psi/bin/psi.exe").is_file()
        assert link.read_bytes() == old_link, "Update modified the saved shortcut"
        launch_link(link, install, NEW)
    else:
        assert pointer.read_text(encoding="ascii").strip() == OLD
        assert not target.exists() and not prepared.exists()
    print(f"PASS {scenario}: ZIP GETs={count}", flush=True)


def main():
    parser = argparse.ArgumentParser()
    for name in ("probe", "launcher", "updater", "stub"):
        parser.add_argument("--" + name, type=lambda s: Path(s).resolve(), required=True)
    args = parser.parse_args()
    # Also port the unsupported-layout/manual-check feedback case.
    subprocess.run([str(args.probe)], check=True, timeout=30,
                   env=dict(os.environ, PSI_SIGNED_SMOKE_EXPECT="unavailable"))
    openssl = openssl_path()
    with tempfile.TemporaryDirectory(prefix="psi-signed-") as temp:
        root = Path(temp)
        key, pubkey = root / "signing-key.pem", root / "signing-public.pem"
        tls_key, cert = root / "tls-key.pem", root / "tls-cert.pem"
        run(openssl, "genpkey", "-algorithm", "RSA", "-pkeyopt", "rsa_keygen_bits:3072", "-out", key)
        run(openssl, "pkey", "-in", key, "-pubout", "-out", pubkey)
        run(openssl, "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", tls_key,
            "-out", cert, "-days", "1", "-subj", "/CN=127.0.0.1",
            "-addext", "subjectAltName=IP:127.0.0.1")
        hits, payloads = [], {}

        class Handler(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                hits.append(self.path)
                body = payloads.get(self.path)
                if body is None:
                    self.send_error(404, "fixture intentionally missing")
                    return
                self.send_response(200)
                self.send_header("Content-Length", str(len(body)))
                self.send_header("Cache-Control", "no-store")
                self.end_headers()
                self.wfile.write(body)

        server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        port = server.server_port
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        ctx.load_cert_chain(cert, tls_key)
        server.socket = ctx.wrap_socket(server.socket, server_side=True)
        payloads.update(make_payloads(root, port, key,
                                      fixture_zip(args.launcher, args.updater, args.stub), openssl))
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            for scenario, expected, count in CASES:
                test_case(root, scenario, expected, count, args, cert, pubkey, port, hits)
        finally:
            server.shutdown()
            server.server_close()
            thread.join()


if __name__ == "__main__":
    main()
