#!/usr/bin/env python3
"""Wrap the fully deployed runtime in the launcher/update layout."""
import argparse
import shutil
from pathlib import Path
from make_update_manifest import release_key


def stage_versioned(runtime: Path, destination: Path, version: str) -> None:
    # The caller validates this against the release version contract.
    release_key(version)
    if destination.exists():
        raise ValueError("Versioned stage must be new")
    for filename in ("psi.exe", "PsiLauncher.exe", "PsiUpdater.exe", "Qt6Core.dll", "BUILD-INFO.txt"):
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
