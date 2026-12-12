#!/usr/bin/env python3
"""Publish signed source uploads and wait for the actual PPA binaries."""
import argparse
import json
import re
import subprocess
import time
from pathlib import Path
from urllib.parse import urlencode, urlsplit
from urllib.request import urlopen

API = "https://api.launchpad.net/1.0"
PACKAGES = {
    "psi": ("psi", {"psi"}),
    "jdns": ("libjdns", {"libjdns3", "libjdns-dev", "libqjdns-qt6-3", "libqjdns-qt6-dev", "jdns"}),
    "qca": ("qca3", {"libqca3-qt6-3", "libqca3-qt6-dev", "libqca3-qt6-plugins", "qca3-qt6-utils"}),
    "iris": ("iris", {"libiris-qt6-1", "libiris-qt6-dev"}),
}
ACTIVE = {"Pending", "Published"}
BUILDING = {"Needs building", "Currently building", "Uploading build", "Gathering build output"}


def compare(a, op, b):
    return subprocess.run(["dpkg", "--compare-versions", a, op, b], check=False).returncode == 0


def best_source(records, minimum):
    selected = None
    for item in records:
        version = item["source_package_version"]
        if item["status"] not in ACTIVE or not compare(version, "ge", minimum):
            continue
        if selected is None or compare(version, "gt", selected["source_package_version"]):
            selected = item
    return selected


def binaries_ready(source, builds, binaries, expected):
    # Source publication alone is not evidence of successful binary builds.
    for build in builds:
        state = build["buildstate"]
        if state != "Successfully built" and state not in BUILDING:
            raise RuntimeError(f"{state}: {build.get('web_link', build.get('self_link'))}")
    if source["status"] != "Published" or not builds:
        return False
    if any(b["buildstate"] != "Successfully built" for b in builds):
        return False
    for build in builds:
        arch = build["arch_tag"]
        names = {
            b["binary_package_name"] for b in binaries
            if b["status"] == "Published"
            and b["source_package_version"] == source["source_package_version"]
            and b["distro_arch_series_link"].rstrip("/").rsplit("/", 1)[-1] == arch
        }
        if not expected <= names:
            return False
    return True


class Archive:
    def __init__(self, target, series):
        match = re.fullmatch(r"ppa:([a-z0-9][a-z0-9+.-]*)/([a-z0-9][a-z0-9+.-]*)", target)
        if not match or series not in {"noble", "resolute"}:
            raise ValueError("Configure PPA_TARGET as ppa:owner/archive and use a supported series")
        self.target = target
        self.url = f"{API}/~{match[1]}/+archive/ubuntu/{match[2]}"
        self.series = f"{API}/ubuntu/{series}"
        self.get(self.url)  # Fail closed if the archive is inaccessible.

    @staticmethod
    def get(url, **params):
        parsed = urlsplit(url)
        if parsed.scheme != "https" or parsed.netloc != "api.launchpad.net":
            raise ValueError(f"Unexpected Launchpad API URL: {url}")
        if params:
            url += ("&" if parsed.query else "?") + urlencode(params)
        # A failed lookup must not be interpreted as a missing package.
        with urlopen(url, timeout=45) as response:
            return json.load(response)

    def collection(self, url, **params):
        while url:
            data = self.get(url, **params)
            yield from data["entries"]
            url, params = data.get("next_collection_link"), {}

    def sources(self, package, **params):
        return list(self.collection(
            self.url, **{"ws.op": "getPublishedSources", "source_name": package,
                         "exact_match": "true", "distro_series": self.series,
                         "pocket": "Release", **params}))

    def active(self, package, minimum):
        records = []
        for status in sorted(ACTIVE):
            records.extend(self.sources(package, status=status))
        return best_source(records, minimum)

    def ready(self, source, expected):
        url = source["self_link"]
        builds = list(self.collection(url, **{"ws.op": "getBuilds"}))
        binaries = list(self.collection(url, **{"ws.op": "getPublishedBinaries"}))
        return binaries_ready(source, builds, binaries, expected)


def minimum_version(entry, explicit_revision):
    return entry["version"] if explicit_revision else entry["upstream"]


def upload_signed(archive, changes):
    # Retry only the known server-side failure on the first file. Once any
    # file has been transferred, acceptance is ambiguous: inspect Launchpad
    # rather than blindly repeating an upload.
    dsc = changes.name.removesuffix("_source.changes") + ".dsc"
    for attempt in range(3):
        result = subprocess.run(["dput", archive.target, changes.name],
                                cwd=changes.parent, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, text=True, check=False)
        print(result.stdout, flush=True)
        if result.returncode == 0:
            return
        transfers = re.findall(r"^[ \t]+Uploading ([^\s:]+): ([^\n]+)$", result.stdout, re.MULTILINE)
        first_file_failure = (len(transfers) == 1 and transfers[0][0] == dsc
                              and transfers[0][1] == "550 Requested action not taken: internal server error")
        if not first_file_failure or attempt == 2:
            raise RuntimeError(f"{changes.name}: dput failed; check Launchpad before retrying")
        delay = 30 * (attempt + 1)
        print(f"{changes.name}: FTP rejected first file; retrying in {delay}s", flush=True)
        time.sleep(delay)


