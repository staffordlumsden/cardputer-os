#!/usr/bin/env python3
"""Static contract and compiled C++ host tests for the Cardputer ADV Sensors App."""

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


class TestSensorsAppContract(unittest.TestCase):
    def test_sensors_is_standalone_sd_app(self):
        manifest_path = REPO_ROOT / "apps/sensors/manifest.json"
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        self.assertEqual(package_app.validate_manifest(manifest), [])
        self.assertEqual(manifest["id"], "sensors")
        self.assertEqual(manifest["name"], "Sensors")
        self.assertTrue(manifest["external_display"])
        self.assertTrue(manifest["internal_display"])

        platformio = (REPO_ROOT / "platformio.ini").read_text(encoding="utf-8")
        self.assertIn("[env:app-sensors]", platformio)
        self.assertIn("pre:tools/pio_guard.py", platformio)

        main_cpp = (REPO_ROOT / "apps/sensors/src/main.cpp").read_text(encoding="utf-8")
        self.assertIn("AppLifecycle::commitCooperativeRecovery()", main_cpp)
        self.assertIn("AppLifecycle::returnToLauncher()", main_cpp)
        self.assertIn("gDisplay.renderExternal(", main_cpp)
        # Never bypass DisplayManager mutex with raw external() drawing.
        self.assertNotIn("gDisplay.external()->", main_cpp)
        # Verify all 5 required sensor subsystems are wired in main.cpp.
        self.assertIn("M5.Imu", main_cpp)
        self.assertIn("M5Cardputer.Mic.record", main_cpp)
        self.assertIn("temperatureRead()", main_cpp)
        self.assertIn("BLEDevice::", main_cpp)
        self.assertIn("M5Cardputer.Keyboard.keyList()", main_cpp)

    def test_phosphor83_palettes_and_partial_redraw_invariants(self):
        renderer_h = (REPO_ROOT / "apps/sensors/src/SensorsRenderer.h").read_text(encoding="utf-8")
        renderer_cpp = (REPO_ROOT / "apps/sensors/src/SensorsRenderer.cpp").read_text(encoding="utf-8")

        # Normative internal PHOSPHOR/83 tokens
        self.assertIn("0xFE6C", renderer_h)
        self.assertIn("0xFD80", renderer_h)
        self.assertIn("0x0820", renderer_h)
        # Physically calibrated external warm amber tokens
        self.assertIn("0xFC00", renderer_h)
        self.assertIn("0xFB20", renderer_h)
        self.assertIn("0x0800", renderer_h)

        # Region-only 4-bit sprites for flicker-free animation + per-field / per-bar / per-key dirty tracking
        self.assertIn("imuSprite_", renderer_cpp)
        self.assertIn("tempSprite_", renderer_cpp)
        self.assertIn("prevBarSegs_", renderer_cpp)
        self.assertIn("prevThermFill_", renderer_cpp)
        self.assertIn("prevKeyPressed_", renderer_cpp)
        self.assertIn("drawFieldIfChanged", renderer_cpp)

        # Strictly guard against full-screen redraws inside animated update loops:
        # d.fillScreen may appear ONLY twice (once on external tab switch, once on internal tab switch).
        self.assertEqual(renderer_cpp.count("d.fillScreen("), 2)

        # Internal display must enforce >= 2.5x text matching ADV Console launcher
        self.assertIn("2.5f", renderer_cpp)

    def test_packaged_sensors_integrity(self):
        pkg_dir = REPO_ROOT / "dist/sd/apps/sensors"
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
        src_dir = REPO_ROOT / "apps/sensors/src"
        sources = [
            str(REPO_ROOT / "tests/test_sensors_core.cpp"),
            str(src_dir / "SensorMath.cpp"),
        ]
        with tempfile.TemporaryDirectory() as tmp:
            exe = os.path.join(tmp, "sensors_test")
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
            self.assertIn("Sensors C++ host tests passed!", run.stdout)


if __name__ == "__main__":
    unittest.main(verbosity=2)
