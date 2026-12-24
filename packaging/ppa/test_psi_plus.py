import unittest
from unittest.mock import Mock, patch

import psi_plus as plus
import publish_ppa as publish
import reconcile_ppa as reconcile


class NightlyTests(unittest.TestCase):
    def plan(self, count=100, commit="a", scheduled=False):
        with patch.object(plus, "git", side_effect=["false", commit * 40, str(count)]), \
                patch.object(plus, "select_version", return_value="2.1"):
            return plus.plan("1", scheduled)

    def test_version_order_and_series(self):
        old = self.plan(99, "f")
        new = self.plan()
        self.assertEqual([x["os"] for x in new["include"]], ["ubuntu-24.04", "ubuntu-26.04"])
        for before, after in zip(old["include"], new["include"]):
            self.assertTrue(publish.compare(before["version"], "lt", after["version"]))
            self.assertTrue(publish.compare("1.5.2068-0ppa1~noble1", "lt", after["version"]))
            self.assertTrue(publish.compare(after["version"], "lt", "2.1.1+git101.g0123456789ab-1"))

    def test_skip_existing_series_and_retagged_commit(self):
        for version in ("2.1+git100.gaaaaaaaaaaaa-1", "2.0+git100.gaaaaaaaaaaaa-1",
                        "2.1+git101.gbbbbbbbbbbbb-1"):
            noble, resolute = Mock(), Mock()
            noble.active.return_value = {"source_package_version": version}
            resolute.active.return_value = None
            with patch.object(plus, "Archive", side_effect=[noble, resolute]):
                self.assertEqual([x["series"] for x in self.plan(scheduled=True)["include"]], ["resolute"])
            noble.ready.assert_called_once()

    @patch.object(plus, "Archive")
    def test_iris_selection_by_release_and_publication(self, archive):
        self.assertFalse(plus.system_iris("noble", ""))
        archive.assert_not_called()
        libs = archive.return_value
        libs.active.return_value = None
        self.assertFalse(plus.system_iris("noble", "1.6.10"))
        libs.active.return_value = {"source_package_version": "1.6.10-1~ubuntu24.04.1"}
        libs.ready.return_value = False
        self.assertFalse(plus.system_iris("noble", "1.6.10"))
        libs.ready.return_value = True
        self.assertTrue(plus.system_iris("noble", "1.6.10"))
        self.assertFalse(plus.system_iris("noble", "1.6.9"))
        archive.assert_called_with("ppa:psi-plus/libs", "noble")

    def test_manifest_binds_sha_and_separates_stable(self):
        info = self.plan()
        version = info["include"][0]["version"]
        entry = dict(component="psi-plus", source="psi-plus", commit=info["commit"],
                     upstream=info["upstream"], version=version,
                     changes=f"psi-plus/psi-plus_{version}_source.changes")
        data = dict(component="psi-plus", packages=[entry], series="noble",
                    dependencies={"jdns": "3.1.4", "qca": "3.5.3"})
        publish.validate_manifest(data)
        self.assertTrue(reconcile.psi_dependencies_ready(data, Mock()))
        for field, value in (("source", "psi"), ("component", "psi"), ("commit", "b" * 40)):
            with self.assertRaises(ValueError):
                publish.validate_manifest(dict(data, packages=[dict(entry, **{field: value})]))
        with self.assertRaises(ValueError):
            reconcile.psi_dependencies_ready(dict(data, component="psi"), Mock())
