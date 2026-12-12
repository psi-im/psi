import datetime
import unittest
from unittest.mock import Mock, patch

import reconcile_ppa as r


def entry(component, version):
    return {"component": component, "source": r.PACKAGES[component][0],
            "upstream": version, "version": version + "-1~ubuntu24.04.1"}


def request(component):
    entries = [entry("jdns", "3.1.4"), entry("qca", "3.5.0"), entry("iris", "1.6.6")]
    if component != "iris":
        entries = [entry(component, "1.6~rc2")]
    return {"component": component, "series": "noble", "packages": entries}


class ReconciliationTests(unittest.TestCase):
    def setUp(self):
        self.archive = Mock(target="ppa:owner/libs")
        self.archive.active.return_value = None
        self.archive.sources.return_value = []
        self.now = datetime.datetime.now(datetime.timezone.utc)

    def test_missing_dependencies_are_actionable(self):
        self.assertTrue(r.next_action(request("iris"), self.archive, self.archive, {}, self.now))

    def test_pending_dependencies_defer_iris(self):
        self.archive.active.return_value = {"status": "Pending"}
        self.archive.ready.return_value = False
        self.assertFalse(r.next_action(request("iris"), self.archive, self.archive, {}, self.now))
        self.assertEqual(self.archive.ready.call_count, 2)

    def test_iris_resumes_after_both_dependencies_publish(self):
        self.archive.active.side_effect = [{"status": "Published"}, {"status": "Published"}, None]
        self.archive.ready.return_value = True
        self.assertTrue(r.next_action(request("iris"), self.archive, self.archive, {}, self.now))

    def test_ambiguous_upload_does_not_retry(self):
        data = request("iris")
        key = r.attempt_key(self.archive.target, "noble", data["packages"][0])
        self.assertFalse(r.next_action(data, self.archive, self.archive, {key: self.now}, self.now))
        with self.assertRaisesRegex(RuntimeError, "not visible"):
            r.next_action(data, self.archive, self.archive,
                          {key: self.now - datetime.timedelta(minutes=21)}, self.now)

    def test_release_upload_respects_receipts(self):
        data = request("iris")
        key = r.attempt_key(self.archive.target, "noble", data["packages"][0])
        with self.assertRaisesRegex(RuntimeError, "previous upload"):
            r.guard_attempts(data, self.archive, {key: self.now})
        r.guard_attempts(data, self.archive, {key: self.now}, allow_retry=True)
        self.archive.active.return_value = {"status": "Pending"}
        r.guard_attempts(data, self.archive, {key: self.now})

    def test_psi_waits_for_library_publication(self):
        with patch("reconcile_ppa.psi_dependencies_ready", return_value=False):
            self.assertFalse(r.next_action(request("psi"), self.archive, self.archive, {}, self.now))
        with patch("reconcile_ppa.psi_dependencies_ready", return_value=True):
            self.assertTrue(r.next_action(request("psi"), self.archive, self.archive, {}, self.now))

    def test_explicit_revision_is_preserved(self):
        data = request("iris")
        data["packages"][-1]["version"] = "1.6.6-2~ubuntu24.04.1"
        self.assertTrue(r.explicit(data, data["packages"][-1]))
        self.assertFalse(r.explicit(data, data["packages"][0]))
        self.assertFalse(r.newer_request(request("iris"), data))


if __name__ == "__main__":
    unittest.main()
