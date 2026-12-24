"""Release metadata structural checks; no network dependency."""
from pathlib import Path
import unittest
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[2]
RDF = "{http://www.w3.org/1999/02/22-rdf-syntax-ns#}"
XMPP = "{https://linkmauve.fr/ns/xmpp-doap#}"


class ReleaseMetadataTest(unittest.TestCase):
    def test_doap_protocol_entries_unique_and_structured(self):
        root = ET.parse(ROOT / "psi.doap").getroot()
        self.assertEqual(root.tag, RDF + "RDF")
        entries = root.findall(".//" + XMPP + "SupportedXep")
        urls = []
        for entry in entries:
            url = entry.find(XMPP + "xep").attrib[RDF + "resource"]
            self.assertRegex(url, r"^https://xmpp\.org/extensions/xep-\d{4}\.html$")
            urls.append(url)
            # XEP-0453 §4.2 defines all six support statuses.
            self.assertIn(entry.findtext(XMPP + "status"),
                          {"complete", "partial", "planned", "deprecated", "removed", "wontfix"})
        self.assertEqual(len(urls), len(set(urls)))
        for number in (301, 358, 373, 374, 384, 420, 428, 447, 448, 454, 461, 490):
            self.assertIn(f"https://xmpp.org/extensions/xep-{number:04d}.html", urls)

    def test_appstream_published_beta(self):
        root = ET.parse(ROOT / "linux/psi.appdata.xml").getroot()
        self.assertEqual(root.tag, "component")
        beta = root.find("./releases/release[@version='1.6_b2']")
        self.assertIsNotNone(beta)
        self.assertEqual(beta.attrib["type"], "development")
        self.assertEqual(beta.attrib["date"], "2026-12-04")

    def test_rc_notes_available(self):
        self.assertTrue((ROOT / "docs/release-notes/1.6_rc1.md").read_text(
            encoding="utf-8").startswith("# Psi 1.6 RC1"))

    def test_21_upgrade_notes(self):
        notes = (ROOT / "docs/release-notes/2.1.md").read_text(encoding="utf-8")
        self.assertTrue(notes.startswith("# Psi 2.1\n"))
        self.assertIn("schema 0.7", notes)
        self.assertIn("back up", notes)
