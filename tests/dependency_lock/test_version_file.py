"""Exercise the real CMake version resolver without Qt or a source checkout."""
from pathlib import Path
import subprocess
import io
import tarfile
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
MODULE = ROOT / "cmake/modules/get-version.cmake"

# Assembled Psi+ snapshots ship generated .version files and intentionally omit
# the tracked .archive-version template together with its .gitattributes rule.
# Keep canonical fixtures so these tests also run in such source trees.
ARCHIVE_VERSION_TEMPLATE = (
    "$Format:%(describe:tags=true,abbrev=0,match=[0-9]*.[0-9]*,"
    "exclude=*[!0-9._brc]*)$\n")
GITATTRIBUTES = "/.archive-version export-subst\n"


def tracked_metadata(name, fallback):
    """Return tracked version metadata, or a canonical fixture when absent."""
    path = ROOT / name
    return path.read_bytes() if path.is_file() else fallback.encode()


class VersionFileTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.source = self.root / "source"
        self.source.mkdir()

    def resolve(self, expected, *args, production=False):
        script = self.root / "resolve.cmake"
        script.write_text(
            'cmake_minimum_required(VERSION 3.10)\n'
            f'set(PROJECT_SOURCE_DIR "{self.source.as_posix()}")\n'
            f'set(PRODUCTION {"ON" if production else "OFF"})\n'
            f'include("{MODULE.as_posix()}")\n'
            f'if(NOT PSI_VERSION STREQUAL "{expected}")\n'
            '  message(FATAL_ERROR "Unexpected version: ${PSI_VERSION}")\n'
            'endif()\n')
        return subprocess.run(["cmake", *args, "-P", str(script)], check=True,
                       capture_output=True, text=True)

    def git(self, *args):
        subprocess.run(["git", *args], cwd=self.source, check=True, capture_output=True)

    def test_archive_has_exact_version_with_or_without_production(self):
        (self.source / ".archive-version").write_text("1.6_rc2\n")
        self.resolve("1.6_rc2", "-DCMAKE_DISABLE_FIND_PACKAGE_Git=TRUE")
        self.resolve("1.6_rc2", production=True)
        self.resolve("2.0", "-DPSI_VERSION=2.0")

    def test_version_file_takes_priority_over_git(self):
        self.git("init", "-q")
        self.git("config", "user.name", "Test")
        self.git("config", "user.email", "test@example.invalid")
        self.git("commit", "--allow-empty", "-qm", "Initial")
        self.git("tag", "1.6_b2")
        self.git("commit", "--allow-empty", "-qm", "RC")
        self.git("tag", "1.6_rc1")
        self.git("commit", "--allow-empty", "-qm", "SDK")
        self.git("tag", "windows-sdk-msvc-qt6-v11")
        self.git("tag", "2.0-invalid")
        (self.source / ".archive-version").write_text("1.6_rc2\n")
        self.resolve("1.6_rc2")
        (self.source / ".archive-version").write_bytes(
            tracked_metadata(".archive-version", ARCHIVE_VERSION_TEMPLATE))
        self.resolve("1.6_rc1", production=True)

    def test_obsolete_version_files_are_not_tracked(self):
        obsolete = ("version", "psi_version")
        inside_work_tree = subprocess.run(
            ["git", "rev-parse", "--is-inside-work-tree"], cwd=ROOT,
            capture_output=True, text=True).returncode == 0
        if inside_work_tree:
            tracked = subprocess.check_output(
                ["git", "ls-files", "--", *obsolete], cwd=ROOT, text=True)
            self.assertEqual(tracked.strip(), "")
        else:
            # Source exports have no index, so the files must not exist at all.
            for name in obsolete:
                self.assertFalse((ROOT / name).exists(), name)
        archive_version = ROOT / ".archive-version"
        if archive_version.is_file():
            self.assertTrue(archive_version.read_text().startswith("$Format:"))

    def test_git_archive_expands_version_without_git(self):
        self.git("init", "-q")
        self.git("config", "user.name", "Test")
        self.git("config", "user.email", "test@example.invalid")
        (self.source / ".gitattributes").write_bytes(
            tracked_metadata(".gitattributes", GITATTRIBUTES))
        (self.source / ".archive-version").write_bytes(
            tracked_metadata(".archive-version", ARCHIVE_VERSION_TEMPLATE))
        self.git("add", ".")
        self.git("commit", "-qm", "Template")
        self.git("tag", "1.6_rc1")
        self.git("commit", "--allow-empty", "-qm", "SDK")
        self.git("tag", "windows-sdk-msvc-qt6-v11")
        self.git("tag", "2.0-invalid")
        self.assertTrue((self.source / ".archive-version").read_text().startswith("$Format:"))
        self.resolve("1.6_rc1", production=True)
        archive_data = subprocess.check_output(
            ["git", "archive", "HEAD", ".archive-version"], cwd=self.source)
        with tarfile.open(fileobj=io.BytesIO(archive_data)) as archive:
            metadata = archive.extractfile(".archive-version").read()
        self.assertEqual(metadata, b"1.6_rc1\n")
        self.source = self.root / "export"
        self.source.mkdir()
        (self.source / ".archive-version").write_bytes(metadata)
        self.resolve("1.6_rc1", "-DCMAKE_DISABLE_FIND_PACKAGE_Git=TRUE")

    def test_missing_version_without_git_uses_development_fallback(self):
        result = self.resolve("1.5.99", "-DCMAKE_DISABLE_FIND_PACKAGE_Git=TRUE")
        self.assertIn("development fallback", result.stderr)
        with self.assertRaises(subprocess.CalledProcessError) as error:
            self.resolve("1.5.99", "-DCMAKE_DISABLE_FIND_PACKAGE_Git=TRUE",
                         production=True)
        self.assertIn("Cannot determine Psi version", error.exception.stderr)

    def test_shallow_clone_without_reachable_tag(self):
        self.git("init", "-q")
        self.git("config", "user.name", "Test")
        self.git("config", "user.email", "test@example.invalid")
        (self.source / ".archive-version").write_bytes(
            tracked_metadata(".archive-version", ARCHIVE_VERSION_TEMPLATE))
        self.git("add", ".")
        self.git("commit", "-qm", "Release")
        self.git("tag", "1.6_rc1")
        self.git("commit", "--allow-empty", "-qm", "Development")
        shallow = self.root / "shallow"
        subprocess.run(["git", "clone", "--depth=1", "--no-tags",
                        self.source.as_uri(), str(shallow)], check=True,
                       capture_output=True)
        self.source = shallow
        revision = subprocess.check_output(
            ["git", "rev-parse", "--short", "HEAD"], cwd=shallow,
            text=True).strip()
        result = self.resolve(f"1.5.99 (git: {revision})")
        self.assertIn("development fallback", result.stderr)
        with self.assertRaises(subprocess.CalledProcessError):
            self.resolve("1.5.99", production=True)
        self.assertEqual(subprocess.check_output(
            ["git", "rev-parse", "--is-shallow-repository"], cwd=shallow,
            text=True).strip(), "true")
        (shallow / ".version").write_text("1.6_rc2\n")
        self.resolve("1.6_rc2", production=True)
        self.resolve("2.0", "-DPSI_VERSION=2.0", production=True)

    def test_shallow_clone_at_release_tag(self):
        self.git("init", "-q")
        self.git("config", "user.name", "Test")
        self.git("config", "user.email", "test@example.invalid")
        self.git("commit", "--allow-empty", "-qm", "Release")
        self.git("tag", "1.6_rc1")
        shallow = self.root / "tagged"
        subprocess.run(["git", "clone", "--depth=1", "--branch", "1.6_rc1",
                        self.source.as_uri(), str(shallow)], check=True,
                       capture_output=True)
        self.source = shallow
        self.resolve("1.6_rc1", production=True)
