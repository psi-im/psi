import unittest
import json
import tempfile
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
    def test_failed_lookup_never_means_missing(self):
        with patch("publish_ppa.urlopen", side_effect=p.HTTPError(p.API, 503, "busy", {}, None)) as get, \
                patch("publish_ppa.time.sleep") as sleep:
            with self.assertRaises(p.HTTPError):
                p.Archive.get(p.API)
            self.assertEqual(get.call_count, 3)
            self.assertEqual(sleep.call_count, 2)

    def test_psi_debian_release_order(self):
        self.assertTrue(p.compare("1.6~rc2", "gt", "1.6~rc1"))
        self.assertTrue(p.compare("1.6", "gt", "1.6~rc2"))
        self.assertTrue(p.compare("1.6~rc2", "gt", "1.5+dfsg1"))
        with tempfile.TemporaryDirectory() as root:
            directory = Path(root)
            (directory / "psi").mkdir()
            version = "1.6~rc2-1~ubuntu24.04.1"
            changes = f"psi/psi_{version}_source.changes"
            (directory / changes).touch()
            entry = dict(component="psi", source="psi", upstream="1.6~rc2",
                         version=version, changes=changes)
            data = dict(component="psi", series="noble", packages=[entry])
            (directory / "manifest.json").write_text(json.dumps(data))
            self.assertEqual(p.read_manifest(directory), data)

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
        self.assertFalse(p.binaries_ready(source(), [build("amd64")], binaries, {"dev", "runtime"}))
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

    def test_one_pass_does_not_wait_for_binaries(self):
        data = {"component": "iris", "packages": [
            {"component": "jdns"}, {"component": "qca"}, {"component": "iris"}]}
        with patch("publish_ppa.upload_if_needed") as upload, \
             patch("publish_ppa.entry_ready", side_effect=[True, False]) as ready, \
             patch("publish_ppa.time.sleep") as sleep:
            self.assertFalse(p.advance(Mock(), data, Path("."), "fingerprint", "gpg"))
            self.assertEqual(upload.call_count, 2)
            self.assertEqual(ready.call_count, 2)
            sleep.assert_not_called()

    def test_retry_only_first_file_server_error(self):
        archive = Mock(target="ppa:owner/archive")
        changes = Path("qca/qca3_3.5.0-1_source.changes")
        failure = Mock(returncode=1, stdout="Uploading to ppa (via ftp to ppa.launchpad.net):\n  Uploading qca3_3.5.0-1.dsc: 550 Requested action not taken: internal server error\n")
        success = Mock(returncode=0, stdout="Successfully uploaded packages.")
        with patch("publish_ppa.subprocess.run", side_effect=[failure, success]) as run, patch("publish_ppa.time.sleep") as sleep:
            p.upload_signed(archive, changes)
            self.assertEqual(run.call_count, 2)
            sleep.assert_called_once_with(30)

    def test_no_retry_after_partial_upload(self):
        archive = Mock(target="ppa:owner/archive")
        changes = Path("qca/qca3_3.5.0-1_source.changes")
        failure = Mock(returncode=1, stdout="  Uploading qca3_3.5.0-1.dsc: done.\n  Uploading qca3_3.5.0.orig.tar.gz: 550 Requested action not taken: internal server error\n")
        with patch("publish_ppa.subprocess.run", return_value=failure) as run, patch("publish_ppa.time.sleep") as sleep:
            with self.assertRaisesRegex(RuntimeError, "check Launchpad"):
                p.upload_signed(archive, changes)
            run.assert_called_once()
            sleep.assert_not_called()

    def test_historical_version_is_not_reused(self):
        archive = Mock()
        archive.active.return_value = None
        archive.sources.return_value = [source(status="Deleted")]
        with self.assertRaisesRegex(RuntimeError, "version already used"):
            p.upload_if_needed(archive, {"source": "qca3", "upstream": "3.5.0", "version": "3.5.0-1"},
                               Path("."), "fingerprint", "gpg", False)


if __name__ == "__main__":
    unittest.main()
