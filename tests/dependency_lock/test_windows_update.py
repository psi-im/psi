from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "packaging/windows"))
from make_update_manifest import make_manifest, release_key, can_promote
from stage_versioned import stage_versioned


class WindowsUpdateTest(unittest.TestCase):
    def test_nightly_staging_and_channel_isolation(self):
        commit = "a" * 40
        identity = f"12345-{commit}"
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            runtime = root / "runtime"
            runtime.mkdir()
            for name in ("psi-plus.exe", "PsiLauncher.exe", "PsiUpdater.exe", "Qt6Core.dll",
                         "PLUGINS-MANIFEST.json", "PSIMEDIA-SOURCE.json", "gstreamer-runtime.txt"):
                (runtime / name).write_bytes(b"fixture" * 100)
            (runtime / "BUILD-INFO.txt").write_text(f"Psi+ revision: {commit}\nChat rendering: Native\n")
            stage = root / "Psi+"
            with self.assertRaises(ValueError):
                stage_versioned(runtime, stage, "2.1")
            stage_versioned(runtime, stage, identity)
            archive = root / "nightly.zip"
            with ZipFile(archive, "w") as z:
                for path in stage.rglob("*"):
                    if path.is_file():
                        z.write(path, path.relative_to(root).as_posix())
            doc = make_manifest(identity, archive, commit)
            self.assertEqual(doc["channel"], "nightly")
            self.assertEqual(doc["commit"], commit)
            self.assertIn(f"/updates-nightly/psi-plus-{identity}-", doc["package"]["url"])
            with self.assertRaises(ValueError):
                make_manifest(identity, archive, "b" * 40)
            with self.assertRaises(ValueError):
                make_manifest("2.1", archive)

    def test_release_order(self):
        tags = ("2.0", "2.0.1", "2.1", "3.0")
        self.assertEqual(sorted(reversed(tags), key=release_key), list(tags))
        self.assertEqual(release_key("2.0"), release_key("2.0.0"))
        for tag in ("../2.0", "1.6", "1.6_rc1", "1.6_b2", "2.0_rc1", "2.0_b1", "2.0.65536", "2.01", "2.0.0.1"):
            with self.assertRaises(ValueError):
                release_key(tag)

    def test_update_signing_preflight(self):
        script = ROOT / ".github/scripts/check-windows-update-signing.sh"
        public = ROOT / "packaging/windows/keys/update-public.pem"
        subprocess.run(["openssl", "rsa", "-pubin", "-in", str(public), "-noout"], check=True)
        subprocess.run(["openssl", "pkey", "-pubin", "-in", str(public), "-pubcheck", "-noout"], check=True)
        # Exercise the actual release helper in an isolated repository layout.
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            helper = root / ".github/scripts/check-windows-update-signing.sh"
            pin = root / "packaging/windows/keys/update-public.pem"
            helper.parent.mkdir(parents=True)
            pin.parent.mkdir(parents=True)
            shutil.copyfile(script, helper)
            shutil.copyfile(public, pin)
            private = root / "test-private.pem"
            subprocess.run(["openssl", "genpkey", "-algorithm", "RSA",
                            "-pkeyopt", "rsa_keygen_bits:2048", "-out", str(private)],
                           check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            env = os.environ.copy()
            env.pop("PSI_UPDATE_SIGNING_PRIVATE_KEY_PEM", None)
            def run(version, secret=None):
                config = dict(env, VERSION=version)
                if secret is not None:
                    config["PSI_UPDATE_SIGNING_PRIVATE_KEY_PEM"] = secret
                return subprocess.run(["bash", str(helper)], env=config, capture_output=True, text=True)
            self.assertEqual(run("1.6_rc3").returncode, 0)
            self.assertEqual(run("2.0_rc1").returncode, 0)
            self.assertNotEqual(run("2.0").returncode, 0)
            secret = private.read_text()
            self.assertNotEqual(run("2.0", secret).returncode, 0)
            subprocess.run(["openssl", "pkey", "-in", str(private), "-pubout", "-out", str(pin)],
                           check=True)
            valid = run("2.0", secret)
            self.assertEqual(valid.returncode, 0, valid.stderr)
            self.assertIn("Stable update signing key matches", valid.stdout)
            self.assertNotEqual(run("2.0", "invalid key").returncode, 0)

    def test_staging_and_manifest(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            runtime = root / "runtime"
            runtime.mkdir()
            for file in ("psi.exe", "PsiLauncher.exe", "PsiUpdater.exe", "Qt6Core.dll",
                         "PLUGINS-MANIFEST.json", "PSIMEDIA-SOURCE.json", "gstreamer-runtime.txt"):
                (runtime / file).write_bytes(b"fixture" * 100)
            (runtime / "BUILD-INFO.txt").write_text("Psi version: 2.0\nChat rendering: Native\n")
            stage = root / "Psi"
            stage_versioned(runtime, stage, "2.0")
            self.assertEqual((stage / "current.version").read_text().strip(), "2.0")
            self.assertTrue((stage / "PsiLauncher.exe").is_file())
            self.assertTrue((stage / "versions/2.0/Psi/bin/psi.exe").is_file())
            archive = root / "psi-2.0-win10-x64.zip"
            with ZipFile(archive, "w") as zipfile:
                for path in stage.rglob("*"):
                    if path.is_file():
                        zipfile.write(path, path.relative_to(root).as_posix())
            doc = make_manifest("2.0", archive)
            self.assertEqual(doc["channel"], "stable")
            package = doc["package"]
            self.assertIn(package["sha256"], package["url"])
            self.assertEqual(package["size"], archive.stat().st_size)
            self.assertFalse(can_promote(doc, doc))
            self.assertFalse(can_promote(doc, dict(doc, version="2.0.0", releaseTag="2.0.0")))
            self.assertFalse(can_promote(dict(doc, version="2.1", releaseTag="2.1"), doc))
            self.assertTrue(can_promote(doc, dict(doc, version="2.1", releaseTag="2.1")))
            with self.assertRaises(ValueError):
                make_manifest("1.6_rc1", archive)
            with self.assertRaises(ValueError):
                make_manifest("2.1", archive)

    def test_historical_install_is_not_an_update(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            runtime = root / "runtime"
            runtime.mkdir()
            for file in ("psi.exe", "PsiLauncher.exe", "PsiUpdater.exe", "Qt6Core.dll", "BUILD-INFO.txt"):
                (runtime / file).write_bytes(b"fixture")
            with self.assertRaises(ValueError):
                stage_versioned(runtime, root / "Psi", "../2.0")
            stage_versioned(runtime, root / "Psi", "1.6_b2")
            self.assertTrue((root / "Psi/versions/1.6_b2/Psi/bin/psi.exe").is_file())
            with self.assertRaises(ValueError):
                release_key("1.6_b2")