def upload_if_needed(archive, entry, directory, fingerprint, gpg_command, explicit_revision):
    package = entry["source"]
    minimum = minimum_version(entry, explicit_revision)
    active = archive.active(package, minimum)
    if active:
        print(f"{package}: already accepted {active['source_package_version']}", flush=True)
        return
    # Never attempt to reuse a version which has been removed or superseded.
    if archive.sources(package, version=entry["version"]):
        raise RuntimeError(f"{package}: version already used; choose a higher Debian revision")
    changes = directory / entry["changes"]
    subprocess.run(["debsign", "-k" + fingerprint, "-p" + gpg_command, changes.name],
                   cwd=changes.parent, check=True)
    # dput may emit a spurious SignatureVerifyError: 0 (Debian #1140954).
    # Independently verify all three signed control files and fail closed.
    stem = changes.name.removesuffix("_source.changes")
    for name in (stem + ".dsc", stem + "_source.buildinfo", changes.name):
        subprocess.run(["gpg", "--batch", "--verify", name], cwd=changes.parent, check=True)
    upload_signed(archive, changes)
    print(f"{package}: uploaded {entry['version']}; awaiting Launchpad acceptance", flush=True)


def wait_for_binaries(archive, entry, explicit_revision, timeout=95 * 60):
    package = entry["source"]
    minimum = minimum_version(entry, explicit_revision)
    deadline = time.monotonic() + timeout
    acceptance_deadline = time.monotonic() + 20 * 60
    seen = False
    while time.monotonic() < deadline:
        source = archive.active(package, minimum)
        if source:
            seen = True
            if archive.ready(source, PACKAGES[entry["component"]][1]):
                print(f"{package}: {source['source_package_version']} binaries published", flush=True)
                return
            print(f"{package}: waiting for builds/publication of {source['source_package_version']}", flush=True)
        elif not seen and time.monotonic() >= acceptance_deadline:
            raise RuntimeError(f"{package}: upload not visible; check Launchpad acceptance/rejection before retrying")
        elif seen:
            raise RuntimeError(f"{package}: accepted source disappeared; inspect Launchpad")
        time.sleep(60)
    raise RuntimeError(f"{package}: publication timed out; inspect Launchpad and rerun after resolving the cause")


def read_manifest(directory):
    data = json.loads((directory / "manifest.json").read_text())
    entries = data["packages"]
    component = data["component"]
    expected = ["jdns", "qca", "iris"] if component == "iris" else [component]
    if component not in PACKAGES or [p["component"] for p in entries] != expected:
        raise ValueError("Unexpected package order")
    for entry in entries:
        name = entry["component"]
        source = PACKAGES[name][0]
        upstream = entry["upstream"]
        pattern = r"(?:[0-9]+\.[0-9]+(?:\.[0-9]+)?|1\.6~(?:b|rc)[1-9][0-9]*)" if name == "psi" else r"[13]\.[0-9]+\.[0-9]+"
        if not re.fullmatch(pattern, upstream):
            raise ValueError("Invalid upstream version")
        if not re.fullmatch(re.escape(upstream) + r"-[1-9][0-9]*~ubuntu(?:24|26)\.04\.1", entry["version"]):
            raise ValueError("Invalid Debian version")
        changes = f"{name}/{source}_{entry['version']}_source.changes"
        if entry["source"] != source or entry["changes"] != changes or not (directory / changes).is_file():
            raise ValueError("Invalid source changes file")
    return data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--target", required=True)
    parser.add_argument("--fingerprint", required=True)
    parser.add_argument("--gpg-command", required=True)
    parser.add_argument("--explicit-revision", action="store_true")
    args = parser.parse_args()
    data = read_manifest(args.directory)
    archive = Archive(args.target, data["series"])
    entries = data["packages"]
    # Submit the two independent dependencies before waiting for either.
    groups = [entries[:2], entries[2:]] if data["component"] == "iris" else [entries]
    for group in groups:
        for entry in group:
            # Explicit revision applies only to the requested component, not its dependencies.
            explicit = args.explicit_revision and entry["component"] == data["component"]
            upload_if_needed(archive, entry, args.directory, args.fingerprint, args.gpg_command, explicit)
        for entry in group:
            explicit = args.explicit_revision and entry["component"] == data["component"]
            wait_for_binaries(archive, entry, explicit)


if __name__ == "__main__":
    main()
