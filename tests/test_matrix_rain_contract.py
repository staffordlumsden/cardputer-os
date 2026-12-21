#!/usr/bin/env python3
"""Static contract & C++ unit tests for the standalone SD Matrix Rain lock screen app."""

import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


REPO_ROOT = Path(__file__).resolve().parents[1]


class TestMatrixRainContract(unittest.TestCase):
    def test_matrix_rain_is_standalone_sd_app(self):
        manifest_path = REPO_ROOT / "apps/matrix-rain/manifest.json"
        self.assertTrue(manifest_path.is_file(), "apps/matrix-rain/manifest.json missing")
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        self.assertEqual(manifest["schema_version"], 1)
        self.assertEqual(manifest["id"], "matrix-rain")
        self.assertEqual(manifest["target"], "cardputer-adv")
        self.assertEqual(manifest["binary"], "app.bin")
        self.assertTrue(manifest["external_display"])

        platformio = (REPO_ROOT / "platformio.ini").read_text(encoding="utf-8")
        self.assertIn("[env:app-matrix-rain]", platformio)
        self.assertIn("+<apps/matrix-rain/src/>", platformio)
        self.assertIn("pre:tools/pio_guard.py", platformio)

    def test_lock_screen_uses_orange_phosphor83_and_internal_pin_prompt(self):
        main_cpp = (REPO_ROOT / "apps/matrix-rain/src/main.cpp").read_text(encoding="utf-8")
        model_h = (REPO_ROOT / "apps/matrix-rain/src/MatrixLockModel.h").read_text(encoding="utf-8")
        renderer_h = (REPO_ROOT / "apps/matrix-rain/src/MatrixRenderer.h").read_text(encoding="utf-8")
        renderer_cpp = (REPO_ROOT / "apps/matrix-rain/src/MatrixRenderer.cpp").read_text(encoding="utf-8")

        self.assertIn("AppLifecycle::commitCooperativeRecovery()", main_cpp)
        self.assertIn("AppLifecycle::returnToLauncher()", main_cpp)
        self.assertIn("gDisplay.renderExternal(", main_cpp)
        self.assertIn("gStorage.spiMutex()", main_cpp)
        self.assertIn("renderInternalPinPrompt(", main_cpp)
        self.assertNotIn("blankInternalDisplay(", main_cpp)
        self.assertIn('kUnlockPin = "0000"', model_h)
        # Physically calibrated Orange PHOSPHOR/83 external palette & normative internal palette
        self.assertIn("0xFC00", renderer_h)
        self.assertIn("0xFB20", renderer_h)
        self.assertIn("0xCA60", renderer_h)
        self.assertIn("0x0800", renderer_h)
        self.assertIn("0xFE6C", renderer_h)
        self.assertIn("0xFD80", renderer_h)
        self.assertIn("frameSprite_.setColorDepth(4)", renderer_cpp)
        self.assertIn("ENTER PIN TO UNLOCK", renderer_cpp)
        self.assertIn("gClock.formatTime(", main_cpp)

    def test_cpp_core_unit_tests(self):
        src_dir = REPO_ROOT / "apps/matrix-rain/src"
        kb_dir = REPO_ROOT / "sdk/keyboard/src"
        with tempfile.TemporaryDirectory() as tmp:
            exe = os.path.join(tmp, "matrix_rain_test")
            comp = subprocess.run(
                [
                    "c++", "-std=c++11", "-Wall", "-Wextra", "-Werror",
                    f"-I{src_dir}",
                    f"-I{kb_dir}",
                    str(REPO_ROOT / "tests/test_matrix_rain_core.cpp"),
                    str(src_dir / "MatrixLockModel.cpp"),
                    "-o", exe,
                ],
                capture_output=True,
                text=True,
            )
            self.assertEqual(comp.returncode, 0, msg=f"Compile failed:\n{comp.stderr}")
            run = subprocess.run([exe], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, msg=f"Run failed:\n{run.stderr}\n{run.stdout}")
            self.assertIn("Matrix Rain C++ host tests passed!", run.stdout)

    def test_packaged_matrix_rain_integrity(self):
        pkg_dir = REPO_ROOT / "dist/sd/apps/matrix-rain"
        manifest_path = pkg_dir / "manifest.json"
        bin_path = pkg_dir / "app.bin"
        self.assertTrue(manifest_path.is_file(), "dist/sd/apps/matrix-rain/manifest.json missing")
        self.assertTrue(bin_path.is_file(), "dist/sd/apps/matrix-rain/app.bin missing")
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        data = bin_path.read_bytes()
        self.assertEqual(data[0], 0xE9)
        self.assertEqual(manifest["size"], len(data))
        self.assertEqual(manifest["sha256"], hashlib.sha256(data).hexdigest())


if __name__ == "__main__":
    unittest.main(verbosity=2)
