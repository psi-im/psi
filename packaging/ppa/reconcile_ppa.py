#!/usr/bin/env python3
"""Reconcile trusted release requests with Launchpad; never wait for builds."""
import argparse
import datetime
import json
import os
import subprocess
import tempfile
from pathlib import Path

from publish_ppa import (Archive, PACKAGES, compare, minimum_version, validate_manifest)

REPO = "psi-im/psi"
SERIES = ("noble", "resolute")
WORKFLOWS = {"psi": "ppa-psi-source.yml", "libraries": "ppa-libs-source.yml"}


def gh(*args):
    return json.loads(subprocess.check_output(["gh", *args], text=True))


def pages(endpoint, key):
    return [item for page in gh("api", "--paginate", "--slurp", endpoint) for item in page[key]]


def revision(entry):
    return int(entry["version"].rsplit("-", 1)[1].split("~", 1)[0])


def request_entry(data):
    return data["packages"][-1]


def explicit(data, entry):
    return data["component"] == entry["component"] and revision(entry) != 1


def psi_dependencies_ready(data, libs):
    deps = data.get("dependencies", {})
    if set(deps) != {"jdns", "qca", "iris"}:
        raise ValueError("Psi request lacks exact release dependency versions")
    ready = True
    for component in ("jdns", "qca", "iris"):
        source_name, expected = PACKAGES[component]
        source = libs.active(source_name, deps[component])
        if not source:
            print(f"Psi: missing {source_name} >= {deps[component]}", flush=True)
            ready = False
        elif not libs.ready(source, expected):
            ready = False
    return ready


def newer_request(candidate, current):
    return current is None or compare(request_entry(candidate)["version"], "ge",
                                      request_entry(current)["version"])


def attempt_key(target, series, entry):
    return (target, series, entry["source"], entry["version"])


def next_action(data, archive, libs, attempts, now):
    entries = data["packages"]
    groups = [entries[:2], entries[2:]] if data["component"] == "iris" else [entries]
    for group in groups:
        missing = []
        pending = False
        for entry in group:
            active = archive.active(entry["source"], minimum_version(entry, explicit(data, entry)))
            if active:
                pending |= not archive.ready(active, PACKAGES[entry["component"]][1])
            else:
                if archive.sources(entry["source"], version=entry["version"]):
                    raise RuntimeError(f"{entry['source']}: historical version {entry['version']} cannot be reused")
                key = attempt_key(archive.target, data["series"], entry)
                if key in attempts:
                    age = (now - attempts[key]).total_seconds()
                    if age >= 20 * 60:
                        raise RuntimeError(f"{entry['source']}: upload of {entry['version']} is not visible; "
                                           "inspect Launchpad acceptance before manual retry")
                    print(f"{entry['source']}: upload submitted; awaiting acceptance", flush=True)
                    pending = True
                else:
                    missing.append(entry)
        if missing:
            # The existing uploader handles the entire group. Never dispatch it
            # while another missing entry has an ambiguous transfer.
            if any(attempt_key(archive.target, data["series"], e) in attempts
                   and not archive.active(e["source"], minimum_version(e, explicit(data, e)))
                   for e in group):
                return False
            if data["component"] == "psi" and not psi_dependencies_ready(data, libs):
                return False
            return True
        if pending:
            return False
    return False


def run_info(run_id, cache):
    if run_id not in cache:
        run = gh("api", f"repos/{REPO}/actions/runs/{run_id}")
        path = run["path"].split("@", 1)[0]
        trusted = (run["head_branch"] == "master" and
                   run["head_repository"]["full_name"] == REPO and
                   path in {f".github/workflows/{w}" for w in WORKFLOWS.values()} and
                   run["event"] in {"workflow_dispatch", "workflow_run"} and
                   run["status"] == "completed")
        cache[run_id] = run if trusted else None
    return cache[run_id]


def read_artifact(artifact, filename):
    with tempfile.TemporaryDirectory() as directory:
        subprocess.run(["gh", "run", "download", str(artifact["workflow_run"]["id"]),
                        "-R", REPO, "-n", artifact["name"], "-D", directory], check=True)
        return (Path(directory) / filename).read_text()


