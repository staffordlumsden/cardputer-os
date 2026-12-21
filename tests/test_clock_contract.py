#!/usr/bin/env python3
"""Static contract & C++ unit tests for the Clock SD app v0.2.0 visual upgrades."""

import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


REPO_ROOT = Path(__file__).resolve().parents[1]


class TestClockAppContract(unittest.TestCase):
    def test_clock_visual_upgrades_and_bus_discipline(self):
        main_cpp = (REPO_ROOT / "apps/clock/src/main.cpp").read_text(encoding="utf-8")
        visuals_h = (REPO_ROOT / "apps/clock/src/ClockVisuals.h").read_text(encoding="utf-8")

        # Cooperative recovery & shared-bus discipline
        self.assertIn("AppLifecycle::commitCooperativeRecovery()", main_cpp)
        self.assertIn("gDisplay.renderExternal(", main_cpp)
        self.assertIn("gStorage.spiMutex()", main_cpp)

        # Accelerometer-driven 3D analogue clock (Local) & 3D Earth (World)
        self.assertIn("cfg.internal_imu = true;", main_cpp)
        self.assertIn("M5.Imu.getAccel(", main_cpp)
        self.assertIn("projectAnalogueClock3D(", main_cpp)
        self.assertIn("projectEarth3D(", main_cpp)

        # World tab uses 2.5x text scale
        self.assertIn("constexpr float kWorldTextScale = 2.5f;", main_cpp)
        self.assertIn("d.setTextSize(kWorldTextScale);", main_cpp)

        # Stopwatch tab has 2D flat stopwatch dial on left + digital display on right
        self.assertIn("computeStopwatchDial2D(", main_cpp)
        self.assertIn("drawStopwatchDialSprite(", main_cpp)
        self.assertIn("kLeftVisualX", main_cpp)

        # Timer tab has 50 proportional countdown blocks underneath
        self.assertIn("kTimerTotalBlocks = 50;", visuals_h)
        self.assertIn("computeTimerFilledBlocks(", main_cpp)
        self.assertIn("drawTimerBlocks(", main_cpp)

        # Full-screen mode support
        self.assertIn("gFullScreen", main_cpp)
        self.assertIn("drawFullScreenExternal(", main_cpp)

    def test_cpp_visuals_unit_tests(self):
        src_dir = REPO_ROOT / "apps/clock/src"
        with tempfile.TemporaryDirectory() as tmp:
            exe = os.path.join(tmp, "clock_visuals_test")
            comp = subprocess.run(
                [
                    "c++", "-std=c++11", "-Wall", "-Wextra", "-Werror",
                    f"-I{src_dir}",
                    str(REPO_ROOT / "tests/test_clock_visuals.cpp"),
                    str(src_dir / "ClockVisuals.cpp"),
                    "-o", exe,
                ],
                capture_output=True,
                text=True,
            )
            self.assertEqual(comp.returncode, 0, msg=f"Compile failed:\n{comp.stderr}")
            run = subprocess.run([exe], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, msg=f"Run failed:\n{run.stderr}\n{run.stdout}")
            self.assertIn("Clock visuals C++ host tests passed!", run.stdout)

    def test_packaged_clock_integrity(self):
        pkg_dir = REPO_ROOT / "dist/sd/apps/clock"
        manifest_path = pkg_dir / "manifest.json"
        bin_path = pkg_dir / "app.bin"
        self.assertTrue(manifest_path.is_file(), "dist/sd/apps/clock/manifest.json missing")
        self.assertTrue(bin_path.is_file(), "dist/sd/apps/clock/app.bin missing")
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        data = bin_path.read_bytes()
        self.assertEqual(manifest["id"], "clock")
        self.assertEqual(data[0], 0xE9)
        self.assertEqual(manifest["size"], len(data))
        self.assertEqual(manifest["sha256"], hashlib.sha256(data).hexdigest())


if __name__ == "__main__":
    unittest.main(verbosity=2)
