import importlib.util
from pathlib import Path
import sys
import tempfile
import unittest
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "packaging/windows"))
from make_update_manifest import make_manifest, release_key, can_promote
from stage_versioned import stage_versioned


class WindowsUpdateTest(unittest.TestCase):
    def test_release_order(self):
        tags = ("1.6_b2", "1.6_rc1", "1.6_rc2", "1.6", "1.6.1", "2.0")
        self.assertEqual(sorted(tags, key=release_key), list(tags))
        for tag in ("../2.0", "1.6_rc0", "1.6_b100", "1.6_rc101", "1.6.65535"):
            with self.assertRaises(ValueError):
                release_key(tag)

    def test_staging_and_manifest(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            runtime = root / "runtime"
            runtime.mkdir()
            for file in ("psi.exe", "PsiLauncher.exe", "PsiUpdater.exe", "Qt6Core.dll",
                         "PLUGINS-MANIFEST.json", "PSIMEDIA-SOURCE.json", "gstreamer-runtime.txt"):
                (runtime / file).write_bytes(b"fixture" * 100)
            (runtime / "BUILD-INFO.txt").write_text("Psi version: 1.6_rc1\nChat rendering: Native\n")
            stage = root / "Psi"
            stage_versioned(runtime, stage, "1.6_rc1")
            self.assertEqual((stage / "current.version").read_text().strip(), "1.6_rc1")
            self.assertTrue((stage / "PsiLauncher.exe").is_file())
            self.assertTrue((stage / "versions/1.6_rc1/Psi/bin/psi.exe").is_file())
            archive = root / "psi-1.6_rc1-win10-x64.zip"
            with ZipFile(archive, "w") as zipfile:
                for path in stage.rglob("*"):
                    if path.is_file():
                        zipfile.write(path, path.relative_to(root).as_posix())
            doc = make_manifest("preview", "1.6_rc1", archive)
            package = doc["package"]
            self.assertIn(package["sha256"], package["url"])
            self.assertEqual(package["size"], archive.stat().st_size)
            self.assertFalse(can_promote(doc, doc))
            self.assertTrue(can_promote(doc, dict(doc, version="1.6", releaseTag="1.6")))
            with self.assertRaises(ValueError):
                make_manifest("stable", "1.6_rc1", archive)
            with self.assertRaises(ValueError):
                make_manifest("preview", "1.6_rc2", archive)
