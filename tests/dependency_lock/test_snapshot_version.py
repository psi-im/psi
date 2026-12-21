"""Version detection and snapshot generation without Qt or network access."""
import pathlib
import subprocess
import tempfile
import unittest

MODULE = pathlib.Path(__file__).resolve().parents[2] / "cmake/modules/get-version.cmake"


class SnapshotVersionTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = pathlib.Path(self.temp.name)
        self.upstream = self.root / "upstream"
        self.snapshot = self.root / "snapshot"
        self.upstream.mkdir()
        self.snapshot.mkdir()
        self.git("init", "-q")
        self.git("config", "user.name", "Test")
        self.git("config", "user.email", "test@example.invalid")
        self.commit("initial")
        (self.snapshot / "generate-single-repo.sh").touch()
        self.harness = self.root / "check.cmake"
        self.harness.write_text(
            'cmake_minimum_required(VERSION 3.10)\n'
            'set(PSI_COMPILATION_DATE "2026-01-01")\n'
            f'include("{MODULE.as_posix()}")\n'
            'if(NOT APP_VERSION STREQUAL EXPECTED)\n'
            '  message(FATAL_ERROR "APP_VERSION: ${APP_VERSION}, expected ${EXPECTED}")\n'
            'endif()\n'
            'if(DEFINED EXPECTED_DISPLAY AND NOT PSI_VERSION STREQUAL EXPECTED_DISPLAY)\n'
            '  message(FATAL_ERROR "PSI_VERSION: ${PSI_VERSION}, expected ${EXPECTED_DISPLAY}")\n'
            'endif()\n'
            'if(DEFINED EXPECTED_REVISION AND NOT PSI_REVISION STREQUAL EXPECTED_REVISION)\n'
            '  message(FATAL_ERROR "PSI_REVISION: ${PSI_REVISION}, expected ${EXPECTED_REVISION}")\n'
            'endif()\n'
        )

    def git(self, *args):
        return subprocess.check_output(["git", "-C", str(self.upstream), *args], text=True).strip()

    def commit(self, message):
        self.git("commit", "-q", "--allow-empty", "-m", message)

    def cmake(self, script, **variables):
        return subprocess.run(
            ["cmake", *[f"-D{k}={v}" for k, v in variables.items()], "-P", str(script)],
            capture_output=True, text=True,
        )

    def assert_ok(self, result):
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def check(self, source, expected, **variables):
        self.assert_ok(self.cmake(self.harness, PROJECT_SOURCE_DIR=source,
                                 EXPECTED=expected, **variables))

    def test_shared_generator_and_snapshot(self):
        for tag in ("1.6_rc1", "1.6", "2.0", "2.1", "3.0"):
            with self.subTest(tag=tag):
                self.git("tag", tag)
                self.commit("after " + tag)
                self.git("tag", "windows-sdk-" + tag)
                self.commit("second after " + tag)
                expected = tag + ".2"
                version_file = self.snapshot / ".version"
                self.assert_ok(self.cmake(MODULE, PROJECT_SOURCE_DIR=self.upstream,
                                          PSI_SNAPSHOT_VERSION_OUTPUT=version_file))
                revision = self.git("rev-parse", "--short", "HEAD")
                date = self.git("show", "-s", "--date=short", "--format=%cd", "HEAD")
                display = f"{expected} ({date}, {revision})"
                self.assertEqual(version_file.read_text().strip(), display)
                self.assertFalse((self.snapshot / ".version-revision").exists())
                self.check(self.upstream, tag, PRODUCTION="ON", EXPECTED_DISPLAY=tag)
                self.check(self.upstream, expected, PSI_PLUS="ON", PRODUCTION="ON")
                self.check(self.snapshot, expected, PSI_PLUS="ON", PRODUCTION="ON",
                           EXPECTED_DISPLAY=display,
                           EXPECTED_REVISION=revision)

    def test_metadata_is_authoritative(self):
        (self.snapshot / ".archive-version").write_text("1.6_rc1\n")
        (self.snapshot / ".version").write_text("2.1.42\n")
        self.check(self.snapshot, "2.1.42", PSI_PLUS="ON", EXPECTED_DISPLAY="2.1.42")
        self.check(self.snapshot, "3.0.17", PSI_PLUS="ON", PSI_VERSION="3.0.17",
                   EXPECTED_DISPLAY="3.0.17")

    def test_display_suffix_is_preserved(self):
        for version, suffix in (
            ("1.6_rc1.7", " (2026-12-12, 53894c2c)"),
            ("2.0.42", " custom nightly build"),
            ("2.1.17", "  extra  spaces"),
        ):
            with self.subTest(version=version):
                display = version + suffix
                (self.snapshot / ".version").write_text(display + "\n")
                self.check(self.snapshot, version, PSI_PLUS="ON", EXPECTED_DISPLAY=display)
        (self.upstream / ".version").write_text("2.0 custom release\n")
        self.check(self.upstream, "2.0", EXPECTED_DISPLAY="2.0 custom release")

    def test_utf8_bom_at_file_start(self):
        display = "1.6_rc1.7 (2026-12-12, 53894c2c)"
        (self.snapshot / ".version").write_bytes(("\ufeff" + display + "\r\n").encode("utf-8"))
        self.check(self.snapshot, "1.6_rc1.7", PSI_PLUS="ON", EXPECTED_DISPLAY=display,
                   EXPECTED_REVISION="53894c2c")
        display = "2.0 custom\ufeffsuffix"
        (self.upstream / ".version").write_bytes(("\ufeff" + display + "\r\n").encode("utf-8"))
        self.check(self.upstream, "2.0", EXPECTED_DISPLAY=display)

    def test_embedded_or_repeated_bom_is_not_removed(self):
        for value in ("2.\ufeff0", "\ufeff\ufeff2.0", " \ufeff2.0"):
            with self.subTest(value=value):
                (self.snapshot / ".version").write_bytes((value + "\n").encode("utf-8"))
                result = self.cmake(self.harness, PROJECT_SOURCE_DIR=self.snapshot, PSI_PLUS="ON")
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("Invalid Psi version in .version", result.stderr)

    def test_legacy_rolling_metadata(self):
        for version in ("1.6_b2.17", "1.6_rc1.42", "1.6.1.42"):
            (self.snapshot / ".version").write_text(version + "\n")
            self.check(self.snapshot, version, PSI_PLUS="ON")

    def test_missing_or_invalid_metadata(self):
        for version in (None, "", "2.0_rc1.42", "windows-sdk-2.0", "2.0.1bad suffix", "2.0.1\nsecond line"):
            if version is not None:
                (self.snapshot / ".version").write_text(version)
            result = self.cmake(self.harness, PROJECT_SOURCE_DIR=self.snapshot, PSI_PLUS="ON")
            self.assertNotEqual(result.returncode, 0)
            self.assertIn(".version", result.stderr)

    def test_release_metadata_stays_strict(self):
        (self.upstream / ".version").write_text("1.6_rc1.42\n")
        result = self.cmake(self.harness, PROJECT_SOURCE_DIR=self.upstream)
        self.assertNotEqual(result.returncode, 0)

    def test_generator_requires_tag(self):
        result = self.cmake(MODULE, PROJECT_SOURCE_DIR=self.upstream,
                            PSI_SNAPSHOT_VERSION_OUTPUT=self.snapshot / ".version")
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse((self.snapshot / ".version").exists())
