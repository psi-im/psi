"""Exercise version selection using a real, isolated Git graph."""
import importlib.util
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location(
    "appimage_build_version", ROOT / ".github/scripts/appimage-build-version.py")
version = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(version)


class AppImageBuildVersionTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.repo = temp.name
        self.git("init", "-q")
        self.git("config", "user.name", "Test")
        self.git("config", "user.email", "test@example.invalid")
        self.commit("initial")

    def git(self, *args):
        return subprocess.check_output(["git", *args], cwd=self.repo, text=True).strip()

    def commit(self, message):
        self.git("commit", "-q", "--allow-empty", "-m", message)
        return self.git("rev-parse", "HEAD")

    def test_nearest_reachable_application_tag(self):
        self.git("tag", "1.6_b2")
        self.commit("rc")
        self.git("tag", "1.6_rc1")
        self.commit("sdk")
        self.git("tag", "windows-sdk-msvc-qt6-v11")
        self.git("tag", "2.0-invalid")
        source = self.commit("PR source")
        self.commit("future release")
        self.git("tag", "1.6_rc2")
        self.assertEqual(version.select_version(source, self.repo), "1.6_rc1")
        self.assertEqual(version.select_version("HEAD", self.repo), "1.6_rc2")

    def test_committed_file_takes_priority(self):
        self.git("tag", "1.6_b2")
        (Path(self.repo) / "psi_version").write_text("1.6_rc2\n")
        self.git("add", "psi_version")
        source = self.commit("version file")
        (Path(self.repo) / "psi_version").write_text("2.0\n")
        self.assertEqual(version.select_version(source, self.repo), "1.6_rc2")

    def test_no_release_tag_is_an_error(self):
        self.git("tag", "windows-sdk-msys2-qt5-v10")
        with self.assertRaisesRegex(ValueError, "No supported application release tag"):
            version.select_version("HEAD", self.repo)

    def test_workflow_uses_selector_for_pull_requests(self):
        workflow = (ROOT / ".github/workflows/appimage.yml").read_text()
        self.assertIn('version=$(python3 .github/scripts/appimage-build-version.py "$source_sha")', workflow)
        self.assertNotIn("version=1.6_b2", workflow)
