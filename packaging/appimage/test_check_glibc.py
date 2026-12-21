import unittest

from check_glibc import required_glibc, version_tuple

SAMPLE = """\
Version symbols section '.gnu.version' contains 3 entries:
  0:   0 (*local*)  2 (GLIBC_2.2.5) 3 (GLIBC_2.38)
Version definition section '.gnu.version_d' contains 1 entry:
  0x001c: Rev: 1  Flags: none  Index: 2  Cnt: 1  Name: GLIBC_2.39
Version needs section '.gnu.version_r' contains 2 entries:
  0x0000: Version: 1  File: libstdc++.so.6  Cnt: 1
  0x0010:   Name: GLIBCXX_3.4.30  Flags: none  Version: 4
  0x0020: Version: 1  File: libc.so.6  Cnt: 3
  0x0030:   Name: GLIBC_2.2.5  Flags: none  Version: 3
  0x0040:   Name: GLIBC_2.38  Flags: none  Version: 2
  0x0050:   Name: GLIBC_ABI_DT_RELR  Flags: none  Version: 5
"""


class GlibcAuditTest(unittest.TestCase):
    def test_only_required_glibc_versions(self):
        self.assertEqual(list(required_glibc(SAMPLE)),
                         ["GLIBC_2.2.5", "GLIBC_2.38", "GLIBC_ABI_DT_RELR"])

    def test_numeric_version_ordering(self):
        self.assertLess(version_tuple("GLIBC_2.9"), version_tuple("GLIBC_2.35"))
        self.assertGreater(version_tuple("GLIBC_2.38"), version_tuple("GLIBC_2.35"))
        self.assertIsNone(version_tuple("GLIBC_ABI_DT_RELR"))
        self.assertIsNone(version_tuple("GLIBC_PRIVATE"))


if __name__ == "__main__":
    unittest.main()
