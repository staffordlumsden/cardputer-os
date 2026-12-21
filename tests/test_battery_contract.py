#!/usr/bin/env python3
"""Static contract & C++ unit tests for the standalone SD Battery app."""

import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


REPO_ROOT = Path(__file__).resolve().parents[1]


class TestBatteryAppContract(unittest.TestCase):
    def test_battery_is_standalone_sd_app(self):
        manifest_path = REPO_ROOT / "apps/battery/manifest.json"
        self.assertTrue(manifest_path.is_file(), "apps/battery/manifest.json missing")
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        self.assertEqual(manifest["schema_version"], 1)
        self.assertEqual(manifest["id"], "battery")
        self.assertEqual(manifest["target"], "cardputer-adv")
        self.assertEqual(manifest["binary"], "app.bin")
        self.assertTrue(manifest["external_display"])
        self.assertTrue(manifest["internal_display"])

        platformio = (REPO_ROOT / "platformio.ini").read_text(encoding="utf-8")
        self.assertIn("[env:app-battery]", platformio)
        self.assertIn('+<apps/battery/src/>', platformio)
        self.assertIn('pre:tools/pio_guard.py', platformio)

    def test_battery_readouts_accelerometer_and_orange_phosphor83(self):
        main_cpp = (REPO_ROOT / "apps/battery/src/main.cpp").read_text(encoding="utf-8")
        renderer_h = (REPO_ROOT / "apps/battery/src/BatteryRenderer.h").read_text(encoding="utf-8")
        renderer_cpp = (REPO_ROOT / "apps/battery/src/BatteryRenderer.cpp").read_text(encoding="utf-8")

        # Cooperative recovery & shared-bus discipline
        self.assertIn("AppLifecycle::commitCooperativeRecovery()", main_cpp)
        self.assertIn("AppLifecycle::returnToLauncher()", main_cpp)
        self.assertIn("gDisplay.renderExternal(", main_cpp)
        self.assertIn("gStorage.spiMutex()", main_cpp)

        # Required battery telemetry sources + accelerometer
        self.assertIn("analogReadMilliVolts(kBatteryAdcPin)", main_cpp)
        self.assertIn("M5Cardputer.Power.getBatteryVoltage()", main_cpp)
        self.assertIn("M5Cardputer.Power.getBatteryLevel()", main_cpp)
        self.assertIn("M5.Imu.getAccel(", main_cpp)

        # Orange PHOSPHOR/83 calibrated external palette & 4-bit region sprite
        self.assertIn("0xFC00", renderer_h)
        self.assertIn("0xFB20", renderer_h)
        self.assertIn("0xCA60", renderer_h)
        self.assertIn("0x0800", renderer_h)
        self.assertIn("batterySprite_.setColorDepth(4)", renderer_cpp)
        self.assertIn("projectBattery3D(", renderer_cpp)
        self.assertIn("RAW ADC / GPIO10", renderer_cpp)
        self.assertIn("VBAT (GPIO10 x2.0)", renderer_cpp)
        self.assertIn("(mv-3300)/8", renderer_cpp)

    def test_cpp_core_unit_tests(self):
        src_dir = REPO_ROOT / "apps/battery/src"
        with tempfile.TemporaryDirectory() as tmp:
            exe = os.path.join(tmp, "battery_core_test")
            comp = subprocess.run(
                [
                    "c++", "-std=c++11", "-Wall", "-Wextra", "-Werror",
                    f"-I{src_dir}",
                    str(REPO_ROOT / "tests/test_battery_core.cpp"),
                    str(src_dir / "BatteryMath.cpp"),
                    "-o", exe,
                ],
                capture_output=True,
                text=True,
            )
            self.assertEqual(comp.returncode, 0, msg=f"Compile failed:\n{comp.stderr}")
            run = subprocess.run([exe], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, msg=f"Run failed:\n{run.stderr}\n{run.stdout}")
            self.assertIn("Battery App C++ host tests passed!", run.stdout)

    def test_packaged_battery_integrity(self):
        pkg_dir = REPO_ROOT / "dist/sd/apps/battery"
        manifest_path = pkg_dir / "manifest.json"
        bin_path = pkg_dir / "app.bin"
        self.assertTrue(manifest_path.is_file(), "dist/sd/apps/battery/manifest.json missing")
        self.assertTrue(bin_path.is_file(), "dist/sd/apps/battery/app.bin missing")
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        data = bin_path.read_bytes()
        self.assertEqual(data[0], 0xE9)
        self.assertEqual(manifest["size"], len(data))
        self.assertEqual(manifest["sha256"], hashlib.sha256(data).hexdigest())


if __name__ == "__main__":
    unittest.main(verbosity=2)
