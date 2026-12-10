#!/usr/bin/env python3
"""Select the base application version for a source export or non-publishing package."""
import re
import subprocess
import sys

# Match the public release version contract, not dependency SDK tags.
RELEASE_TAG = re.compile(r"(?:[0-9]+\.[0-9]+(?:\.[0-9]+)?|1\.6_(?:b|rc)[0-9]+)")


def git(*args, cwd=None):
    return subprocess.check_output(["git", *args], cwd=cwd, text=True).strip()


def select_version(source, cwd=None):
    tags = [tag for tag in git("tag", "--merged", source, cwd=cwd).splitlines()
            if RELEASE_TAG.fullmatch(tag)]
    if not tags:
        raise ValueError("No supported application release tag reachable from " + source)
    matches = [arg for tag in tags for arg in ("--match", tag)]
    return git("describe", "--tags", "--abbrev=0", *matches, source, cwd=cwd)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit("Usage: release_version.py SOURCE_SHA")
    try:
        print(select_version(sys.argv[1]))
    except (ValueError, subprocess.CalledProcessError) as exc:
        sys.exit(str(exc))
