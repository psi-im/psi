"""Exercise source selection without a Qt build or remote network."""
import importlib.util
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location(
    "psi_source_archive", ROOT / "packaging/source/create_archive.py")
archive = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(archive)


class SourceBuildTests(unittest.TestCase):
    def test_local_extensions_and_offline_opt_out(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp)
            (source / "dependencies.lock.json").write_bytes(
                (ROOT / "dependencies.lock.json").read_bytes())
            plugins = source / "external/psi-plugins"
            media = source / "external/psimedia"
            plugins.mkdir(parents=True)
            media.mkdir(parents=True)
            (plugins / "CMakeLists.txt").write_text(
                'if(NOT BUILD_PLUGINS STREQUAL "otrplugin" OR BUILD_PSIMEDIA)\n'
                '  message(FATAL_ERROR "wrong plugin selection")\nendif()\n'
                'add_custom_target(otrplugin)\nunset(BUILD_PLUGINS CACHE)\n')
            (media / "CMakeLists.txt").write_text(
                'if(NOT BUILD_PSIMEDIA)\n'
                '  message(FATAL_ERROR "media selection lost")\nendif()\n'
                'add_custom_target(mediaplugin)\n')
            (source / "CMakeLists.txt").write_text(
                'cmake_minimum_required(VERSION 3.10)\nproject(fixture NONE)\n'
                'set(PSI_FETCH_MISSING_SOURCES OFF)\n'
                'set(BUILD_PLUGINS "otrplugin" CACHE STRING "")\n'
                'set(BUILD_PSIMEDIA ON)\n'
                f'include("{ROOT.as_posix()}/cmake/modules/psi-plugin-sources.cmake")\n'
                'psi_add_selected_plugins("otrplugin")\n'
                'if(NOT TARGET otrplugin OR NOT TARGET mediaplugin OR '
                'NOT BUILD_PLUGINS STREQUAL "otrplugin")\n'
                '  message(FATAL_ERROR "lost plugin targets or selection")\nendif()\n')
            command = ["cmake", "-S", str(source), "-B", str(source / "build")]
            subprocess.run(command, check=True, capture_output=True)
            subprocess.run(command, check=True, capture_output=True)
            (media / "CMakeLists.txt").unlink()
            result = subprocess.run(command, capture_output=True, text=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("PsiMedia sources not found", result.stderr)

    def test_export_generates_version_only_in_export(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            source = root / "source"
            source.mkdir()
            archive.git(source, "init", "-q")
            archive.git(source, "config", "user.email", "test@example.invalid")
            archive.git(source, "config", "user.name", "Test")
            (source / "tracked.txt").write_text("source")
            archive.git(source, "add", ".")
            archive.git(source, "commit", "-qm", "Initial")
            archive.git(source, "tag", "1.6_rc1")
            # The real export path stamps metadata only after git archive.
            dest = root / "export"
            archive.export_tree(source, archive.revision(source), dest, {})
            archive.write_version_file(dest, "1.6_rc2")
            self.assertEqual((dest / ".archive-version").read_text(), "1.6_rc2\n")
            self.assertFalse((dest / "psi_version").exists())
            self.assertFalse((dest / "version").exists())
            self.assertFalse((dest / ".git").exists())
            self.assertFalse((source / "psi_version").exists())
            self.assertFalse((source / ".archive-version").exists())
            self.assertFalse((source / "version").exists())

    def test_archive_exports_committed_submodules_only(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            def init(path):
                path.mkdir()
                archive.git(path, "init", "-q")
                archive.git(path, "config", "user.email", "test@example.invalid")
                archive.git(path, "config", "user.name", "Test")
                (path / "tracked.txt").write_text("committed")
                archive.git(path, "add", ".")
                archive.git(path, "commit", "-qm", "Initial")
            child = root / "child"
            parent = root / "parent"
            init(child)
            init(parent)
            archive.git(parent, "-c", "protocol.file.allow=always",
                        "submodule", "add", str(child), "deps/child")
            archive.git(parent, "commit", "-qam", "Add submodule")
            (parent / "tracked.txt").write_text("dirty")
            (parent / "untracked.txt").write_text("not included")
            (parent / "deps/child/tracked.txt").write_text("dirty")
            manifest = {}
            dest = root / "export"
            archive.export_tree(parent, archive.revision(parent), dest, manifest)
            self.assertEqual((dest / "tracked.txt").read_text(), "committed")
            self.assertEqual((dest / "deps/child/tracked.txt").read_text(), "committed")
            self.assertFalse((dest / "untracked.txt").exists())
            self.assertFalse((dest / ".git").exists())
            self.assertFalse((dest / "deps/child/.git").exists())
            self.assertEqual(manifest, {".": archive.revision(parent),
                                        "deps/child": archive.revision(child)})


if __name__ == "__main__":
    unittest.main()
