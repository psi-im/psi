#!/usr/bin/env python3
"""Create a versioned Psi source archive with submodules and locked extensions."""
import argparse
import json
from pathlib import Path
import re
import subprocess
import tarfile
import tempfile


def git(repo, *args):
    return subprocess.check_output(["git", "-C", str(repo), *args])


def revision(repo):
    return git(repo, "rev-parse", "HEAD").decode().strip()


def export_tree(repo, commit, dest, manifest, relative="."):
    if revision(repo) != commit:
        raise RuntimeError(f"{repo}: checkout does not match {commit}")
    dest.mkdir(parents=True, exist_ok=True)
    # git archive exports only committed files, never .git or local build output.
    with tempfile.TemporaryFile() as archive:
        subprocess.run(["git", "-C", str(repo), "archive", commit], stdout=archive, check=True)
        archive.seek(0)
        with tarfile.open(fileobj=archive) as contents:
            contents.extractall(dest, filter="data")
    manifest[relative] = commit
    for entry in git(repo, "ls-tree", "-r", "-z", commit).split(b"\0"):
        if not entry:
            continue
        header, name = entry.split(b"\t", 1)
        mode, kind, sha = header.decode().split()
        if mode == "160000" and kind == "commit":
            path = name.decode()
            export_tree(repo / path, sha, dest / path, manifest,
                        str(Path(relative) / path))


def fetch(repo, url, ref):
    repo.mkdir()
    subprocess.run(["git", "-C", str(repo), "init", "-q"], check=True)
    subprocess.run(["git", "-C", str(repo), "remote", "add", "origin", url], check=True)
    subprocess.run(["git", "-C", str(repo), "fetch", "--depth=1", "origin", ref], check=True)
    subprocess.run(["git", "-C", str(repo), "checkout", "--detach", "FETCH_HEAD"], check=True)
    subprocess.run(["git", "-C", str(repo), "submodule", "update", "--init", "--recursive"], check=True)
    return revision(repo)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, default=Path("."))
    parser.add_argument("--version", required=True)
    parser.add_argument("--output-dir", type=Path, default=Path("packages"))
    args = parser.parse_args()
    source = args.source.resolve()
    version = args.version
    if not re.fullmatch(r"[0-9]+\.[0-9]+(?:\.[0-9]+)?|1\.6_(?:b|rc)[0-9]+", version):
        parser.error("invalid release version")
    subprocess.run(["cmake", f"-DPSI_RELEASE_VERSION={version}", "-P",
                    str(source / "cmake/modules/psi-release-version.cmake")], check=True)
    commit = revision(source)
    lock = json.loads(git(source, "show", f"{commit}:dependencies.lock.json"))
    extensions = [
        ("external/psi-plugins", "https://github.com/psi-im/plugins.git",
         "refs/tags/" + lock["plugins"]["release_tag"]),
        ("external/psimedia", "https://github.com/psi-im/psimedia.git",
         lock["psimedia"]["commit"]),
        ("external/psi-l10n", "https://github.com/psi-im/psi-l10n.git",
         lock["translations"]["commit"]),
    ]
    output = args.output_dir.resolve()
    output.mkdir(parents=True, exist_ok=True)
    name = f"psi-{version}-all-in-one"
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        dest = work / name
        manifest = {}
        export_tree(source, commit, dest, manifest)
        for relative, url, ref in extensions:
            checkout = work / Path(relative).name
            sha = fetch(checkout, url, ref)
            if re.fullmatch(r"[0-9a-f]{40}", ref) and sha != ref:
                raise RuntimeError(f"Unexpected source revision for {url}")
            export_tree(checkout, sha, dest / relative, manifest, relative)
        (dest / "version").write_text(version + "\n", encoding="utf-8")
        (dest / "SOURCE-MANIFEST.json").write_text(
            json.dumps({"version": version, "revisions": manifest}, indent=2, sort_keys=True) + "\n",
            encoding="utf-8")
        timestamp = int(git(source, "show", "-s", "--format=%ct", commit))

        def normalized(info):
            info.uid = info.gid = 0
            info.uname = info.gname = ""
            info.mtime = timestamp
            return info

        archive = output / f"{name}.tar.xz"
        temporary = archive.with_suffix(".tmp")
        try:
            with tarfile.open(temporary, "w:xz") as tar:
                tar.add(dest, arcname=name, filter=normalized)
            temporary.replace(archive)
        finally:
            if temporary.exists():
                temporary.unlink()
    print(archive)


if __name__ == "__main__":
    main()
