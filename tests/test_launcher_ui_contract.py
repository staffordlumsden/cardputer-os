#!/usr/bin/env python3
"""Static contract tests for the persistent launcher presentation."""

import os
from pathlib import Path
import subprocess
import tempfile
import unittest


REPO_ROOT = Path(__file__).resolve().parents[1]


class TestLauncherUiContract(unittest.TestCase):
    def test_internal_icon_title_is_25_percent_larger(self):
        ui = (REPO_ROOT / "launcher/src/PhosphorUi.cpp").read_text(encoding="utf-8")
        self.assertIn("constexpr float kLabelScale = 2.5f", ui)
        self.assertIn("d.setTextSize(kLabelScale)", ui)
        self.assertIn("std::strlen(label) * 6.0f * kLabelScale", ui)

    def test_named_icons_direct_launch_sd_packages(self):
        launcher = (REPO_ROOT / "launcher/src/main.cpp").read_text(encoding="utf-8")
        self.assertIn('launchSdAppById("terminal")', launcher)
        self.assertIn('launchSdAppById("markdown-editor")', launcher)
        self.assertIn('launchSdAppById("sensors")', launcher)
        self.assertIn('launchSdAppById("clock")', launcher)
        self.assertIn('launchSdAppById("radar")', launcher)
        self.assertIn('launchSdAppById("battery")', launcher)
        self.assertIn("std::strcmp(entry->manifest.id, appId)", launcher)
        self.assertIn("entry->installedInOta0", launcher)
        self.assertIn("gInstaller.launchInstalled()", launcher)
        self.assertIn(
            "gInstaller.install(index, true, installProgressCallback, nullptr)",
            launcher,
        )
        self.assertIn("SD package not found", launcher)

    def test_system_launcher_is_hardware_with_preserved_icon(self):
        header = (REPO_ROOT / "launcher/src/PhosphorUi.h").read_text(encoding="utf-8")
        ui = (REPO_ROOT / "launcher/src/PhosphorUi.cpp").read_text(encoding="utf-8")
        self.assertIn("Hardware,", header)
        self.assertNotIn("System,", header)
        self.assertIn('case ConsoleIcon::Hardware: return "HARDWARE";', ui)
        self.assertNotIn('return "SYSTEM";', ui)
        self.assertIn("void drawSystem(", ui)
        self.assertIn("case ConsoleIcon::Hardware: drawSystem(", ui)

    def test_wireless_launcher_is_radar_with_radar_glyph(self):
        header = (REPO_ROOT / "launcher/src/PhosphorUi.h").read_text(encoding="utf-8")
        ui = (REPO_ROOT / "launcher/src/PhosphorUi.cpp").read_text(encoding="utf-8")
        self.assertIn("Radar,", header)
        self.assertNotIn("Wireless,", header)
        self.assertIn('case ConsoleIcon::Radar: return "RADAR";', ui)
        self.assertIn("void drawRadar(", ui)
        self.assertIn("case ConsoleIcon::Radar: drawRadar", ui)

    def test_settings_replaced_by_bluetooth_keyboard_pairing(self):
        header = (REPO_ROOT / "launcher/src/PhosphorUi.h").read_text(encoding="utf-8")
        ui = (REPO_ROOT / "launcher/src/PhosphorUi.cpp").read_text(encoding="utf-8")
        launcher = (REPO_ROOT / "launcher/src/main.cpp").read_text(encoding="utf-8")
        platformio = (REPO_ROOT / "platformio.ini").read_text(encoding="utf-8")

        self.assertIn("Bluetooth,", header)
        self.assertNotIn("Settings,", header)
        self.assertIn('case ConsoleIcon::Bluetooth: return "BLUETOOTH";', ui)
        self.assertNotIn('return "SETTINGS";', ui)
        self.assertIn("void drawBluetooth(", ui)
        self.assertIn("case ConsoleIcon::Bluetooth: drawBluetooth(", ui)

        # Launcher must display device names (not just addresses) and support passkey/NVS pairing.
        self.assertIn("drawBluetoothTool(", launcher)
        self.assertIn("DEVICE NAME", launcher)
        self.assertIn("dev.name", launcher)
        self.assertIn("BleKeyboardManager::instance()", launcher)

        # Exactly launcher, markdown-editor, and terminal opt into BLE keyboard support.
        self.assertEqual(platformio.count("-DCARDPUTER_ENABLE_BLE_KEYBOARD=1"), 3)
        self.assertEqual(platformio.count("h2zero/NimBLE-Arduino@1.4.3"), 3)

    def test_hid_key_decoder_cpp_unit_tests(self):
        src_dir = REPO_ROOT / "sdk/keyboard/src"
        with tempfile.TemporaryDirectory() as tmp:
            exe = os.path.join(tmp, "hid_decoder_test")
            comp = subprocess.run(
                [
                    "c++", "-std=c++11", "-Wall", "-Wextra", "-Werror",
                    f"-I{src_dir}",
                    str(REPO_ROOT / "tests/test_hid_key_decoder.cpp"),
                    str(src_dir / "HidKeyDecoder.cpp"),
                    "-o", exe,
                ],
                capture_output=True,
                text=True,
            )
            self.assertEqual(comp.returncode, 0, msg=f"Compile failed:\n{comp.stderr}")
            run = subprocess.run([exe], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, msg=f"Run failed:\n{run.stderr}\n{run.stdout}")
            self.assertIn("HID Key Decoder C++ host tests passed!", run.stdout)

    def test_power_confirmation_dialog_and_shutdown_contract(self):
        launcher = (REPO_ROOT / "launcher/src/main.cpp").read_text(encoding="utf-8")
        ui = (REPO_ROOT / "launcher/src/PhosphorUi.cpp").read_text(encoding="utf-8")
        display_mgr = (REPO_ROOT / "sdk/display/src/DisplayManager.cpp").read_text(encoding="utf-8")

        self.assertIn("ConsoleIcon::Power", launcher)
        self.assertIn("openPowerTool()", launcher)
        self.assertIn('"Shut down Cardputer ADV?"', launcher)
        self.assertIn('"Shut down Cardputer ADV?"', ui)
        self.assertIn('"[Yes]"', launcher)
        self.assertIn('"[No]"', launcher)
        self.assertIn('"[Yes]"', ui)
        self.assertIn('"[No]"', ui)
        self.assertIn("gDisplay.powerOffExternal()", launcher)
        self.assertIn("M5Cardputer.Power.powerOff()", launcher)
        self.assertIn("writeCommand(0x28)", display_mgr)
        self.assertIn("SpiBusLock lock(spiMutex_)", display_mgr)

    def test_power_dialog_cpp_unit_tests(self):
        launcher_src = REPO_ROOT / "launcher/src"
        keyboard_src = REPO_ROOT / "sdk/keyboard/src"
        with tempfile.TemporaryDirectory() as tmp:
            exe = os.path.join(tmp, "power_dialog_test")
            comp = subprocess.run(
                [
                    "c++", "-std=c++11", "-Wall", "-Wextra", "-Werror",
                    f"-I{launcher_src}",
                    f"-I{keyboard_src}",
                    str(REPO_ROOT / "tests/test_power_dialog.cpp"),
                    "-o", exe,
                ],
                capture_output=True,
                text=True,
            )
            self.assertEqual(comp.returncode, 0, msg=f"Compile failed:\n{comp.stderr}")
            run = subprocess.run([exe], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, msg=f"Run failed:\n{run.stderr}\n{run.stdout}")
            self.assertIn("Power Dialog C++ host tests passed!", run.stdout)

    def test_standby_page_top_left_copy_and_3d_cardputer_adv(self):
        launcher = (REPO_ROOT / "launcher/src/main.cpp").read_text(encoding="utf-8")
        model = (REPO_ROOT / "launcher/src/CardputerModel3D.cpp").read_text(encoding="utf-8")

        self.assertIn("projectCardputerAdv3D(", launcher)
        self.assertIn("cfg.internal_imu = true;", launcher)
        self.assertIn("M5.Imu.getAccel(", launcher)
        self.assertIn("gStandbySprite.setColorDepth(4)", launcher)
        self.assertIn('"ADV CONSOLE"', launcher)
        self.assertIn('"SELECT A TOOL ON THE"', launcher)
        self.assertIn('"INTERNAL DISPLAY"', launcher)
        self.assertIn('"TAB SWITCHES KEYBOARD FOCUS"', launcher)
        self.assertIn("kKbRows = 4", model)
        self.assertIn("kKbCols = 14", model)

    def test_cardputer_model3d_cpp_unit_tests(self):
        launcher_src = REPO_ROOT / "launcher/src"
        with tempfile.TemporaryDirectory() as tmp:
            exe = os.path.join(tmp, "cardputer_model3d_test")
            comp = subprocess.run(
                [
                    "c++", "-std=c++11", "-Wall", "-Wextra", "-Werror",
                    f"-I{launcher_src}",
                    str(REPO_ROOT / "tests/test_cardputer_model3d.cpp"),
                    str(launcher_src / "CardputerModel3D.cpp"),
                    "-o", exe,
                ],
                capture_output=True,
                text=True,
            )
            self.assertEqual(comp.returncode, 0, msg=f"Compile failed:\n{comp.stderr}")
            run = subprocess.run([exe], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, msg=f"Run failed:\n{run.stderr}\n{run.stdout}")
            self.assertIn("Cardputer ADV 3D model C++ host tests passed!", run.stdout)


if __name__ == "__main__":
    unittest.main(verbosity=2)