def load_queue():
    # Request manifests are tiny; source archives are not downloaded here.
    # Scan only unexpired metadata from trusted master workflow runs.
    artifacts = pages(f"repos/{REPO}/actions/artifacts?per_page=100", "artifacts")
    requests, attempts, cache = {}, {}, {}
    for artifact in sorted(artifacts, key=lambda a: a["id"]):
        name = artifact["name"]
        is_request = name in {f"ppa-request-{s}" for s in SERIES}
        is_attempt = any(name.startswith(f"ppa-attempts-{s}-") for s in SERIES)
        if artifact["expired"] or not (is_request or is_attempt):
            continue
        origin = artifact.get("workflow_run")
        if not origin or origin.get("head_branch") != "master":
            continue
        run = run_info(origin["id"], cache)
        if not run:
            continue
        if is_request:
            data = validate_manifest(json.loads(read_artifact(artifact, "manifest.json")))
            component = data["component"]
            expected_workflow = WORKFLOWS["psi" if component == "psi" else "libraries"]
            if not run["path"].split("@", 1)[0].endswith("/" + expected_workflow):
                raise ValueError("Request component does not match the producing workflow")
            if name != f"ppa-request-{data['series']}":
                raise ValueError("Request series mismatch")
            entry = request_entry(data)
            expected_tag = entry["upstream"].replace("~", "_") if component == "psi" else "v" + entry["upstream"]
            if entry["tag"] != expected_tag:
                raise ValueError("Request tag mismatch")
            key = (component, data["series"])
            if newer_request(data, requests.get(key)):
                requests[key] = data
        else:
            created = datetime.datetime.fromisoformat(artifact["created_at"].replace("Z", "+00:00"))
            for line in read_artifact(artifact, "ppa-attempts.jsonl").splitlines():
                item = json.loads(line)
                key = (item["target"], item["series"], item["source"], item["version"])
                attempts[key] = max(created, attempts.get(key, created))
    return requests, attempts


def publishing_busy():
    for workflow in WORKFLOWS.values():
        # Include queued jobs, environment approvals and in-progress runs.
        # PRs use their own head branches and cannot enqueue publication.
        runs = pages(f"repos/{REPO}/actions/workflows/{workflow}/runs?branch=master&per_page=100",
                     "workflow_runs")
        if any(r["status"] != "completed" for r in runs):
            return True
    return False


def dispatch(data):
    component = data["component"]
    entry = request_entry(data)
    workflow = WORKFLOWS["psi" if component == "psi" else "libraries"]
    args = ["gh", "workflow", "run", workflow, "-R", REPO, "--ref", "master",
            "-f", "publish=true", "-f", f"series={data['series']}",
            "-f", f"tag={entry['tag']}", "-f", f"revision={revision(entry)}"]
    if component != "psi":
        args += ["-f", f"component={component}", "-f", f"commit={entry['commit']}"]
    print(f"Resume {component} {entry['version']} ({data['series']})", flush=True)
    subprocess.run(args, check=True)


def reconcile(libs_target, psi_target):
    if publishing_busy():
        print("A release source workflow is active; defer dispatch until the next pass.", flush=True)
        return
    if libs_target == psi_target:
        raise ValueError("Library and application PPA targets must be distinct")
    requests, attempts = load_queue()
    now = datetime.datetime.now(datetime.timezone.utc)
    errors = []
    for series in SERIES:
        libs, psi = Archive(libs_target, series), Archive(psi_target, series)
        # At most one library dispatch per series per pass. Prefer Iris,
        # whose request also includes its exact JDNS/QCA dependencies.
        submitted = False
        for component in ("iris", "jdns", "qca", "psi"):
            archive = psi if component == "psi" else libs
            try:
                data = requests.get((component, series))
                if data is None:
                    # Also monitor sources accepted before this queue existed.
                    name, expected = PACKAGES[component]
                    if active := archive.active(name, "0"):
                        archive.ready(active, expected)
                    continue
                if next_action(data, archive, libs, attempts, now):
                    if component == "psi" or not submitted:
                        dispatch(data)
                        if component != "psi":
                            submitted = True
            except RuntimeError as error:
                errors.append(f"{series}/{component}: {error}")
    if errors:
        raise RuntimeError("\n".join(errors))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check-psi", type=Path)
    parser.add_argument("--defer-allowed", choices=["true", "false"], default="false")
    args = parser.parse_args()
    if args.check_psi:
        data = validate_manifest(json.loads(args.check_psi.read_text()))
        ready = psi_dependencies_ready(data, Archive("ppa:psi-plus/libs", data["series"]))
        if not ready and args.defer_allowed != "true":
            raise RuntimeError("Required library PPA binaries are not yet published")
        with open(os.environ["GITHUB_OUTPUT"], "a") as output:
            output.write(f"ready={str(ready).lower()}\n")
    else:
        if os.environ.get("GITHUB_REPOSITORY") != REPO or os.environ.get("GITHUB_REF") != "refs/heads/master":
            raise RuntimeError("Reconciliation is only authorized on psi-im/psi master")
        reconcile(os.environ["PPA_TARGET"], os.environ["PPA_PSI_TARGET"])


if __name__ == "__main__":
    main()
