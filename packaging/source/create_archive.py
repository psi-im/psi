#!/usr/bin/env python3
"""Create a versioned Psi source archive with submodules and locked extensions."""
import argparse
import json
from pathlib import Path
import re
import shutil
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


def write_version_file(dest, version):
    # Stamp the same metadata as git archive. An explicit release candidate
    # may not have a tag yet. Historical revisions retain their original file.
    version_file = dest / '.archive-version'
    if not version_file.exists() and (dest / 'version').exists():
        version_file = dest / 'version'
    version_file.write_text(version + '\n', encoding='utf-8')


def main():
    from release_version import select_version

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, default=Path("."))
    parser.add_argument("--version", help="Version to stamp (defaults to the nearest reachable release tag)")
    parser.add_argument("--output-dir", type=Path, default=Path("packages"))
    parser.add_argument("--snapshot", action="store_true", help="Stamp Psi+ rolling metadata from full Git history")
    args = parser.parse_args()
    if args.snapshot and args.version:
        parser.error("a rolling build must derive its version from Git")
    source = args.source.resolve()
    commit = revision(source)
    version = args.version or select_version(commit, cwd=source)
    if not re.fullmatch(r"[0-9]+\.[0-9]+(?:\.[0-9]+)?|1\.6_(?:b|rc)[0-9]+", version):
        parser.error("invalid release version")
    subprocess.run(["cmake", f"-DPSI_RELEASE_VERSION={version}", "-P",
                    str(Path(__file__).resolve().parents[2] / "cmake/modules/psi-release-version.cmake")], check=True)
    lock = json.loads(git(source, "show", f"{commit}:dependencies.lock.json"))
    extensions = [
        ("plugins", "https://github.com/psi-im/plugins.git",
         lock["plugins"]["commit"]),
        ("plugins/generic/psimedia", "https://github.com/psi-im/psimedia.git",
         lock["psimedia"]["commit"]),
        ("translations", "https://github.com/psi-im/psi-l10n.git",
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
            checkout = work / ("checkout-" + Path(relative).name)
            sha = fetch(checkout, url, ref)
            if re.fullmatch(r"[0-9a-f]{40}", ref) and sha != ref:
                raise RuntimeError(f"Unexpected source revision for {url}")
            if relative == "plugins":
                # Preserve the historic merged layout and Psi-owned API.
                exported = work / "plugins-export"
                export_tree(checkout, sha, exported, manifest, relative)
                for item in sorted(exported.rglob("*")):
                    target = dest / relative / item.relative_to(exported)
                    if item.is_dir() and not item.is_symlink():
                        target.mkdir(parents=True, exist_ok=True)
                    elif target.exists() or target.is_symlink():
                        raise RuntimeError(f"Plugins source would overwrite Psi file: {target}")
                    else:
                        shutil.copy2(item, target, follow_symlinks=False)
                plugin_lock = json.loads((exported / "dependencies.lock.json").read_text())
                iris_lock = json.loads((dest / "iris/dependencies.lock.json").read_text())
                if plugin_lock["qca"]["commit"] != iris_lock["qca"]["commit"]:
                    raise RuntimeError("Plugins and Iris require different QCA revisions")
            elif relative == "translations":
                exported = work / "translations-export"
                export_tree(checkout, sha, exported, manifest, relative)
                shutil.copytree(exported / "translations", dest / relative)
                for filename in ("AUTHORS", "COPYING", "README"):
                    shutil.copy2(exported / filename, dest / relative / filename)
            else:
                export_tree(checkout, sha, dest / relative, manifest, relative)
        write_version_file(dest, version)
        if args.snapshot:
            if git(source, "rev-parse", "--is-shallow-repository").strip() != b"false":
                raise ValueError("Psi+ requires complete Git history")
            subprocess.run(["cmake", f"-DPROJECT_SOURCE_DIR={source}",
                            f"-DPSI_SNAPSHOT_VERSION_OUTPUT={dest / '.version'}",
                            "-P", str(source / "cmake/modules/get-version.cmake")], check=True)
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
