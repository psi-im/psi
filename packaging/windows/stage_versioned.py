#!/usr/bin/env python3
"""Wrap the fully deployed runtime in the launcher/update layout."""
import argparse
import re
import shutil
from pathlib import Path


def stage_versioned(runtime: Path, destination: Path, version: str) -> None:
    # The caller validates the complete release contract; accept historical
    # release identities for manual rebuilds, but not arbitrary paths.
    nightly = destination.name == "Psi+"
    if nightly:
        if not re.fullmatch(r"[1-9][0-9]{0,8}-[a-f0-9]{40}", version):
            raise ValueError("Invalid nightly identity")
    elif not re.fullmatch(r"(?:0|[1-9][0-9]*)\.(?:0|[1-9][0-9]*)(?:\.(?:0|[1-9][0-9]*))?|1\.6_(?:b|rc)[1-9][0-9]*", version):
        raise ValueError(f"Invalid install identity: {version}")
    if destination.exists():
        raise ValueError("Versioned stage must be new")
    for filename in ("psi-plus.exe" if nightly else "psi.exe", "PsiLauncher.exe", "PsiUpdater.exe", "Qt6Core.dll", "BUILD-INFO.txt"):
        if not (runtime / filename).is_file():
            raise ValueError(f"Missing runtime file: {filename}")
    binary = destination / "versions" / version / "Psi" / "bin"
    binary.parent.mkdir(parents=True)
    shutil.move(str(runtime / "PsiLauncher.exe"), str(destination / "PsiLauncher.exe"))
    shutil.move(str(runtime), str(binary))
    (destination / "current.version").write_text(version + "\n", encoding="ascii")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--runtime", required=True, type=Path)
    parser.add_argument("--destination", required=True, type=Path)
    parser.add_argument("--version", required=True)
    args = parser.parse_args()
    stage_versioned(args.runtime, args.destination, args.version)
