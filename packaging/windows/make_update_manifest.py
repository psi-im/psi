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
        if major >= 2 and max(major, minor, patch) <= 65535:
            return major, minor, patch
    raise ValueError(f"Unsupported release version: {version}")


def validate_zip(file, version, commit=None):
    product = "Psi+" if commit else "Psi"
    prefix = f"{product}/versions/{version}/Psi/bin/"
    required = ("BUILD-INFO.txt", "psi-plus.exe" if commit else "psi.exe", "PsiUpdater.exe", "Qt6Core.dll",
                "PLUGINS-MANIFEST.json", "PSIMEDIA-SOURCE.json", "gstreamer-runtime.txt")
    with zipfile.ZipFile(file) as archive:
        names = set(archive.namelist())
        if not {f"{product}/PsiLauncher.exe", f"{product}/current.version"} <= names or any(
            prefix + name not in names for name in required
        ):
            raise ValueError("ZIP lacks versioned launcher/runtime payload")
        if archive.read(f"{product}/current.version").decode("ascii").strip() != version:
            raise ValueError("ZIP install identity differs from release tag")
        info = archive.read(prefix + "BUILD-INFO.txt").decode("utf-8-sig").splitlines()
        provenance = f"Psi+ revision: {commit}" if commit else f"Psi version: {version}"
        if provenance not in info or "Chat rendering: Native" not in info:
            raise ValueError("ZIP lacks release provenance")


def make_manifest(version, file, commit=None):
    if commit is None:
        release_key(version)
    elif not re.fullmatch(r"[1-9][0-9]{0,8}-[0-9a-f]{40}", version) or version.split("-")[1] != commit:
        raise ValueError("Invalid nightly build number or revision")
    validate_zip(file, version, commit)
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
    tag = version
    if commit:
        tag = "updates-nightly"
        name = f"psi-plus-{version}-{sha}.zip"
    return {
        **({"commit": commit} if commit else {}),
        "schema": 1, "channel": "nightly" if commit else "stable", "platform": "windows-x64",
        "version": version, "releaseTag": version, "minimumLauncherProtocol": 1,
        "package": {
            "format": "portable-zip",
            "url": f"https://github.com/{REPO}/releases/download/{tag}/{name}",
            "size": size, "sha256": sha,
        },
    }


def can_promote(previous, proposed):
    if (previous.get("schema") != 1 or previous.get("channel") != "stable"
            or previous.get("platform") != "windows-x64"
            or previous.get("version") != previous.get("releaseTag")):
        raise ValueError("Invalid existing pointer")
    # Equal versions are immutable, including when a supplemental ZIP is rebuilt.
    return release_key(previous["version"]) < release_key(proposed["version"])


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--version", required=True)
    parser.add_argument("--asset", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--previous", type=Path)
    parser.add_argument("--nightly-commit")
    args = parser.parse_args()
    manifest = make_manifest(args.version, args.asset, args.nightly_commit)
    if args.previous and not can_promote(json.loads(args.previous.read_text()), manifest):
        print("Pointer already selects this version or a newer one")
        return
    args.output.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
