#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Run the packaged crash filter and both decoders on a real fault in a disposable process."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time


def main():
    from crash_symbols import decode

    bin_dir = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory(prefix="Psi crash test ") as work:
        root = Path(work)
        probe = root / "PsiCrashProbe.exe"
        shutil.copyfile(bin_dir / probe.name, probe)
        args = [sys.executable, str(Path(__file__).with_name("crash_symbols.py")), "package", str(probe), work]
        if len(sys.argv) > 2:
            args += ["--pdb", sys.argv[2], "--dump-syms", sys.argv[3]]
        subprocess.run(args, check=True)
        env = dict(os.environ, TMP=work, TEMP=work, PSI_CRASH_TRACE="raw", PSI_CRASH_OFFLINE="1",
                   QT_QPA_PLATFORM="offscreen")
        subprocess.run([str(probe)], env=env, check=True, timeout=30)
        report, = root.glob("psi-crash-*.txt")
        symbols, = root.glob("*.sym")
        decoded = decode(report, symbols)
        print(decoded)
        assert "Exception 0x00000000e0001234" in decoded
        assert "test_crash_trace.cpp:" in decoded and "main" in decoded
        run = [str(bin_dir / "PsiCrashReporter.exe"), str(report), str(symbols)]
        result = subprocess.check_output(run, env=env, timeout=30)
        assert b"test_crash_trace.cpp:" in result and b"main" in result
        symbols.write_bytes(b"wrong build")
        assert subprocess.run(run, env=env, timeout=30).returncode == 2

        # Substitute the probe for the GUI to check CreateProcessW and argv
        # without leaving a dialog running on the CI desktop.
        report.unlink()
        helper = root / "PsiCrashReporter.exe"
        shutil.copyfile(probe, helper)
        env["PSI_CRASH_TRACE"] = "1"
        subprocess.run([str(probe)], cwd=root, env=env, check=True, timeout=30)
        report, = root.glob("psi-crash-*.txt")
        marker = root / "received.txt"
        for _ in range(200):
            if marker.exists() and marker.read_bytes() == report.read_bytes():
                try:
                    helper.unlink()  # Windows locks the executable until process exit.
                    break
                except PermissionError:
                    pass
            time.sleep(0.05)
        else:
            raise AssertionError("Reporter did not receive the crash report")


if __name__ == "__main__":
    main()
