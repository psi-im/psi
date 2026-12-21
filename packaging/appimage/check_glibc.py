#!/usr/bin/env python3
"""Reject ELF objects requiring glibc newer than the AppImage baseline."""
import argparse
import pathlib
import re
import subprocess
import sys

NEEDS_HEADER = re.compile(r"^Version needs section ")
SECTION_HEADER = re.compile(r"^Version (?:symbols|definition|needs) section ")
GLIBC_NAME = re.compile(r"\bName:\s+(GLIBC_[^\s]+)")
NUMERIC = re.compile(r"GLIBC_(\d+(?:\.\d+)+)$")


def required_glibc(output):
    """Only inspect version needs, not versions exported by the ELF object."""
    in_needs = False
    for line in output.splitlines():
        if SECTION_HEADER.match(line):
            in_needs = bool(NEEDS_HEADER.match(line))
        if in_needs:
            yield from GLIBC_NAME.findall(line)


def version_tuple(name):
    match = NUMERIC.fullmatch(name)
    return tuple(map(int, match.group(1).split("."))) if match else None


def audit(root, limit):
    count = 0
    highest = None
    offenders = []
    for path in sorted(root.rglob("*")):
        if path.is_symlink() or not path.is_file():
            continue
        with path.open("rb") as stream:
            if stream.read(4) != b"\x7fELF":
                continue
        count += 1
        info = subprocess.run(
            ["readelf", "--wide", "--version-info", str(path)],
            check=True, capture_output=True, text=True,
            env={"PATH": "/usr/bin:/bin", "LC_ALL": "C"},
        )
        for name in sorted(set(required_glibc(info.stdout))):
            version = version_tuple(name)
            if version is None or version > limit:
                offenders.append((path.relative_to(root), name))
            if version is not None and (highest is None or version > highest):
                highest = version
    if not count or highest is None:
        raise RuntimeError("No ELF objects with GLIBC version requirements found")
    print(f"Audited {count} ELF objects; maximum required GLIBC_{'.'.join(map(str, highest))}")
    for path, name in offenders:
        print(f"{path}: requires {name}", file=sys.stderr)
    return not offenders


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=pathlib.Path)
    parser.add_argument("--max-glibc", required=True)
    args = parser.parse_args()
    limit = version_tuple("GLIBC_" + args.max_glibc)
    if limit is None or not args.root.is_dir():
        parser.error("Provide a directory and a numeric glibc version")
    return 0 if audit(args.root, limit) else 1


if __name__ == "__main__":
    sys.exit(main())
