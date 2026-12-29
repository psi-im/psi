"""Exercise real deployment targets with a small SDK and stand-in host tools."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest

MODULES = Path(__file__).resolve().parents[2] / "cmake/modules"


@unittest.skipUnless(os.name == "posix", "The fake host tools use a POSIX shell")
class DeploymentTests(unittest.TestCase):
    def exercise(self, profile, bits, generator):
        with tempfile.TemporaryDirectory(prefix="Psi runtime ") as directory:
            source = Path(directory)
            stage = source / "stage dir"
            build = source / "build dir"
            qt = source / "Qt root"
            sdk = source / "runtime SDK"
            for sub in ("win32", "packaging/windows", "Qt root/bin", "runtime SDK/bin", "runtime SDK/crypto"):
                (source / sub).mkdir(parents=True)
            (source / "win32/qt.conf").write_text("[Paths]")
            (sdk / "bin/core.dll").touch()
            for provider in ("ossl", "wincrypto", "cyrus-sasl", "wingss"):
                (sdk / f"crypto/qca-{provider}.dll").touch()
            msvc = profile == "msvc"
            tool = qt / "bin" / ("windeployqt" if msvc else "windeployqt-qt5")
            tool.write_text('#!/bin/sh\nprintf "%s\\n" "$@" > "$0.args"\n')
            tool.chmod(0o755)
            audit = "prepare_package_msvc.py" if msvc else "prepare_package.py"
            (source / "packaging/windows" / audit).write_text(
                'from pathlib import Path\nimport sys\nPath(sys.argv[sys.argv.index("--report")+1]).write_text(str(sys.argv))')
            (source / "psi.exe").touch()
            (source / "CMakeLists.txt").write_text(f"""
cmake_minimum_required(VERSION 3.10)
project(psi NONE)
set(CMAKE_MODULE_PATH "{MODULES.as_posix()}")
set(WIN32 ON)
set(MSVC {int(msvc)})
set(CMAKE_SIZEOF_VOID_P {bits // 8})
set(QT_DEFAULT_MAJOR_VERSION {6 if msvc else 5})
add_executable(psi IMPORTED)
set_target_properties(psi PROPERTIES IMPORTED_LOCATION "${{PROJECT_SOURCE_DIR}}/psi.exe")
install(FILES psi.exe DESTINATION .)
include(win32-prepare-deps)
""")
            def run(*args):
                result = subprocess.run(["cmake", *args], capture_output=True, text=True)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

            run("-S", source, "-B", build, "-G", generator, f"-DCMAKE_INSTALL_PREFIX={stage}",
                f"-DPSI_WINDOWS_RUNTIME_SDK={sdk}", f"-DPSI_WINDOWS_QT_ROOT={qt}",
                f"-DPSI_WINDOWS_PROFILE={profile}")
            run("--install", build)
            for _ in range(2):
                run("--build", build, "--target", "windeploy")
                self.assertTrue((stage / "core.dll").exists())
                self.assertTrue((stage / "qt.conf").exists())
                args = Path(str(tool) + ".args").read_text().splitlines()
                for flag, directory in (("--dir", stage), ("--libdir", stage), ("--plugindir", stage / "qtplugins")):
                    self.assertEqual(args[args.index(flag) + 1], str(directory))
                self.assertEqual(args[-1], str(stage / "psi.exe"))
                self.assertEqual("--no-angle" in args, not msvc)
                self.assertEqual("--translationdir" in args, msvc)
                report = (build / "dependencies.txt").read_text()
                if not msvc:
                    self.assertIn("x64" if bits == 64 else "x86", report)

    def test_profiles(self):
        for profile, bits, generator in (("msvc", 64, "Ninja"), ("legacy-win7", 64, "Ninja"),
                                         ("legacy-win7", 32, "Unix Makefiles")):
            with self.subTest(profile=profile, bits=bits):
                self.exercise(profile, bits, generator)
