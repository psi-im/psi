#!/usr/bin/env python3
"""Plan and build unsigned Psi+ source packages from one pinned Git snapshot."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

from publish_ppa import Archive, PACKAGES, compare, validate_manifest

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "source"))
from release_version import select_version

SERIES = {"noble": "24.04", "resolute": "26.04"}
TARGET = "ppa:psi-plus/ppa"


def git(*args):
    return subprocess.check_output(["git", *args], text=True).strip()


def plan(revision, scheduled):
    if git("rev-parse", "--is-shallow-repository") != "false":
        raise ValueError("Psi+ requires full Git history")
    commit = git("rev-parse", "HEAD")
    base = select_version(commit)
    upstream = f"{base}+git{git('rev-list', '--count', 'HEAD')}.g{commit[:12]}"
    matrix = []
    for series, ubuntu in SERIES.items():
        version = f"{upstream}-{revision}~ubuntu{ubuntu}.1"
        if scheduled:
            archive = Archive(TARGET, series)
            existing = archive.active("psi-plus", "0")
            if existing and (compare(existing["source_package_version"], "ge", version)
                             or f".g{commit[:12]}-" in existing["source_package_version"]):
                archive.ready(existing, {"psi-plus"})
                continue
        matrix.append(dict(series=series, os="ubuntu-" + ubuntu, version=version))
    return dict(commit=commit, base=base, upstream=upstream, include=matrix)


def iris_release():
    # Use the same exact-gitlink resolver as the other Linux builders.
    env = dict(os.environ, GITHUB_OUTPUT="", GITHUB_ENV="")
    values = subprocess.check_output(
        [sys.executable, ".github/scripts/resolve-dependencies.py", "--resolve-iris-release"],
        text=True, env=env)
    return dict(line.split("=", 1) for line in values.splitlines())["IRIS_RELEASE_TAG"].removeprefix("v")


def system_iris(series, release):
    if not release:
        return False
    libs = Archive("ppa:psi-plus/libs", series)
    source = libs.active("iris", release)
    return bool(source and source["source_package_version"].split("-")[0] == release
                and libs.ready(source, PACKAGES["iris"][1]))


def build(archive, info, item, output, release):
    series, version = item["series"], item["version"]
    base, upstream, commit = info["base"], info["upstream"], info["commit"]
    output = output.resolve()
    dest = output / "psi-plus"
    dest.mkdir(parents=True)
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        orig = work / f"psi-plus_{upstream}.orig.tar.xz"
        shutil.copyfile(archive, orig)
        subprocess.run(["tar", "-xJf", orig, "-C", work], check=True)
        src = work / f"psi-{base}-all-in-one"
        revisions = json.loads((src / "SOURCE-MANIFEST.json").read_text())["revisions"]
        lock = json.loads((src / "dependencies.lock.json").read_text())
        if revisions["."] != commit or any(revisions[path] != lock[name]["commit"] for path, name in
                [("plugins", "plugins"), ("plugins/generic/psimedia", "psimedia"), ("translations", "translations")]):
            raise ValueError("Snapshot differs from the locked source revisions")
        snapshot = (src / ".version").read_text().strip()
        match = re.fullmatch(re.escape(base) + r"\.([0-9]+) \([0-9-]+, ([a-f0-9]{7,40})\)", snapshot)
        if not match or not commit.startswith(match[2]):
            raise ValueError("Invalid Psi+ snapshot metadata")
        deps = json.loads((src / "iris/dependencies.lock.json").read_text())
        versions = {name: deps[name]["tag"].removeprefix("v") for name in ("jdns", "qca")}
        if not all(re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", v) for v in versions.values()):
            raise ValueError("Invalid library version")
        debian = src / "debian"
        shutil.copytree(HERE / "psi/debian", debian)
        control = (HERE / "psi-plus.control").read_text()
        if system_iris(series, release):
            versions["iris"] = release
            print(f"{series}: system Iris {release}", flush=True)
            control = control.replace("@IRIS_DEP@", f"libiris-qt6-dev (>= {release}),")
        else:
            print(f"{series}: bundled Iris {revisions['iris']}", flush=True)
            if "pqomemo" in deps:
                version_pq = deps["pqomemo"]["tag"].removeprefix("v")
                if not re.fullmatch(r"0\.[0-9]+\.[0-9]+", version_pq):
                    raise ValueError("Invalid PQOmemo version")
                versions["pqomemo"] = version_pq
                control = control.replace("@IRIS_DEP@", f"libpqomemo-dev (>= {version_pq}),")
                (debian / "enable-pqomemo").touch()
            else:
                control = control.replace("@IRIS_DEP@ ", "")
            (debian / "bundled-iris").write_text(revisions["iris"] + "\n")
        for name, value in versions.items():
            control = control.replace("@" + name.upper() + "@", value)
        (debian / "control").write_text(control)
        with (debian / "copyright").open("ab") as out:
            out.write(b"\n" + (src / "COPYING").read_bytes())
        date = git("show", "-s", "--format=%cD", commit)
        (debian / "changelog").write_text(
            f"psi-plus ({version}) {series}; urgency=medium\n\n"
            f"  * Build Psi+ {snapshot} with Iris {revisions['iris']}.\n\n"
            f" -- Psi maintainers <rion4ik@gmail.com>  {date}\n")
        # Fresh git archive with no build output. Never require binary dependencies here.
        subprocess.run(["dpkg-buildpackage", "-S", "-nc", "-sa", "-us", "-uc", "-d"], cwd=src, check=True)
        stem = f"psi-plus_{version}"
        for file in [orig, *(work / (stem + ext) for ext in
                            (".dsc", ".debian.tar.xz", "_source.changes", "_source.buildinfo"))]:
            shutil.move(file, dest / file.name)
        entry = dict(component="psi-plus", source="psi-plus", tag=snapshot.split()[0], commit=commit,
                     upstream=upstream, version=version, changes=f"psi-plus/{stem}_source.changes")
        manifest = validate_manifest(dict(component="psi-plus", series=series, dependencies=versions,
                                          packages=[entry]), output)
        (output / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
        with (output / "SHA256SUMS.txt").open("w") as out:
            for file in sorted([*dest.iterdir(), output / "manifest.json"]):
                with file.open("rb") as stream:
                    digest = hashlib.file_digest(stream, "sha256").hexdigest()
                out.write(f"{digest}  {file.relative_to(output)}\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--scheduled", action="store_true")
    parser.add_argument("--revision", default="1")
    args = parser.parse_args()
    if not re.fullmatch("[1-9][0-9]*", args.revision):
        parser.error("invalid Debian revision")
    info = plan(args.revision, args.scheduled)
    with open(os.environ["GITHUB_OUTPUT"], "a") as output:
        print("matrix=" + json.dumps({"include": info["include"]}), file=output)
        print("build=" + str(bool(info["include"])).lower(), file=output)
    if not info["include"]:
        return
    subprocess.run(["git", "submodule", "update", "--init", "--recursive", "--depth=1"], check=True)
    with tempfile.TemporaryDirectory() as tmp:
        subprocess.run([sys.executable, HERE.parent / "source/create_archive.py", "--snapshot",
                        "--output-dir", tmp], check=True)
        archive = Path(tmp) / f"psi-{info['base']}-all-in-one.tar.xz"
        release = iris_release()
        for item in info["include"]:
            build(archive, info, item, Path("sources") / item["series"], release)


if __name__ == "__main__":
    main()
