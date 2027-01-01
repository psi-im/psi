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
    bundled = data["component"] == "psi-plus" and "iris" not in deps
    required = ("jdns", "qca") if bundled else ("jdns", "qca", "iris")
    if bundled and "pqomemo" in deps:
        required += ("pqomemo",)
    if set(deps) != set(required):
        raise ValueError("Psi request lacks exact release dependency versions")
    ready = True
    for component in required:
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
    groups = [entries[:-1], entries[-1:]] if data["component"] == "iris" else [entries]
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


def source_runs():
    # Limit the API search to the two source workflows and their retention
    # window, not the repository's complete build/artifact history.
    since = (datetime.datetime.now(datetime.timezone.utc) - datetime.timedelta(days=90)).date()
    for workflow in WORKFLOWS.values():
        for run in pages(f"repos/{REPO}/actions/workflows/{workflow}/runs"
                         f"?branch=master&created=%3E%3D{since}&per_page=100", "workflow_runs"):
            if (run["head_branch"] == "master" and
                    (run.get("head_repository") or {}).get("full_name") == REPO and
                    run["path"].split("@", 1)[0] == f".github/workflows/{workflow}" and
                    run["event"] in {"workflow_dispatch", "workflow_run"}):
                yield run


def read_artifact(run, artifact, filename):
    with tempfile.TemporaryDirectory() as directory:
        subprocess.run(["gh", "run", "download", str(run["id"]),
                        "-R", REPO, "-n", artifact["name"], "-D", directory], check=True)
        return (Path(directory) / filename).read_text()


def load_queue(runs, *, receipts_only=False):
    # Request manifests and receipts are tiny. Include receipts from running
    # workflows: their other Ubuntu series may still be compiling.
    requests, attempts = {}, {}
    for run in sorted(runs, key=lambda r: r["id"]):
        artifacts = pages(f"repos/{REPO}/actions/runs/{run['id']}/artifacts?per_page=100", "artifacts")
        for artifact in sorted(artifacts, key=lambda a: a["id"]):
            name = artifact["name"]
            is_request = name in {f"ppa-request-{s}" for s in SERIES}
            is_attempt = any(name.startswith(f"ppa-attempts-{s}-") for s in SERIES)
            if artifact["expired"] or not (is_request or is_attempt):
                continue
            if is_request:
                if receipts_only or run["status"] != "completed":
                    continue
                data = validate_manifest(json.loads(read_artifact(run, artifact, "manifest.json")))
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
                for line in read_artifact(run, artifact, "ppa-attempts.jsonl").splitlines():
                    item = json.loads(line)
                    key = (item["target"], item["series"], item["source"], item["version"])
                    attempts[key] = max(created, attempts.get(key, created))
    return requests, attempts


def guard_attempts(data, archive, attempts, allow_retry=False):
    for entry in data["packages"]:
        if attempt_key(archive.target, data["series"], entry) not in attempts:
            continue
        if archive.active(entry["source"], minimum_version(entry, explicit(data, entry))):
            continue
        if not allow_retry:
            raise RuntimeError(f"{entry['source']}: previous upload of {entry['version']} is not visible; "
                               "check Launchpad and explicitly allow an ambiguous retry if appropriate")
        print(f"Explicit retry authorized for {entry['source']} {entry['version']}", flush=True)


def dispatch(data):
    component = data["component"]
    entry = request_entry(data)
    workflow = WORKFLOWS["psi" if component == "psi" else "libraries"]
    args = ["gh", "workflow", "run", workflow, "-R", REPO, "--ref", "master",
            "-f", "publish=true", "-f", f"series={data['series']}",
            "-f", f"tag={entry['tag']}", "-f", f"revision={revision(entry)}",
            "-f", f"commit={entry['commit']}"]
    if component != "psi":
        args += ["-f", f"component={component}"]
    print(f"Resume {component} {entry['version']} ({data['series']})", flush=True)
    subprocess.run(args, check=True)


def reconcile(libs_target, psi_target):
    runs = list(source_runs())
    if any(run["status"] != "completed" for run in runs):
        print("A release source workflow is active; defer dispatch until the next pass.", flush=True)
        return
    if libs_target == psi_target:
        raise ValueError("Library and application PPA targets must be distinct")
    requests, attempts = load_queue(runs)
    now = datetime.datetime.now(datetime.timezone.utc)
    errors = []
    for series in SERIES:
        libs, psi = Archive(libs_target, series), Archive(psi_target, series)
        # At most one library dispatch per series per pass. Prefer Iris,
        # whose request also includes its locked library dependencies.
        submitted = False
        for component in ("iris", "jdns", "qca", "pqomemo", "psi"):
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
    parser.add_argument("--check-attempts", type=Path)
    parser.add_argument("--allow-retry", choices=["true", "false"], default="false")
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
        if args.check_attempts:
            data = validate_manifest(json.loads(args.check_attempts.read_text()))
            if data["component"] == "psi-plus":
                commit = request_entry(data)["commit"]
                if commit != os.environ["GITHUB_SHA"]:
                    raise ValueError("Unexpected Psi+ source commit")
                runs = [run for run in pages(f"repos/{REPO}/actions/workflows/ppa-psi-plus.yml/runs"
                        f"?branch=master&head_sha={commit}&per_page=100", "workflow_runs")
                        if run["event"] in {"workflow_dispatch", "schedule"} and run["head_sha"] == commit]
            else:
                runs = list(source_runs())
            _, attempts = load_queue(runs, receipts_only=True)
            guard_attempts(data, Archive(os.environ["PPA_TARGET"], data["series"]),
                           attempts, args.allow_retry == "true")
        else:
            reconcile(os.environ["PPA_TARGET"], os.environ["PPA_PSI_TARGET"])


if __name__ == "__main__":
    main()
