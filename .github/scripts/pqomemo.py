"""Install a pinned static SDK before offline builds or inspect a target without running it."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import tarfile
import tempfile


def install(platform, root=Path(".")):
    sdk = json.loads((root / "dependencies.lock.json").read_text())["pqomemo_sdks"]
    iris = json.loads((root / "iris/dependencies.lock.json").read_text())["pqomemo"]
    if (iris["tag"], iris["commit"]) != (sdk["tag"], sdk["commit"]):
        raise ValueError("PQOmemo version mismatch between Psi and Iris")
    tag = sdk["tag"]
    entry = sdk["targets"][platform]
    target = entry["target"]
    if not re.fullmatch(r"v0\.\d+\.\d+", tag) or not re.fullmatch(r"[a-z0-9_-]+", target):
        raise ValueError("Invalid PQOmemo release or target")
    url = f"https://github.com/psi-im/pqomemo/releases/download/{tag}/pqomemo-{target}.tar.gz"
    with tempfile.TemporaryDirectory() as tmp:
        archive = Path(tmp) / "sdk.tar.gz"
        subprocess.run(["curl", "-fLsS", "--retry", "3", "--proto", "=https", "-o", str(archive), url], check=True)
        extract(archive, root / "pqomemo-sdk", entry["sha256"], target.endswith("-msvc"))
    print(f"Installed PQOmemo {tag} for {target}")


def extract(archive, dest, digest, msvc):
    if hashlib.sha256(archive.read_bytes()).hexdigest() != digest:
        raise ValueError("PQOmemo SDK checksum mismatch")
    library = "lib/pqomemo.lib" if msvc else "lib/libpqomemo.a"
    with tarfile.open(archive, "r:gz") as package:
        for name in ("LICENSE", "include/pqomemo.h", "lib/cmake/PQOmemo/PQOmemoConfig.cmake", library):
            member = package.getmember("./" + name)
            if not member.isfile() or member.size == 0:
                raise ValueError(f"Missing SDK file {name}")
            out = dest / name
            out.parent.mkdir(parents=True, exist_ok=True)
            with package.extractfile(member) as source, out.open("wb") as stream:
                shutil.copyfileobj(source, stream)


def verify(binary):
    # Both literals live in code paths used at runtime. The first is in Psi,
    # the second is emitted by bundled Iris when constructing encrypted messages.
    data = binary.read_bytes()
    for marker in (b"PQ-OMEMO devices", b"This message is encrypted with PQ-OMEMO."):
        if marker not in data and marker.decode().encode("utf-16le") not in data:
            raise ValueError(f"{binary}: missing PQ-OMEMO marker {marker!r}")
    print(f"Verified PQ-OMEMO in {binary}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    action = parser.add_mutually_exclusive_group(required=True)
    action.add_argument("--install")
    action.add_argument("--verify", type=Path)
    args = parser.parse_args()
    if args.install:
        install(args.install)
    else:
        verify(args.verify)
