# SPDX-License-Identifier: GPL-2.0-or-later
import hashlib
import importlib.util
import io
import json
from pathlib import Path
import subprocess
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

    def test_configure(self):
        with tempfile.TemporaryDirectory(prefix="PQ probe ") as tmp:
            src = Path(tmp)
            (src / "CMakeLists.txt").write_text("""
cmake_minimum_required(VERSION 3.19)
project(probe NONE)
option(ENABLE_OMEMO "Native OMEMO" ON)
option(BUNDLED_IRIS "Use bundled Iris" ON)
include("${MODULE}")
option(IRIS_ENABLE_PQOMEMO "Iris default" OFF)
if(IRIS_ENABLE_PQOMEMO)
    find_package(PQOmemo CONFIG REQUIRED)
    find_package(OpenSSL 3 REQUIRED COMPONENTS Crypto)
endif()
file(WRITE "${CMAKE_BINARY_DIR}/result" "${IRIS_ENABLE_PQOMEMO}")
""")
            (src / "FindOpenSSL.cmake").write_text(
                "set(OPENSSL_FOUND TRUE)\nif(NOT TARGET OpenSSL::Crypto)\n"
                "  add_library(OpenSSL::Crypto INTERFACE IMPORTED)\nendif()\n")
            module = ROOT / "cmake/modules/psi-pqomemo.cmake"

            def configure(name, expected, *options):
                build = src / name
                proc = subprocess.run(["cmake", "-S", str(src), "-B", str(build),
                                       f"-DMODULE={module}", f"-DCMAKE_MODULE_PATH={src}",
                                       f"-DPQOmemo_DIR={src}", *options],
                                      stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
                if expected is None:
                    self.assertNotEqual(proc.returncode, 0, proc.stdout)
                    self.assertIn("PQ-OMEMO required", proc.stdout)
                else:
                    self.assertEqual(proc.returncode, 0, proc.stdout)
                    self.assertEqual((build / "result").read_text(), expected)

            configure("auto", "OFF", "-DCMAKE_DISABLE_FIND_PACKAGE_PQOmemo=ON")
            (src / "PQOmemoConfig.cmake").write_text(
                "if(NOT TARGET PQOmemo::PQOmemo)\n"
                "  add_library(PQOmemo::PQOmemo INTERFACE IMPORTED)\nendif()\n")
            configure("auto", "ON", "-DCMAKE_DISABLE_FIND_PACKAGE_PQOmemo=OFF")
            configure("auto", "OFF", "-DENABLE_PQOMEMO=OFF")
            configure("no-crypto", "OFF", "-DCMAKE_DISABLE_FIND_PACKAGE_OpenSSL=ON")
            configure("no-omemo", "OFF", "-DENABLE_OMEMO=OFF")
            configure("explicit", "OFF", "-DIRIS_ENABLE_PQOMEMO=OFF")
            configure("required", "ON", "-DPSI_REQUIRE_PQOMEMO=ON")
            configure("conflict", None, "-DPSI_REQUIRE_PQOMEMO=ON", "-DENABLE_PQOMEMO=OFF")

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
