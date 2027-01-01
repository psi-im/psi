# SPDX-License-Identifier: GPL-2.0-or-later
import hashlib
import importlib.util
import io
import json
from pathlib import Path
import tarfile
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("pqomemo", ROOT / ".github/scripts/pqomemo.py")
sdk = importlib.util.module_from_spec(spec)
spec.loader.exec_module(sdk)


class PQOmemoTests(unittest.TestCase):
    def test_platforms(self):
        pinned = json.loads((ROOT / "dependencies.lock.json").read_text())["pqomemo_sdks"]
        self.assertEqual(set(pinned["targets"]), {"linux-x64", "mingw-x86", "mingw-x64",
                                                 "msvc-x64", "macos-arm64", "macos-x86_64"})
        for entry in pinned["targets"].values():
            self.assertRegex(entry["sha256"], "^[0-9a-f]{64}$")
        for builder in (".github/scripts/build-linux-qt6.sh", "mac/cross/build.sh",
                        "packaging/windows/build_profile.sh", "packaging/windows/build_profile_msvc.ps1",
                        "packaging/ppa/psi/debian/rules"):
            self.assertIn("-DPSI_REQUIRE_PQOMEMO=ON", (ROOT / builder).read_text())

    def test_archive(self):
        with tempfile.TemporaryDirectory(prefix="PQ SDK ") as tmp:
            archive = Path(tmp) / "sdk.tar.gz"
            dest = Path(tmp) / "prefix"
            with tarfile.open(archive, "w:gz") as t:
                for name in ("LICENSE", "include/pqomemo.h", "lib/libpqomemo.a",
                             "lib/cmake/PQOmemo/PQOmemoConfig.cmake", "../unwanted"):
                    info = tarfile.TarInfo("./" + name)
                    info.size = 1
                    t.addfile(info, io.BytesIO(b"x"))
            with self.assertRaises(ValueError):
                sdk.extract(archive, dest, "0" * 64, False)
            self.assertFalse(dest.exists())
            sdk.extract(archive, dest, hashlib.sha256(archive.read_bytes()).hexdigest(), False)
            self.assertTrue((dest / "include/pqomemo.h").is_file())
            self.assertFalse((Path(tmp) / "unwanted").exists())

    def test_version_drift(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(sdk.subprocess, "run") as run:
            root = Path(tmp)
            (root / "iris").mkdir()
            (root / "dependencies.lock.json").write_text('{"pqomemo_sdks":{"tag":"v0.1.0","commit":"a"}}')
            (root / "iris/dependencies.lock.json").write_text('{"pqomemo":{"tag":"v0.1.0","commit":"b"}}')
            with self.assertRaises(ValueError):
                sdk.install("linux-x64", root)
            run.assert_not_called()

    def test_packaged_binary(self):
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / "Psi"
            ui = b"PQ-OMEMO devices"
            method = b"This message is encrypted with PQ-OMEMO."
            for data in (ui, method, b""):
                binary.write_bytes(data)
                with self.assertRaises(ValueError):
                    sdk.verify(binary)
            binary.write_bytes(ui + b"\0" + method.decode().encode("utf-16le"))
            sdk.verify(binary)
