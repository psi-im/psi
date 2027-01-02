#!/usr/bin/env python3
"""Start four real Psi processes on a private bus with a memory-only test wallet."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time
import xml.etree.ElementTree as ET

from run import running, start_server


def exercise(psi, root):
    env = dict(os.environ, PSIDATADIR=str(root), QT_QPA_PLATFORM="offscreen",
               XDG_CURRENT_DESKTOP="KDE", KDE_FULL_SESSION="true", KDE_SESSION_VERSION="6")
    wallet = root / "wallet.log"
    with running([sys.executable, "-B", Path(__file__).with_name("wallet.py")], wallet) as service, \
            start_server(root, "restart") as (server, log):
        options = root / "profiles/recovery/options.xml"
        tree = ET.parse(options)
        tree.find(".//{*}keychain/{*}enabled").text = "true"
        tree.write(options)
        initial = ["request-token", "regular"]
        expected = []
        for attempt, auth in enumerate([initial, ["fast"], ["fast", "rejected", "bind2", *initial], ["fast"]]):
            expected += ["bind2", *auth, "roster", "presence", "live-reply", "done"]
            if "ready" not in wallet.read_text():
                raise RuntimeError("The private test wallet is unavailable")
            with running([psi, "--profile=recovery"], root / "psi.log", env=env) as client:
                deadline = time.monotonic() + 20
                while True:
                    events = re.findall(r"ACCOUNT_TEST ([\w-]+)", log.read_text(errors="replace"))
                    if any(p.poll() is not None for p in (service, server, client)) or time.monotonic() > deadline:
                        raise RuntimeError(f"Login {attempt + 1} stalled, events {events}")
                    if events.count("done") > attempt:
                        if events != expected:
                            raise AssertionError(f"Expected {expected}, observed {events}")
                        print(f"Login {attempt + 1}", *auth, flush=True)
                        break
                    time.sleep(.1)
        if "removed" not in wallet.read_text():
            raise AssertionError("Revoked token was not removed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--psi", type=Path, required=True)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="psi-fast-") as directory:
        root = Path(directory)
        env = dict(os.environ, HOME=directory, XDG_RUNTIME_DIR=directory,
                   XDG_DATA_HOME=str(root / "data-home"), XDG_CONFIG_HOME=str(root / "config-home"))
        env.pop("DBUS_SESSION_BUS_ADDRESS", None)
        # Never offer test credentials to the desktop session.
        subprocess.run(["dbus-run-session", "--", sys.executable, "-B", "-c",
                        "import restart, sys; restart.exercise(sys.argv[1], restart.Path.home())",
                        args.psi.resolve()], env=env, cwd=Path(__file__).parent, check=True, timeout=110)


if __name__ == "__main__":
    main()
