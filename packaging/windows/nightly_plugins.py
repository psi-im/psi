"""Record the exact inputs and DLL hashes for the local Psi+ plugin build."""
import hashlib
import json
from pathlib import Path
import subprocess


def revision(directory):
    return subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=directory, text=True).strip()


def main():
    lock = json.loads(Path("dependencies.lock.json").read_text())
    plugins = json.loads(Path("nightly-plugins/dependencies.lock.json").read_text())
    qca = json.loads(Path("iris/dependencies.lock.json").read_text())["qca"]
    qt = lock["qt"]["windows_msvc_qt6"]
    if revision("nightly-plugins") != lock["plugins"]["commit"]:
        raise ValueError("Plugin source differs from the Psi lock")
    if any(plugins["qca"][key] != qca[key] for key in ("tag", "commit")) or plugins["qt"]["modern"] != qt:
        raise ValueError("Nightly plugin SDK mismatch")
    root = Path("released-plugins")
    manifest = {
        "platform": "windows-x64", "qt": qt,
        "qca_tag": qca["tag"], "qca_commit": qca["commit"],
        "plugins_commit": lock["plugins"]["commit"], "psi_api_commit": revision("."),
        "iris_commit": revision("iris"),
        "files": {p.relative_to(root).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
                  for p in sorted((root / "plugins").rglob("*.dll"))},
    }
    (root / "PLUGINS-MANIFEST.json").write_text(json.dumps(manifest, indent=2) + "\n")


if __name__ == "__main__":
    main()
