#!/usr/bin/env python3
"""Static contract and compiled C++ host tests for the Cardputer ADV Markdown Editor."""

import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

REPO_ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO_ROOT / "tools"))

import package_app  # noqa: E402


class TestMarkdownEditorContract(unittest.TestCase):
    def test_markdown_editor_is_standalone_sd_app(self):
        manifest_path = REPO_ROOT / "apps/markdown-editor/manifest.json"
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        self.assertEqual(package_app.validate_manifest(manifest), [])
        self.assertEqual(manifest["id"], "markdown-editor")
        self.assertEqual(manifest["name"], "Markdown Editor")
        self.assertTrue(manifest["external_display"])
        self.assertTrue(manifest["internal_display"])

        platformio = (REPO_ROOT / "platformio.ini").read_text(encoding="utf-8")
        self.assertIn("[env:app-markdown-editor]", platformio)
        self.assertIn("pre:tools/pio_guard.py", platformio)

        main_cpp = (REPO_ROOT / "apps/markdown-editor/src/main.cpp").read_text(encoding="utf-8")
        self.assertIn("AppLifecycle::commitCooperativeRecovery()", main_cpp)
        self.assertIn("AppLifecycle::returnToLauncher()", main_cpp)
        self.assertIn("gDisplay.renderExternal(", main_cpp)
        # Never bypass DisplayManager mutex with raw external() drawing.
        self.assertNotIn("gDisplay.external()->", main_cpp)

    def test_uses_spi_bus_lock_and_phosphor83_palettes(self):
        sd_fs = (REPO_ROOT / "apps/markdown-editor/src/SdFileSystem.cpp").read_text(encoding="utf-8")
        self.assertIn("SpiBusLock", sd_fs)
        self.assertIn("storage_.isMounted()", sd_fs)
        self.assertIn("storage_.isUsbOwned()", sd_fs)

        renderer = (REPO_ROOT / "apps/markdown-editor/src/EditorRenderer.cpp").read_text(encoding="utf-8")
        # Normative internal PHOSPHOR/83 tokens
        self.assertIn("0xFE6C", renderer)
        self.assertIn("0xFD80", renderer)
        self.assertIn("0x0820", renderer)
        # Physically calibrated external warm amber tokens
        self.assertIn("0xFC00", renderer)
        self.assertIn("0xFB20", renderer)
        self.assertIn("0x0800", renderer)
        # Internal display must enforce >= 2.5x text matching ADV Console launcher
        self.assertIn("drawTruncated25x", renderer)
        self.assertIn("internalMinFontScale", renderer)
        # Guard against 8 KiB ESP32-S3 loopTask stack overflows in SD browser & preview
        self.assertNotIn("PreviewLine lines[", renderer)
        doc_store = (REPO_ROOT / "apps/markdown-editor/src/DocumentStore.cpp").read_text(encoding="utf-8")
        self.assertNotIn("BrowserEntry rawEntries[", doc_store)

    def test_packaged_markdown_editor_integrity(self):
        pkg_dir = REPO_ROOT / "dist/sd/apps/markdown-editor"
        manifest_path = pkg_dir / "manifest.json"
        binary_path = pkg_dir / "app.bin"
        self.assertTrue(manifest_path.is_file(), "Packaged manifest.json missing")
        self.assertTrue(binary_path.is_file(), "Packaged app.bin missing")
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        self.assertEqual(package_app.validate_manifest(manifest), [])
        size, sha256 = package_app.validate_app_binary(str(binary_path))
        self.assertEqual(manifest["size"], size)
        self.assertEqual(manifest["sha256"], sha256)

    def test_cpp_core_unit_tests(self):
        src_dir = REPO_ROOT / "apps/markdown-editor/src"
        sources = [
            str(REPO_ROOT / "tests/test_markdown_editor.cpp"),
            str(src_dir / "PathSafety.cpp"),
            str(src_dir / "ShortcutMap.cpp"),
            str(src_dir / "TextDocument.cpp"),
            str(src_dir / "MarkdownParser.cpp"),
            str(src_dir / "DocumentStore.cpp"),
            str(src_dir / "EditorSession.cpp"),
        ]
        with tempfile.TemporaryDirectory() as tmp:
            exe = os.path.join(tmp, "markdown_editor_test")
            compile_cmd = [
                "c++", "-std=c++11", "-Wall", "-Wextra", "-Werror",
                f"-I{src_dir}",
                *sources,
                "-o", exe,
            ]
            comp = subprocess.run(compile_cmd, capture_output=True, text=True)
            self.assertEqual(comp.returncode, 0, msg=f"Compile failed:\n{comp.stderr}")
            run = subprocess.run([exe], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, msg=f"Test run failed:\n{run.stderr}\n{run.stdout}")
            self.assertIn("Markdown Editor C++ host tests passed!", run.stdout)


if __name__ == "__main__":
    unittest.main(verbosity=2)
