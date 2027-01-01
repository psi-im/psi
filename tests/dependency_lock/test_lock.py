"""Regression tests for Psi's dependency lock and CI integration."""
import importlib.util
import json
import re
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch


ROOT = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location(
    "psi_dependency_resolver", ROOT / ".github/scripts/resolve-dependencies.py")
resolver = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(resolver)


class DependencyLockTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.lock = json.loads((ROOT / "dependencies.lock.json").read_text())
        (self.root / "dependencies.lock.json").write_text(json.dumps(self.lock))

    def with_iris(self, tag="v3.1.2", minimum="3.0.10"):
        iris_dir = self.root / "iris"
        iris_dir.mkdir()
        (iris_dir / "dependencies.lock.json").write_text(json.dumps({
            "qca": {
                "tag": tag,
                "commit": "c" * 40,
                "minimum_version": minimum,
            }
        }))

    def test_resolves_windows_and_psimedia_without_iris_checkout(self):
        values = resolver.read_dependencies(self.root)
        self.assertEqual(values["PSIMEDIA_SRTP_REF"], self.lock["psimedia"]["commit"])
        self.assertEqual(values["QTKEYCHAIN_COMMIT"], self.lock["qtkeychain"]["commit"])
        self.assertEqual(values["MSVC_QT6_SDK_TAG"], self.lock["windows_sdks"]["msvc_qt6"]["tag"])
        self.assertNotIn("QCA_TAG", values)
        self.assertNotIn("IRIS_RELEASE_TAG", values)
        self.assertEqual(values["PLUGINS_RELEASE_TAG"], self.lock["plugins"]["release_tag"])
        self.assertEqual(values["PLUGINS_REF"], self.lock["plugins"]["commit"])

    def test_x86_sdk_has_a_separate_safe_asset_name(self):
        sdk = self.lock["windows_sdks"]["msys2_qt5"]
        values = resolver.read_dependencies(self.root)
        self.assertEqual(values["MSYS2_QT5_SDK_ARCHIVE_X86"], sdk["archive_x86"])
        for name in (sdk["archive"], "../outside.zip"):
            sdk["archive_x86"] = name
            (self.root / "dependencies.lock.json").write_text(json.dumps(self.lock))
            with self.assertRaises(ValueError):
                resolver.read_dependencies(self.root)

    def test_qca_comes_only_from_the_pinned_iris(self):
        self.assertNotIn("qca", self.lock)
        self.with_iris()
        values = resolver.read_dependencies(self.root, require_iris=True)
        self.assertEqual(values["QCA_TAG"], "v3.1.2")
        self.assertEqual(values["QCA_COMMIT"], "c" * 40)
        self.assertEqual(values["QCA_MIN_VERSION"], "3.0.10")

    def test_rejects_missing_iris_and_older_qca_than_minimum(self):
        with self.assertRaises(ValueError):
            resolver.read_dependencies(self.root, require_iris=True)
        self.with_iris(tag="v3.0.9")
        with self.assertRaises(ValueError):
            resolver.read_dependencies(self.root, require_iris=True)

    def test_rejects_bad_revision_and_archive_path(self):
        self.lock["psimedia"]["commit"] = "master"
        (self.root / "dependencies.lock.json").write_text(json.dumps(self.lock))
        with self.assertRaises(ValueError):
            resolver.read_dependencies(self.root)
        self.lock["psimedia"]["commit"] = "b" * 40
        self.lock["windows_sdks"]["msys2_qt5"]["archive"] = "../exploit.zip"
        (self.root / "dependencies.lock.json").write_text(json.dumps(self.lock))
        with self.assertRaises(ValueError):
            resolver.read_dependencies(self.root)

    def test_plugins_source_commit_and_binary_release_are_independent(self):
        self.assertEqual(set(self.lock["plugins"]), {"commit", "release_tag"})
        for tag in ("", None, "../1.6", "1.6^{commit}"):
            with self.subTest(tag=tag):
                self.lock["plugins"]["release_tag"] = tag
                (self.root / "dependencies.lock.json").write_text(json.dumps(self.lock))
                with self.assertRaisesRegex(ValueError, "Invalid official plugin release tag"):
                    resolver.read_dependencies(self.root)
        self.lock["plugins"]["release_tag"] = "1.6"
        for commit in ("master", "", None, "a" * 39):
            with self.subTest(commit=commit):
                self.lock["plugins"]["commit"] = commit
                (self.root / "dependencies.lock.json").write_text(json.dumps(self.lock))
                with self.assertRaisesRegex(ValueError, "Invalid plugins source pin"):
                    resolver.read_dependencies(self.root)
        self.lock["plugins"]["commit"] = "a" * 40
        (self.root / "dependencies.lock.json").write_text(json.dumps(self.lock))
        values = resolver.read_dependencies(self.root)
        self.assertEqual(values["PLUGINS_REF"], "a" * 40)
        self.assertEqual(values["PLUGINS_RELEASE_TAG"], "1.6")

    def test_packages_stage_external_extensions(self):
        profile = (ROOT / ".github/workflows/windows-msvc-qt6-profile.yml").read_text()
        builder = (ROOT / "packaging/windows/build_profile_msvc.ps1").read_text()
        self.assertIn("if: inputs.package", profile)
        self.assertIn("if ($ReleaseVersion -or $PsiPlus) {\n    Invoke-Checked python @('packaging/windows/stage_released_extensions.py',", builder)

    def test_windows_ci_and_release_share_explicit_packaging_entry_point(self):
        workflow_root = ROOT / ".github/workflows"
        ci = (workflow_root / "windows-msvc-qt6.yml").read_text()
        profile = (workflow_root / "windows-msvc-qt6-profile.yml").read_text()
        packaging = (workflow_root / "windows-msvc-qt6-packaging.yml").read_text()
        release = (workflow_root / "psi-1.6-beta1-release.yml").read_text()
        builder = (ROOT / "packaging/windows/build_profile_msvc.ps1").read_text()
        self.assertIn("package: false", ci)
        self.assertIn("if: inputs.package", profile)
        self.assertIn("$arguments = @{", profile)
        self.assertIn("$arguments['BuildOnly'] = $true", profile)
        self.assertIn("$arguments['RunTests'] = $true", profile)
        self.assertIn("$arguments['ReleaseVersion'] = $env:RELEASE_VERSION", profile)
        self.assertIn("build_profile_msvc.ps1 @arguments", profile)
        self.assertNotIn("$arguments = @(", profile)
        self.assertIn("name: Upload all-in-one release packages\n        if: inputs.package", profile)
        self.assertIn("workflow_call:", packaging)
        self.assertIn("workflow_dispatch:", packaging)
        self.assertIn("package: true", packaging)
        self.assertIn("windows-msvc-qt6-profile.yml", packaging)
        self.assertIn("windows-msvc-qt6-packaging.yml", release)
        self.assertNotIn("windows-msvc-qt6-profile.yml", release)
        self.assertIn("if ($BuildOnly) {", builder)
        self.assertIn("Invoke-Checked cmake @('--install', $buildDir)", builder)
        helper = (ROOT / "packaging/windows/invoke_checked.ps1").read_text()
        self.assertNotIn("ValueFromRemainingArguments", helper)
        self.assertIn("& $FilePath @Arguments", helper)
        self.assertIn("test_windows_native_arguments.ps1", profile)
        self.assertIn("'packaging/windows/**'", packaging)

    def test_appimage_build_is_reusable_without_release_publication(self):
        root = ROOT / ".github/workflows"
        wrapper = (root / "appimage.yml").read_text()
        package = (root / "appimage-packaging.yml").read_text()
        self.assertIn("uses: ./.github/workflows/appimage-packaging.yml", wrapper)
        self.assertIn("workflow_call:", package)
        self.assertIn("inputs.source_sha", package)
        self.assertIn("inputs.release_version", package)
        self.assertIn("inputs.tag_sha || inputs.source_sha", package)
        self.assertIn("name: Verify extracted package and embedded version", package)
        self.assertIn("name: psi-linux-x86_64-appimage", package)
        self.assertNotIn("gh release upload", package)
        self.assertNotIn("contents: write", package)
        self.assertIn("gh release upload", wrapper)

    def test_native_macos_runners_are_opt_in(self):
        root = ROOT / ".github/workflows"
        for path in root.glob("*.y*ml"):
            workflow = path.read_text()
            if not re.search(r"\bmacos-(?:latest|[0-9]+)", workflow):
                continue
            if path.name == "macos-packaging.yml":
                self.assertIn("if: github.event_name == 'workflow_dispatch' && inputs.native_smoke", workflow)
                self.assertEqual(workflow.count("runs-on:"), 1)
            elif path.name == "screen-sharing.yml":
                self.assertIn("github.event_name == 'workflow_dispatch' && inputs.native_macos", workflow)
                self.assertIn("""|| '["windows-2022"]'""", workflow)
            else:
                self.fail(f"Unexpected native macOS runner in {path.name}")

    def test_five_heavy_ci_platforms_no_automatic_installers(self):
        root = ROOT / ".github/workflows"
        ubuntu = (root / "ubuntu.yml").read_text()
        fedora = (root / "fedora.yml").read_text()
        mac_ci = (root / "macos-intel.yml").read_text()
        mac = (root / "macos-profile.yml").read_text()
        mac_script = (ROOT / "mac/cross/build.sh").read_text()
        self.assertIn("package: false", mac_ci)
        self.assertIn("architecture: x86_64", mac_ci)
        self.assertNotIn("architecture: arm64", mac_ci)
        self.assertFalse((root / "macos-arm64.yml").exists())
        self.assertIn("runs-on: ubuntu-24.04", mac)
        release = (root / "psi-release.yml").read_text()
        self.assertIn("arch: [arm64, x86_64]", release)
        for gate in (release, (root / "psi-1.6-beta2-release.yml").read_text()):
            self.assertIn("macos-intel.yml", gate)
            self.assertNotIn("macos-arm64.yml", gate)
        self.assertIn("macos-profile.yml", mac_ci)
        self.assertIn("bash mac/cross/build.sh", mac)
        win5 = (root / "windows-msys2-qt5.yml").read_text()
        win6 = (root / "windows-msvc-qt6.yml").read_text()
        linux_build = (ROOT / ".github/scripts/build-linux-qt6.sh").read_text()
        for workflow in (ubuntu + linux_build, fedora + linux_build, mac + mac_script):
            self.assertIn("ccache", workflow)
            self.assertIn("USE_QT6=ON", workflow)
            self.assertNotIn("matrix:", workflow)
        for workflow in (ubuntu + linux_build, fedora + linux_build, mac_ci):
            self.assertNotIn("cmake --install build", workflow)
        self.assertLess(mac_script.index('[[ $PACKAGE == true ]] || exit 0'),
                        mac_script.index('cmake --install build-cross'))
        self.assertIn("if [[ $PACKAGE == true ]]; then", mac_script)
        linux_selector = (ROOT / ".github/scripts/select-linux-iris.sh").read_text()
        for distro, workflow in (("ubuntu", ubuntu), ("fedora", fedora)):
            self.assertIn("build-linux-qt6.sh", workflow, distro)
            self.assertIn("select-linux-iris.sh", workflow, distro)
            self.assertNotIn("build-system-iris.sh", workflow, distro)
        self.assertIn('BUNDLED_IRIS="$IRIS_BUNDLED"', linux_build)
        self.assertIn("IRIS_BUNDLED_QCA=OFF", linux_build)
        self.assertIn("IRIS_SYSTEM_QCA=3", linux_build)
        self.assertIn("build-linux-qt6.sh", (root / "appimage-packaging.yml").read_text())
        self.assertIn("resolve-dependencies.py --resolve-iris-release", linux_selector)
        self.assertIn("iris_bundled=OFF", linux_selector)
        self.assertIn("iris_bundled=ON", linux_selector)
        self.assertIn("probe_installed_iris", linux_selector)
        self.assertNotIn("cmake --install", linux_selector)
        self.assertNotIn("git clone", linux_selector)
        self.assertNotIn("test ! -e iris/CMakeLists.txt", linux_selector)
        self.assertFalse((ROOT / ".github/scripts/build-system-iris.sh").exists())
        self.assertIn("runs-on: ubuntu-24.04", ubuntu)
        self.assertIn("container: fedora:latest", fedora)
        self.assertNotIn("macos-15", mac)
        self.assertIn("Ri0n/ci-toolkit/actions/setup-osxcross@", mac)
        self.assertIn("inputs.native_smoke", (root / "macos-packaging.yml").read_text())
        self.assertIn("inputs.native_macos", (root / "screen-sharing.yml").read_text())
        self.assertIn("BUNDLED_IRIS=ON", mac_script)
        self.assertIn("IRIS_BUNDLED_QCA=OFF", mac_script)
        self.assertIn("modules: qtmultimedia qtimageformats", mac)
        self.assertNotIn("modules: qtmultimedia qtsvg", mac)
        self.assertIn("git submodule update --init --depth 1 iris", mac)
        self.assertNotIn("iris-qt6-macos-arm64.zip", mac)
        self.assertNotIn("BUNDLED_IRIS=OFF", mac)
        mac_defs = (ROOT / "mac/macos_definitions.cmake").read_text()
        mac_src = (ROOT / "src/CMakeLists.txt").read_text()
        advwidget_cpp = (ROOT / "src/tools/advwidget/advwidget.cpp").read_text()
        advwidget_h = (ROOT / "src/tools/advwidget/advwidget.h").read_text()
        minizip_io = (ROOT / "src/tools/zip/minizip/ioapi.c").read_text()
        self.assertIn("screen->availableGeometry()", advwidget_cpp)
        self.assertNotIn("qApp->desktop()", advwidget_cpp)
        self.assertIn("Q_ENUM(Policy)", (ROOT / "src/widgets/pixmapratiolabel.h").read_text())
        self.assertIn("Q_ENUM(Shape)", (ROOT / "src/widgets/fancylabel.h").read_text())
        self.assertNotIn("Q_ENUMS(Qt::ToolButtonStyle)", (ROOT / "src/widgets/actionlineedit.h").read_text())
        self.assertNotIn("Q_OS_MAC\n", advwidget_cpp)
        self.assertNotIn("Q_OS_MAC\n", advwidget_h)
        self.assertIn("void fill_fopen_filefunc (zlib_filefunc_def* pzlib_filefunc_def)", minizip_io)
        self.assertNotIn("void fill_fopen_filefunc (pzlib_filefunc_def)", minizip_io)
        mac_builder = (ROOT / "mac/build-using-homebrew.sh").read_text()
        widget_ci = (root / "mam-native-widgets.yml").read_text()
        self.assertIn("cmake_minimum_required(VERSION 3.5)", mac_defs)
        self.assertNotIn("_qt5Core_install_prefix", mac_defs)
        self.assertIn("find_program(MACDEPLOYQT", mac_defs)
        self.assertNotIn("Qt5MacExtras", mac_src)
        self.assertIn("macOS requires Qt6", mac_src)
        self.assertIn("-DUSE_QT6=ON", mac_builder)
        self.assertNotIn("qt@5", mac_builder)
        self.assertNotIn("matrix:", widget_ci)
        self.assertNotIn("qtbase5-dev", widget_ci)
        self.assertIn("-DQT_DEFAULT_MAJOR_VERSION=6", widget_ci)
        self.assertFalse((root / "ai-windows-gcc-basic.yml").exists())
        qhttp_cmake = (ROOT / "3rdparty/qhttp.cmake").read_text()
        self.assertIn("add_library(qhttp", qhttp_cmake)
        self.assertIn("STATIC", qhttp_cmake)
        self.assertIn("target_compile_definitions(qhttp PUBLIC QHTTP_EXPORT)", qhttp_cmake)
        self.assertIn("package: ${{ github.event_name == 'workflow_dispatch' }}", win5)
        profile = (root / "windows-msys2-qt5-profile.yml").read_text()
        self.assertIn("PACKAGE_ENABLED: ${{ inputs.package && 'ON' || 'OFF' }}", profile)
        self.assertNotIn("steps.plan.outputs.package", profile)
        self.assertIn("RELEASE_VERSION: ${{ inputs.release_version }}", profile)
        x86 = (root / "windows-win7-x86.yml").read_text()
        self.assertIn("package: ${{ !inputs.only_if_sdk_missing && github.event_name != 'pull_request' }}", x86)
        self.assertIn("release_version: ${{ inputs.release_version || '' }}", x86)
        self.assertNotIn("pull_request:", x86)
        self.assertNotIn("  push:", x86)
        self.assertIn("  workflow_dispatch:", x86)
        self.assertIn("  workflow_call:", x86)
        self.assertIn("win7-x86:\n    if: github.event_name == 'push' || github.event_name == 'workflow_dispatch'", win5)
        self.assertIn("only_if_sdk_missing: ${{ github.event_name == 'push' }}", win5)
        self.assertIn("needs.sdk.result == 'success' || (needs.check.outputs.exists == 'true' && !inputs.only_if_sdk_missing)", x86)
        for workflow in ("psi-release.yml", "windows-nightly.yml"):
            win7 = (root / workflow).read_text()
            self.assertIn("uses: ./.github/workflows/windows-msys2-qt5-profile.yml", win7)
            self.assertIn("profile: legacy-win7\n      package: true", win7)
            self.assertIn("name: psi-windows-legacy-win7-x64", win7)
            self.assertIn("uses: ./.github/workflows/windows-win7-x86.yml", win7)
            self.assertIn("name: psi-windows-legacy-win7-x86", win7)
        for job in ("win7", "win7-x86"):
            block = release.split(f"\n  {job}:\n", 1)[1].split("\n\n", 1)[0]
            self.assertIn("release_version: ${{ needs.gate.outputs.version }}", block)
        self.assertIn('version_args=("-DPSI_VERSION=$RELEASE_VERSION")',
                      (ROOT / "packaging/windows/build_profile.sh").read_text())
        self.assertLess(release.index('Windows profile: legacy-win7 ({arch})'),
                        release.index('gh release create "$VERSION"'))
        self.assertIn("run_tests: true", win5)
        self.assertIn("package: false", win6)
        self.assertIn("ccache", (root / "windows-msvc-qt6-profile.yml").read_text())
        self.assertIn("ccache", (root / "windows-msys2-qt5-profile.yml").read_text())
        for name in ("mam-prosody-runtime.yml", "psimedia-integration.yml"):
            content = (root / name).read_text()
            self.assertIn("workflow_dispatch:", content)
            self.assertNotIn("pull_request:", content)
            self.assertNotIn("  push:", content)
        # The native MUC suite remains opt-in for production changes. Allow
        # only dedicated MUC fixtures and its own workflow to trigger it.
        native = (root / "mam-native-integration.yml").read_text()
        triggers = native.split("\npermissions:", 1)[0].split("\non:\n", 1)[1]
        self.assertEqual(triggers.strip(), """workflow_dispatch:
  pull_request:
    paths:
      - '.github/workflows/mam-native-integration.yml'
      - 'qa/integration/mam-live/muc_traffic.py'
      - 'qa/integration/mam-live/rc_runtime.py'
      - 'qa/integration/mam-live/modules/mod_muc_rc_test.lua'""")

    def test_live_encryption_ci_is_targeted_and_release_lock_is_unconditional(self):
        root = ROOT / ".github/workflows"
        content = (root / "encryption-prosody.yml").read_text()
        triggers = content.split("\npermissions:", 1)[0]
        self.assertIn("pull_request:", triggers)
        self.assertIn("'src/psiencryptioncontroller.*'", triggers)
        self.assertIn("workflow_dispatch:", triggers)
        self.assertIn("options: [all, otr, omemo, openpgp]", triggers)
        self.assertNotIn("  push:", triggers)
        for unrelated in ("src/psiaccount", "src/chatdlg", "dependencies.lock.json",
                          "'iris'", "'tests/serverless/**'"):
            self.assertNotIn(unrelated, triggers)
        self.assertEqual(content.count("cmake --build build --target"), 1)
        self.assertIn("ref: ${{ inputs.plugins_ref || env.PLUGINS_REF }}", content)
        self.assertNotIn("OPENPGP_PROVIDER_TEST_REF", content)
        for old in ("otr-prosody.yml", "omemo-first-contact.yml"):
            self.assertFalse((root / old).exists())
        lock = (root / "dependency-lock.yml").read_text()
        push = lock.split("  push:", 1)[1].split("  pull_request:", 1)[0]
        self.assertIn("- master", push)
        self.assertNotIn("paths:", push)
        self.assertNotIn("ai/**", push)

    def test_iris_revision_and_release_come_only_from_the_gitlink(self):
        self.assertEqual(set(self.lock["iris"]), {"minimum_version"})
        for field in ("commit", "release_tag"):
            with self.subTest(field=field):
                lock = json.loads(json.dumps(self.lock))
                lock["iris"][field] = "v1.3"
                (self.root / "dependencies.lock.json").write_text(json.dumps(lock))
                with self.assertRaisesRegex(ValueError, "exact gitlink"):
                    resolver.read_dependencies(self.root)

    def resolve_release(self, remote, entry=None):
        entry = entry if entry is not None else "160000 commit " + "a" * 40 + "\tiris\n"
        with patch.object(resolver.subprocess, "check_output",
                          side_effect=[entry, remote]) as run:
            result = resolver.resolve_iris_release(self.root)
            self.assertEqual(run.call_count, 2)
            self.assertEqual(run.call_args_list[1].args[0],
                             ["git", "ls-remote", "--tags", "https://github.com/psi-im/iris.git"])
            return result

    def test_gitlink_with_a_lightweight_or_annotated_release_tag_uses_it(self):
        self.assertEqual(self.resolve_release("a" * 40 + "\trefs/tags/v1.5.1\n"), "v1.5.1")
        self.assertEqual(self.resolve_release("b" * 40 + "\trefs/tags/v1.5.1\n"
                                              + "a" * 40 + "\trefs/tags/v1.5.1^{}\n"), "v1.5.1")

    def test_gitlink_with_several_release_tags_uses_the_newest(self):
        self.assertEqual(self.resolve_release("a" * 40 + "\trefs/tags/v1.5\n"
                                              + "a" * 40 + "\trefs/tags/v1.10.0\n"
                                              + "a" * 40 + "\trefs/tags/v1.9.2\n"), "v1.10.0")
        # Other tags at the same commit are not releases, and do not get in the way.
        self.assertEqual(self.resolve_release("a" * 40 + "\trefs/tags/nightly\n"
                                              + "a" * 40 + "\trefs/tags/v1.5.1\n"), "v1.5.1")

    def test_gitlink_without_a_release_tag_builds_from_source(self):
        self.assertEqual(self.resolve_release(""), "")
        # Another commit's release must never stand in for this one...
        self.assertEqual(self.resolve_release("b" * 40 + "\trefs/tags/v1.5.1\n"), "")
        self.assertEqual(self.resolve_release("b" * 40 + "\trefs/tags/v1.5.1\n"
                                              + "c" * 40 + "\trefs/tags/v1.5.1^{}\n"), "")
        # ...nor does a tag at this commit make it a release.
        self.assertEqual(self.resolve_release("a" * 40 + "\trefs/tags/nightly\n"), "")

    def test_failed_lookups_build_from_source(self):
        with patch.object(resolver.subprocess, "check_output", side_effect=OSError("offline")):
            self.assertEqual(resolver.resolve_iris_release(self.root), "")
        with patch.object(resolver.subprocess, "check_output", return_value="invalid"):
            self.assertEqual(resolver.resolve_iris_release(self.root), "")
        with patch.object(resolver.subprocess, "check_output",
                          return_value="040000 tree " + "a" * 40 + "\tiris\n"):
            self.assertEqual(resolver.resolve_iris_release(self.root), "")
        self.assertEqual(self.resolve_release("not a tag line\n"), "")

    def test_cli_looks_up_the_iris_release_only_on_request(self):
        import io
        from contextlib import redirect_stdout
        for arguments, expected in (([], False), (["--resolve-iris-release"], True)):
            with self.subTest(arguments=arguments), \
                 patch.object(resolver, "read_dependencies", return_value={}), \
                 patch.object(resolver, "resolve_iris_release", return_value="v1.5.1") as resolve, \
                 patch.dict(resolver.os.environ, {}, clear=True), \
                 patch.object(resolver.sys, "argv", ["resolve-dependencies.py"] + arguments), \
                 redirect_stdout(io.StringIO()) as output:
                resolver.main()
                self.assertEqual(resolve.called, expected)
                self.assertEqual("IRIS_RELEASE_TAG=v1.5.1\n" in output.getvalue(), expected)

    def test_dependency_pins_are_not_duplicated_in_workflows(self):
        workflow_dir = ROOT / ".github/workflows"
        pins = [
            self.lock["psimedia"]["commit"],
            self.lock["qtkeychain"]["tag"],
            self.lock["windows_sdks"]["msvc_qt6"]["tag"],
            self.lock["windows_sdks"]["msys2_qt5"]["tag"],
        ]
        for workflow in workflow_dir.glob("*.yml"):
            content = workflow.read_text()
            for pin in pins:
                self.assertNotIn(pin, content, f"Hardcoded pin {pin} in {workflow}")
            self.assertNotIn("QCA_TAG: v3.", content, str(workflow))

    def test_resolved_consumers(self):
        workflows = {
            "psimedia-integration.yml": "./.github/actions/load-dependencies",
            "windows-sdk-msvc-qt6.yml": "./.github/actions/load-dependencies",
            "windows-sdk-msys2-qt5.yml": "./.github/actions/load-dependencies",
            "windows-sdk-preflight.yml": "./.github/actions/load-dependencies",
        }
        for path, needle in workflows.items():
            self.assertIn(needle, (ROOT / ".github/workflows" / path).read_text(), path)

        workflow_dir = ROOT / ".github/workflows"
        preflight = (workflow_dir / "windows-sdk-preflight.yml").read_text()
        for output in ("sdk_tag", "sdk_archive"):
            self.assertIn(f"value: ${{{{ jobs.check.outputs.{output} }}}}", preflight)
            self.assertIn(f"{output}: ${{{{ steps.check.outputs.{output} }}}}", preflight)
        self.assertIn("steps.deps.outputs.msvc_sdk_tag", preflight)
        self.assertIn("steps.deps.outputs.msvc_sdk_archive", preflight)
        self.assertIn("steps.deps.outputs.msys2_sdk_tag", preflight)
        self.assertIn("steps.deps.outputs.msys2_sdk_archive", preflight)
        for path, profile in (("windows-msvc-qt6.yml", "msvc-qt6"),
                              ("windows-msys2-qt5.yml", "msys2-qt5")):
            caller = (workflow_dir / path).read_text()
            self.assertIn("uses: ./.github/workflows/windows-sdk-preflight.yml", caller, path)
            self.assertIn(f"profile: {profile}", caller, path)
            for output in ("sdk_tag", "sdk_archive"):
                self.assertIn(f"{output}: ${{{{ needs.check-sdk.outputs.{output} }}}}", caller, path)
            self.assertIn("github.event_name != 'pull_request'", caller, path)
            self.assertNotIn("./.github/actions/load-dependencies", caller, path)


    def test_native_only_chat_and_windows_packaging(self):
        self.assertFalse((ROOT / "src/chatview_webkit.cpp").exists())
        self.assertFalse((ROOT / "src/webview.cpp").exists())
        self.assertFalse((ROOT / "tests/filesharing/media-actions.js").exists())
        self.assertNotIn("media-actions.js", (ROOT / "tests/filesharing/CMakeLists.txt").read_text())
        self.assertNotIn("CHAT_TYPE", (ROOT / "CMakeLists.txt").read_text())
        self.assertIn("PSI_SDK_MINGW_x86_64",
                      (ROOT / "cmake/modules/win32_definitions.cmake").read_text())
        profile = (ROOT / ".github/workflows/windows-msvc-qt6-profile.yml").read_text()
        packaging = (ROOT / ".github/workflows/windows-msvc-qt6-packaging.yml").read_text()
        builder = (ROOT / "packaging/windows/build_profile_msvc.ps1").read_text()
        smoke = (ROOT / "packaging/windows/smoke_installer.ps1").read_text()
        self.assertNotIn("inputs.chat_type", profile)
        self.assertNotIn("chat_type:", packaging)
        self.assertNotIn("-DCHAT_TYPE", builder)
        self.assertNotIn("Chatlog type - Basic", builder)
        self.assertIn("Chat rendering: Native", builder)
        self.assertIn("Windows installer unexpectedly contains", smoke)
        self.assertIn("Chat rendering: Native", smoke)
        workflow_dir = ROOT / ".github/workflows"
        artifact = "psi-windows-msvc-qt612-x64"
        self.assertIn(f"inputs.release_version && '{artifact}' || 'psi-plus-windows-msvc-qt612-x64'", profile)
        self.assertIn("Psi+ nightlies cannot publish", packaging)
        self.assertIn("-DPSI_PLUS=ON", builder)
        self.assertNotIn("-DPSI_WINDOWS_AUTO_UPDATE=OFF", builder)
        self.assertIn("-DPSI_WINDOWS_AUTO_UPDATE=ON", builder)
        self.assertNotIn("packaging/windows/psi.nsi", builder)
        self.assertIn("steps.deps.outputs.plugins_ref", profile)
        self.assertIn("name: psi-windows-msvc-qt612-diagnostics", profile)
        for workflow in ("windows-msvc-qt6-packaging.yml", "psi-release.yml",
                         "psi-1.6-beta1-release.yml", "psi-1.6-beta2-release.yml"):
            consumer = (workflow_dir / workflow).read_text()
            self.assertIn(f"name: {artifact}", consumer, workflow)
            self.assertNotIn("BASIC", consumer, workflow)
        self.assertNotIn("BASIC", profile)
        self.assertIn("Chat rendering: Native",
                      (ROOT / ".github/scripts/publish-windows-assets.sh").read_text())


if __name__ == "__main__":
    unittest.main()
