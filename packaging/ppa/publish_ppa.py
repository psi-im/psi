#!/usr/bin/env python3
"""Advance a signed PPA request without waiting for binary publication."""
import argparse
import json
import os
import re
import subprocess
import time
from pathlib import Path
from urllib.error import HTTPError
from urllib.parse import urlencode, urlsplit
from urllib.request import urlopen

API = "https://api.launchpad.net/1.0"
PACKAGES = {
    "psi": ("psi", {"psi"}),
    "psi-plus": ("psi-plus", {"psi-plus"}),
    "jdns": ("libjdns", {"libjdns3", "libjdns-dev", "libqjdns-qt6-3", "libqjdns-qt6-dev", "jdns"}),
    "qca": ("qca3", {"libqca3-qt6-3", "libqca3-qt6-dev", "libqca3-qt6-plugins", "qca3-qt6-utils"}),
    "pqomemo": ("pqomemo", {"libpqomemo0", "libpqomemo-dev"}),
    "iris": ("iris", {"libiris-qt6-1", "libiris-qt6-dev"}),
}
ACTIVE = {"Pending", "Published"}
BUILDING = {"Needs building", "Currently building", "Uploading build", "Gathering build output"}
ARCHITECTURES = {"amd64", "arm64"}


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
    if source["status"] != "Published" or not ARCHITECTURES <= {b["arch_tag"] for b in builds}:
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
        for attempt in range(3):
            try:
                with urlopen(url, timeout=45) as response:
                    return json.load(response)
            except HTTPError as exc:
                if exc.code not in (502, 503, 504) or attempt == 2:
                    raise
                exc.close()
                time.sleep(2 ** attempt)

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
        states = ", ".join(f"{b['arch_tag']}: {b['buildstate']}" for b in builds) or "no builds yet"
        published = sum(b["status"] == "Published" for b in binaries)
        print(f"{source['source_package_version']}: source {source['status']}; {states}; "
              f"{published}/{len(binaries)} binary records published", flush=True)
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
    # Persist an attempt even if dput fails after transferring some files.
    # Reconciliation must not retry an ambiguous upload automatically.
    if attempt_log := os.environ.get("PPA_ATTEMPT_LOG"):
        with Path(attempt_log).open("a") as log:
            log.write(json.dumps(dict(target=archive.target, series=archive.series.rsplit("/", 1)[-1],
                                      source=package, version=entry["version"])) + "\n")
    upload_signed(archive, changes)
    print(f"{package}: uploaded {entry['version']}; awaiting Launchpad acceptance", flush=True)


def entry_ready(archive, entry, explicit_revision=False):
    source = archive.active(entry["source"], minimum_version(entry, explicit_revision))
    if not source:
        print(f"{entry['source']}: awaiting source acceptance or submission", flush=True)
        return False
    if archive.ready(source, PACKAGES[entry["component"]][1]):
        print(f"{entry['source']}: {source['source_package_version']} binaries published", flush=True)
        return True
    return False


def advance(archive, data, directory, fingerprint, gpg_command, explicit_revision=False):
    entries = data["packages"]
    groups = [entries[:-1], entries[-1:]] if data["component"] == "iris" else [entries]
    for group in groups:
        for entry in group:
            explicit = explicit_revision and entry["component"] == data["component"]
            upload_if_needed(archive, entry, directory, fingerprint, gpg_command, explicit)
        states = [entry_ready(archive, entry, explicit_revision and entry["component"] == data["component"])
                  for entry in group]
        if not all(states):
            print("Publication pending; the next reconciliation will continue the request.", flush=True)
            return False
    return True


def read_manifest(directory):
    return validate_manifest(json.loads((directory / "manifest.json").read_text()), directory)


def validate_manifest(data, directory=None):
    if data["series"] not in {"noble", "resolute"}:
        raise ValueError("Invalid Ubuntu series")
    entries = data["packages"]
    component = data["component"]
    expected = ["jdns", "qca", "iris"] if component == "iris" else [component]
    if component == "iris" and len(entries) == 4:
        expected.insert(2, "pqomemo")
    if component not in PACKAGES or [p["component"] for p in entries] != expected:
        raise ValueError("Unexpected package order")
    for entry in entries:
        name = entry["component"]
        source = PACKAGES[name][0]
        upstream = entry["upstream"]
        pattern = r"(?:[0-9]+\.[0-9]+(?:\.[0-9]+)?|1\.6~(?:b|rc)[1-9][0-9]*)" if name == "psi" else r"[13]\.[0-9]+\.[0-9]+"
        if name == "pqomemo":
            pattern = r"0\.[0-9]+\.[0-9]+"
        if name == "psi-plus":
            if not re.fullmatch(r"[a-f0-9]{40}", entry["commit"]):
                raise ValueError("Invalid Psi+ commit")
            pattern = r"[0-9]+\.[0-9]+(?:\.[0-9]+)?\+git[1-9][0-9]*\.g" + entry["commit"][:12]
        if not re.fullmatch(pattern, upstream):
            raise ValueError("Invalid upstream version")
        suffix = {"noble": "ubuntu24.04.1", "resolute": "ubuntu26.04.1"}[data["series"]]
        if not re.fullmatch(re.escape(upstream) + r"-[1-9][0-9]*~" + re.escape(suffix), entry["version"]):
            raise ValueError("Invalid Debian version")
        changes = f"{name}/{source}_{entry['version']}_source.changes"
        if entry["source"] != source or entry["changes"] != changes or (directory is not None and not (directory / changes).is_file()):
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
    advance(archive, data, args.directory, args.fingerprint, args.gpg_command, args.explicit_revision)


if __name__ == "__main__":
    main()
