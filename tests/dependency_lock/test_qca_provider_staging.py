"""Windows packages select native QCA providers without retaining stale DLLs."""
import importlib.util
from pathlib import Path
import subprocess
import tempfile
import unittest

SCRIPTS = Path(__file__).resolve().parents[2] / "packaging/windows"
MODULES = SCRIPTS.parents[1] / "cmake/modules"


def load_script(name):
    spec = importlib.util.spec_from_file_location("psi_" + name, SCRIPTS / (name + ".py"))
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def deploy(sdk, root, profile="auto"):
    proc = subprocess.run(["cmake", f"-DSDK={sdk}", f"-DROOT={root}", f"-DPROFILE={profile}",
                           "-P", str(MODULES / "windows-runtime.cmake")], text=True, capture_output=True)
    if proc.returncode:
        raise RuntimeError(proc.stdout + proc.stderr)


class QcaProviderStagingTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.directory = Path(self.tmp.name) / "path with spaces"
        self.directory.mkdir()
        self.sdk = self.directory / "sdk"
        self.stage = self.directory / "package"
        self.stage.mkdir()
        (self.sdk / "bin").mkdir(parents=True)
        (self.sdk / "bin/qca3-qt6.dll").write_bytes(b"core")
        self.plugins = self.sdk / "lib/qca3-qt6/crypto"
        self.plugins.mkdir(parents=True)

    def add(self, name, data=b"provider"):
        path = self.plugins / name
        path.write_bytes(data)
        return path

    def test_packagers_prefer_native_and_stage_both_sasl_providers(self):
        for name in ("qca-wincrypto.dll", "qca-cyrus-sasl.dll", "qca-wingss.dll", "qca-ossl.dll"):
            self.add(name, name.encode())
        for profile in ("auto", "msvc"):
            with self.subTest(profile=profile):
                for folder in (self.stage / "crypto", self.stage / "qtplugins/crypto"):
                    folder.mkdir(parents=True, exist_ok=True)
                    (folder / "libQCA3-OSSLd.DLL").write_bytes(b"stale")
                (self.stage / "qtplugins/crypto/other.dll").write_bytes(b"unrelated")
                deploy(self.sdk, self.stage, profile)
                for name in ("qca-wincrypto.dll", "qca-cyrus-sasl.dll", "qca-wingss.dll"):
                    self.assertEqual((self.stage / "qtplugins/crypto" / name).read_bytes(), name.encode())
                for folder in (self.stage / "crypto", self.stage / "qtplugins/crypto"):
                    self.assertFalse(any("ossl" in p.name.lower() for p in folder.iterdir()))
                self.assertEqual((self.stage / "qtplugins/crypto/other.dll").read_bytes(), b"unrelated")
                self.assertEqual((self.stage / "qca3-qt6.dll").read_bytes(), b"core")
        self.assertTrue((self.plugins / "qca-ossl.dll").exists())

    def test_native_sdk_does_not_need_an_openssl_provider(self):
        for name in ("qca-wincrypto.dll", "qca-cyrus-sasl.dll", "qca-wingss.dll"):
            self.add(name)
        for profile in ("auto", "msvc"):
            deploy(self.sdk, self.stage, profile)
        self.assertEqual(len(list((self.stage / "qtplugins/crypto").glob("*.dll"))), 3)

    def test_win7_requires_openssl_and_sspi_without_wincrypto(self):
        self.add("libqca-wingss.dll")
        self.add("libqca-wincrypto.dll")
        legacy = load_script("prepare_package")
        deploy(self.sdk, self.stage)
        with self.assertRaisesRegex(SystemExit, "ossl"):
            legacy.verify_legacy_providers(self.stage)
        (self.plugins / "libqca-wincrypto.dll").unlink()
        self.add("libqca-ossl.dll")
        deploy(self.sdk, self.stage)
        legacy.verify_legacy_providers(self.stage)
        (self.stage / "libqca-wincrypto.dll").touch()
        with self.assertRaisesRegex(SystemExit, "WinCrypto"):
            legacy.verify_legacy_providers(self.stage)

    def test_legacy_fallback_without_native_provider(self):
        self.add("libqca-ossl.dll", b"legacy")
        (self.stage / "crypto").mkdir()
        (self.stage / "crypto/qca-wincrypto.dll").write_bytes(b"old native")
        deploy(self.sdk, self.stage)
        self.assertEqual((self.stage / "qtplugins/crypto/libqca-ossl.dll").read_bytes(), b"legacy")
        self.assertFalse((self.stage / "crypto/qca-wincrypto.dll").exists())

    def test_qt5_native_sdk_can_contain_only_sspi_for_sasl(self):
        self.add("libqca-wincrypto.dll")
        self.add("libqca-wingss.dll")
        deploy(self.sdk, self.stage)
        self.assertTrue((self.stage / "qtplugins/crypto/libqca-wingss.dll").is_file())

    def test_msvc_requires_all_promised_providers_before_mutating_package(self):
        self.add("qca-wincrypto.dll")
        (self.stage / "crypto").mkdir()
        old = self.stage / "crypto/qca-ossl.dll"
        old.write_bytes(b"old")
        with self.assertRaisesRegex(RuntimeError, "cyrus-sasl.*wingss"):
            deploy(self.sdk, self.stage, "msvc")
        self.assertEqual(old.read_bytes(), b"old")
        self.assertFalse((self.stage / "qca3-qt6.dll").exists())

    def test_missing_crypto_provider_is_rejected(self):
        self.add("qca-wingss.dll")
        with self.assertRaisesRegex(RuntimeError, "neither"):
            deploy(self.sdk, self.stage)

    def test_legacy_profile_selects_ossl_even_with_both_providers(self):
        self.add("libqca-ossl.dll")
        self.add("libqca-wincrypto.dll")
        with self.assertRaisesRegex(RuntimeError, "wingss"):
            deploy(self.sdk, self.stage, "legacy-win7")
        self.add("libqca-wingss.dll")
        deploy(self.sdk, self.stage, "legacy-win7")
        self.assertFalse(list(self.stage.rglob("*wincrypto*")))
        self.assertTrue((self.stage / "qtplugins/crypto/libqca-ossl.dll").exists())

    def test_duplicate_provider_is_rejected(self):
        self.add("qca-wincrypto.dll")
        duplicate = self.sdk / "different-architecture/qca-wincrypto.dll"
        duplicate.parent.mkdir()
        duplicate.write_bytes(b"wrong architecture")
        with self.assertRaisesRegex(RuntimeError, "Ambiguous"):
            deploy(self.sdk, self.stage)
        self.assertFalse((self.stage / "qtplugins").exists())

    def test_provider_names_are_case_insensitive(self):
        provider = self.add("LIBQCA3-WINCRYPTO.DLL")
        deploy(self.sdk, self.stage)
        self.assertTrue((self.stage / "qtplugins/crypto" / provider.name).exists())

    def test_overlapping_source_and_package_are_rejected(self):
        self.add("qca-wincrypto.dll")
        for root in (self.sdk, self.sdk / "package", self.directory):
            with self.subTest(root=root), self.assertRaisesRegex(RuntimeError, "overlap"):
                deploy(self.sdk, root)
        self.assertTrue((self.plugins / "qca-wincrypto.dll").is_file())


if __name__ == "__main__":
    unittest.main()
