import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class LinuxBuildProfileTest(unittest.TestCase):
    def run_profile(self, iris, source, build, prefix, *flags):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            log = root / "cmake.jsonl"
            fake = root / "cmake"
            fake.write_text(
                "#!/usr/bin/env python3\n"
                "import json, os, sys\n"
                "with open(os.environ['CMAKE_CALLS'], 'a') as out:\n"
                "    print(json.dumps(sys.argv[1:]), file=out)\n"
            )
            fake.chmod(0o755)
            env = dict(os.environ, PATH=f"{root}:{os.environ['PATH']}",
                       IRIS_BUNDLED=iris, CMAKE_CALLS=str(log))
            subprocess.run(["bash", str(ROOT / ".github/scripts/build-linux-qt6.sh"),
                            source, build, prefix, *flags], env=env, check=True)
            calls = [json.loads(line) for line in log.read_text().splitlines()]
        self.assertEqual(len(calls), 2)
        self.assertEqual(calls[1], ["--build", build, "--parallel", "4"])
        self.assertEqual(calls[0][:6], ["-S", source, "-B", build, "-G", "Ninja"])
        self.assertIn(f"-DCMAKE_PREFIX_PATH={prefix}", calls[0])
        for flag in ("-DUSE_QT6=ON", "-DQT_DEFAULT_MAJOR_VERSION=6",
                     f"-DBUNDLED_IRIS={iris}", "-DIRIS_BUNDLED_QCA=OFF",
                     "-DIRIS_SYSTEM_QCA=3", "-DIRIS_BUNDLED_USRSCTP=OFF",
                     "-DIRIS_BUNDLED_OMEMO_C=OFF", "-DCMAKE_BUILD_TYPE=Release"):
            self.assertIn(flag, calls[0])
        self.assertEqual(calls[0][-len(flags):], list(flags))

    def test_basic_profile(self):
        self.run_profile("OFF", ".", "build", "/tmp/iris-sdk",
                         "-DENABLE_PLUGINS=OFF", "-DBUILD_TESTING=ON")

    def test_appimage_profile_preserves_paths_and_arguments(self):
        self.run_profile("ON", "/tmp/source archive", "build-appimage",
                         "/tmp/qca sdk;/tmp/iris;/tmp/keychain",
                         "-DENABLE_PLUGINS=ON", "-DBUILD_TESTING=OFF",
                         "-DPSI_VERSION=2.0", "-DUSE_CPACK=ON")
