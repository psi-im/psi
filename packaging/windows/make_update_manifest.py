#!/usr/bin/env python3
"""Create the mutable pointer only for an immutable, versioned Windows ZIP."""
import argparse
import hashlib
import json
import re
from pathlib import Path
import zipfile

REPO = "psi-im/psi"


def release_key(version):
    match = re.fullmatch(r"(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)(?:\.(0|[1-9][0-9]*))?", version)
    if match:
        major, minor, patch = (int(x or 0) for x in match.groups())
        if (major, minor) == (1, 6):
            patch += 200
        if max(major, minor, patch) <= 65535:
            return major, minor, patch
    match = re.fullmatch(r"1\.6_(b|rc)([1-9][0-9]*)", version)
    if match:
        stage, number = match.groups()
        serial = int(number)
        if serial <= (100 if stage == "rc" else 99):
            return 1, 6, serial + (99 if stage == "rc" else 0)
    raise ValueError(f"Unsupported release version: {version}")


def validate_zip(file, version):
    prefix = f"Psi/versions/{version}/Psi/bin/"
    required = ("BUILD-INFO.txt", "psi.exe", "PsiUpdater.exe", "Qt6Core.dll",
                "PLUGINS-MANIFEST.json", "PSIMEDIA-SOURCE.json", "gstreamer-runtime.txt")
    with zipfile.ZipFile(file) as archive:
        names = set(archive.namelist())
        if not {"Psi/PsiLauncher.exe", "Psi/current.version"} <= names or any(
            prefix + name not in names for name in required
        ):
            raise ValueError("ZIP lacks versioned launcher/runtime payload")
        if archive.read("Psi/current.version").decode("ascii").strip() != version:
            raise ValueError("ZIP install identity differs from release tag")
        info = archive.read(prefix + "BUILD-INFO.txt").decode("utf-8-sig").splitlines()
        if f"Psi version: {version}" not in info or "Chat rendering: Native" not in info:
            raise ValueError("ZIP lacks release provenance")


def make_manifest(channel, version, file):
    release_key(version)
    if channel not in ("stable", "preview") or (channel == "stable" and "_" in version):
        raise ValueError("Incorrect release channel")
    validate_zip(file, version)
    digest = hashlib.sha256()
    with file.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    sha = digest.hexdigest()
    size = file.stat().st_size
    if size < 1024 or size > 900 * 1024 * 1024:
        raise ValueError("ZIP outside update size limits")
    # A supplemental release build may replace the regular download asset,
    # but an update URL must never serve different bytes under the same name.
    name = f"psi-{version}-win10-x64-update-{sha}.zip"
    return {
        "schema": 1, "channel": channel, "platform": "windows-x64",
        "version": version, "releaseTag": version, "minimumLauncherProtocol": 1,
        "package": {
            "format": "portable-zip",
            "url": f"https://github.com/{REPO}/releases/download/{version}/{name}",
            "size": size, "sha256": sha,
        },
    }


def can_promote(previous, proposed):
    if (previous.get("schema") != 1 or previous.get("channel") != proposed["channel"]
            or previous.get("platform") != "windows-x64"
            or previous.get("version") != previous.get("releaseTag")):
        raise ValueError("Invalid existing pointer")
    # Equal versions are immutable, including when a supplemental ZIP is rebuilt.
    return release_key(previous["version"]) < release_key(proposed["version"])


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--channel", required=True, choices=("stable", "preview"))
    parser.add_argument("--version", required=True)
    parser.add_argument("--asset", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--previous", type=Path)
    args = parser.parse_args()
    manifest = make_manifest(args.channel, args.version, args.asset)
    if args.previous and not can_promote(json.loads(args.previous.read_text()), manifest):
        print("Pointer already selects this version or a newer one")
        return
    args.output.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
