import unittest
from unittest.mock import Mock, patch
from pathlib import Path
import publish_ppa as p


def source(version="3.5.0-1~ubuntu24.04.1", status="Published"):
    return {"source_package_version": version, "status": status, "self_link": "source"}


def build(arch, state="Successfully built"):
    return {"arch_tag": arch, "buildstate": state, "web_link": "build-log"}


def binary(name, arch, status="Published", version="3.5.0-1~ubuntu24.04.1"):
    return {"binary_package_name": name, "source_package_version": version, "status": status,
            "distro_arch_series_link": f"https://api.launchpad.net/1.0/ubuntu/noble/{arch}"}


class PublishingTests(unittest.TestCase):
    def test_newest_active_version(self):
        records = [source("3.4.1-1"), source("3.6.0-1", "Deleted"),
                   source("3.5.0-1"), source("3.5.1-1", "Pending")]
        self.assertEqual(p.best_source(records, "3.5.0")["source_package_version"], "3.5.1-1")
        self.assertIsNone(p.best_source(records, "3.6.0"))

    def test_all_architectures_and_published_binaries_required(self):
        builds = [build("amd64"), build("arm64")]
        binaries = [binary("dev", "amd64"), binary("runtime", "amd64"),
                    binary("dev", "arm64"), binary("runtime", "arm64", "Pending")]
        self.assertFalse(p.binaries_ready(source(), builds, binaries, {"dev", "runtime"}))
        binaries[-1]["status"] = "Published"
        self.assertTrue(p.binaries_ready(source(), builds, binaries, {"dev", "runtime"}))
        self.assertFalse(p.binaries_ready(source(status="Pending"), builds, binaries, {"dev", "runtime"}))
        self.assertFalse(p.binaries_ready(source(), [], binaries, {"dev", "runtime"}))
        self.assertFalse(p.binaries_ready(source(), [build("amd64", "Currently building")], binaries, {"dev"}))

    def test_failed_build_stops(self):
        with self.assertRaisesRegex(RuntimeError, "Failed to build"):
            p.binaries_ready(source(), [build("amd64", "Failed to build")], [], {"dev"})

    def test_existing_pending_source_not_reuploaded(self):
        archive = Mock()
        archive.active.return_value = source(status="Pending")
        with patch("publish_ppa.subprocess.run") as run:
            p.upload_if_needed(archive, {"source": "qca3", "upstream": "3.5.0", "version": "3.5.0-1"},
                               Path("."), "fingerprint", "gpg", False)
            run.assert_not_called()

    def test_historical_version_is_not_reused(self):
        archive = Mock()
        archive.active.return_value = None
        archive.sources.return_value = [source(status="Deleted")]
        with self.assertRaisesRegex(RuntimeError, "version already used"):
            p.upload_if_needed(archive, {"source": "qca3", "upstream": "3.5.0", "version": "3.5.0-1"},
                               Path("."), "fingerprint", "gpg", False)


if __name__ == "__main__":
    unittest.main()
