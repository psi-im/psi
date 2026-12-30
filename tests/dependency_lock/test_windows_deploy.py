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

    def test_production_prefix_with_and_without_windeployqt(self):
        for mxe, generator, layout in (("ON", "Unix Makefiles", "qca3-qt5"),
                                       ("ON", "Unix Makefiles", "Qca3-qt5"),
                                       ("ON", "Ninja", "qca3-qt5"),
                                       ("OFF", "Ninja", "qca3-qt5")):
            with self.subTest(mxe=mxe, generator=generator, layout=layout):
                self.exercise_local_qt5(mxe, generator, layout)

    def test_mxe_provider_selection(self):
        for arch in ("i686", "x86_64"):
            with self.subTest(arch=arch):
                self.exercise_local_qt5("ON", "Unix Makefiles", "qca3-qt5", arch)

    def exercise_local_qt5(self, mxe, generator, layout, profile_arch=None):
        with tempfile.TemporaryDirectory(prefix="Local Psi ") as directory:
            source = Path(directory)
            # MXE installs QCA under the target prefix and Qt under its qt5 subdirectory.
            prefix = source / f"{profile_arch or 'x86_64'}-w64-mingw32.shared"
            qt = prefix / "qt5"
            plugins = prefix / "lib" / layout / "crypto"
            plugins.mkdir(parents=True)
            (qt / "bin").mkdir(parents=True)
            (prefix / "bin").mkdir()
            qt_config = qt / "lib/cmake/Qt5"
            qt_config.mkdir(parents=True)
            (qt_config / "Qt5Config.cmake").touch()
            (qt / "bin/Qt5Core.dll").touch()
            core = prefix / "bin/libqca3-qt5.dll"
            core.touch()
            qca_config = prefix / "lib/cmake/Qca3-qt5"
            qca_config.mkdir(parents=True)
            (qca_config / "Qca3-qt5Config.cmake").write_text(f"""
add_library(Qca3::Qca SHARED IMPORTED)
set_target_properties(Qca3::Qca PROPERTIES IMPORTED_CONFIGURATIONS RELEASE IMPORTED_LOCATION_RELEASE "{core}")
""")
            (plugins / "libqca-ossl.dll").touch()
            (plugins / "libqca-wingss.dll").touch()
            (source / "win32").mkdir()
            (source / "win32/qt.conf").touch()
            (source / "psi.exe").touch()
            tool = qt / "bin/windeployqt-qt5"
            tool.write_text('#!/bin/sh\nprintf "%s\\n" "$@" > "$0.args"\n')
            tool.chmod(0o755)
            (source / "CMakeLists.txt").write_text(f"""
cmake_minimum_required(VERSION 3.10)
project(psi NONE)
set(CMAKE_MODULE_PATH "{MODULES.as_posix()}")
set(WIN32 ON)
set(CMAKE_SHARED_LIBRARY_PREFIX lib)
set(QT_DEFAULT_MAJOR_VERSION 5)
set(CMAKE_SIZEOF_VOID_P {4 if profile_arch == 'i686' else 8})
set(QT_MOC_EXECUTABLE "{qt}/bin/moc.exe")
find_package(Qca3-qt5 CONFIG REQUIRED)
add_executable(psi IMPORTED)
set_target_properties(psi PROPERTIES IMPORTED_LOCATION "${{PROJECT_SOURCE_DIR}}/psi.exe")
install(FILES psi.exe DESTINATION .)
include(psi-cmake-functions)
include(win32-prepare-deps)
""")
            build = source / "build"
            stage = source / "stage"
            subprocess.run(["cmake", "-S", source, "-B", build, "-G", generator,
                            f"-DCMAKE_PREFIX_PATH={prefix}", f"-DCMAKE_INSTALL_PREFIX={stage}",
                            f"-DQt5_DIR={qt_config}", f"-DQca3-qt5_DIR={qca_config}",
                            "-DCMAKE_BUILD_TYPE=Release", "-DIRIS_BUNDLED_QCA=OFF",
                            "-DPRODUCTION=ON", f"-DUSE_MXE={mxe}"], check=True)
            subprocess.run(["cmake", "--build", build, "--target", "install"], check=True)
            target = "install-deps" if mxe == "ON" else "windeploy"
            subprocess.run(["cmake", "--build", build, "--target", target], check=True)
            self.assertTrue((stage / "libqca3-qt5.dll").exists())
            for name in ("ossl", "wingss"):
                self.assertTrue((stage / f"qtplugins/crypto/libqca-{name}.dll").exists())
            if mxe == "ON":
                self.assertTrue((stage / "Qt5Core.dll").exists())
                self.assertFalse(Path(str(tool) + ".args").exists())
            else:
                args = Path(str(tool) + ".args").read_text().splitlines()
                self.assertEqual(args[args.index("--dir") + 1], str(stage))
            if profile_arch:
                (plugins / "libqca-wincrypto.dll").touch()
                (plugins / "libqca-gnupg.dll").touch()
                crypto = stage / "qtplugins/crypto"
                default = "ossl" if profile_arch == "i686" else "wincrypto"
                for profile, primary in (("", default), ("legacy-win7", "ossl"), ("modern", "wincrypto")):
                    subprocess.run(["cmake", "-S", source, "-B", build, f"-DPSI_WINDOWS_PROFILE={profile}"],
                                   check=True)
                    subprocess.run(["cmake", "--build", build, "--target", "install-deps"], check=True)
                    self.assertEqual({file.name for file in crypto.glob("*.dll")},
                                     {f"libqca-{primary}.dll", "libqca-wingss.dll", "libqca-gnupg.dll"})

                # An incomplete legacy installation must not erase the working deployment.
                (plugins / "libqca-ossl.dll").unlink()
                subprocess.run(["cmake", "-S", source, "-B", build, "-DPSI_WINDOWS_PROFILE=legacy-win7"],
                               check=True)
                result = subprocess.run(["cmake", "--build", build, "--target", "install-deps"],
                                        text=True, capture_output=True)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn("ossl", result.stderr)
                self.assertTrue((crypto / "libqca-wincrypto.dll").exists())

    def test_local_qca_discovery(self):
        # A local windeploy build need not have a CI runtime SDK, or even
        # have the QCA installation on CMAKE_PREFIX_PATH.
        layouts = {
            "package": "lib/qca3-qt6/crypto",
            "legacy-case": "lib/Qca3-qt6/crypto",
            "qt-plugins": "plugins/qca3-qt6/crypto",
            "qt-lib": "lib/qca3-qt6/crypto",
        }
        for layout, subdir in layouts.items():
            with self.subTest(layout=layout), tempfile.TemporaryDirectory(prefix="Psi local ") as directory:
                source = Path(directory)
                qt, build, stage = source / "Qt tree", source / "build", source / "install"
                qca = qt if layout.startswith("qt-") else source / "QCA tree"
                plugins = qca / subdir
                plugins.mkdir(parents=True)
                (plugins / "libqca-wincrypto.dll").write_text("provider")
                (plugins / "libqca-wingss.dll").touch()
                (qt / "bin").mkdir(parents=True)
                (qt / "Qt6Config.cmake").touch()
                (qt / "bin/Qt6Core.dll").touch()
                (qca / "bin").mkdir(exist_ok=True)
                core = qca / "bin/libqca3-qt6.dll"
                core.write_text("selected")
                if layout == "package":
                    # The selected QCA must win over a second copy in Qt.
                    (qt / "bin" / core.name).write_text("other")
                    (qt / "plugins/crypto").mkdir(parents=True)
                    (qt / "plugins/crypto/libqca-wincrypto.dll").write_text("other")
                (source / "win32").mkdir()
                (source / "win32/qt.conf").touch()
                (source / "psi.exe").touch()
                tool = qt / "bin/windeployqt"
                tool.write_text("#!/bin/sh\nexit 0\n")
                tool.chmod(0o755)
                (source / "CMakeLists.txt").write_text(f"""
cmake_minimum_required(VERSION 3.10)
project(psi NONE)
set(CMAKE_MODULE_PATH "{MODULES.as_posix()}")
set(WIN32 ON)
set(CMAKE_SHARED_LIBRARY_PREFIX lib)
set(QT_DEFAULT_MAJOR_VERSION 6)
set(Qt6_DIR "{qt}")
add_library(Qt6::Core SHARED IMPORTED)
set_target_properties(Qt6::Core PROPERTIES IMPORTED_LOCATION "{qt}/bin/Qt6Core.dll")
add_library(Qca3::Qca SHARED IMPORTED)
add_executable(psi IMPORTED)
set_target_properties(psi PROPERTIES IMPORTED_LOCATION "${{PROJECT_SOURCE_DIR}}/psi.exe")
install(FILES psi.exe DESTINATION .)
include(psi-cmake-functions)
if("{layout}" STREQUAL "package")
    set_target_properties(Qca3::Qca PROPERTIES IMPORTED_CONFIGURATIONS RELEASE IMPORTED_LOCATION_RELEASE "{core}")
elseif("{layout}" STREQUAL "legacy-case")
    set(Qca_DIR "{qca}/")
endif()
include(win32-prepare-deps)
""")
                subprocess.run(["cmake", "-S", source, "-B", build, "-G", "Unix Makefiles",
                                f"-DCMAKE_INSTALL_PREFIX={stage}", "-DPRODUCTION=ON"], check=True)
                for target in ("install", "install-deps", "windeploy"):
                    subprocess.run(["cmake", "--build", build, "--target", target], check=True)
                crypto = stage / "qtplugins/crypto"
                self.assertEqual((crypto / "libqca-wincrypto.dll").read_text(), "provider")
                self.assertTrue((crypto / "libqca-wingss.dll").exists())
                self.assertEqual((stage / core.name).read_text(), "selected")

    def test_profiles(self):
        for profile, bits, generator in (("msvc", 64, "Ninja"), ("legacy-win7", 64, "Ninja"),
                                         ("legacy-win7", 32, "Unix Makefiles")):
            with self.subTest(profile=profile, bits=bits):
                self.exercise(profile, bits, generator)
