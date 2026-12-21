#!/usr/bin/env python3
"""Static contract tests for the ADV Console USB mass-storage tool."""

from pathlib import Path
import unittest


REPO_ROOT = Path(__file__).resolve().parents[1]


class TestUsbMassStorageContract(unittest.TestCase):
    def test_launcher_uses_runtime_usb_takeover(self):
        platformio = (REPO_ROOT / "platformio.ini").read_text(encoding="utf-8")
        launcher = platformio.split("[env:launcher-cardputer-adv]", 1)[1].split(
            "[env:app-display-test]", 1
        )[0]
        self.assertNotIn("-DARDUINO_USB_MODE=0", launcher)
        service = (REPO_ROOT / "sdk/usb/src/UsbMassStorageManager.cpp").read_text(
            encoding="utf-8"
        )
        self.assertIn("usb_new_phy", service)
        self.assertIn("tusb_init", service)
        self.assertIn("Serial.end()", service)
        self.assertIn("Serial.begin(115200)", service)

    def test_launcher_replaces_storage_with_usb(self):
        ui = (REPO_ROOT / "launcher/src/PhosphorUi.h").read_text(encoding="utf-8")
        icons = (REPO_ROOT / "Icons.svg").read_text(encoding="utf-8")
        self.assertIn("Usb", ui)
        self.assertNotIn("Storage", ui)
        self.assertIn(">USB<", icons)
        self.assertNotIn(">STORAGE<", icons)

    def test_storage_excludes_fatfs_during_host_ownership(self):
        storage = (REPO_ROOT / "sdk/storage/src/StorageManager.cpp").read_text(
            encoding="utf-8"
        )
        self.assertIn("usbOwned_ = true", storage)
        self.assertIn("if (!mounted_ || usbOwned_)", storage)
        self.assertIn("SD.end()", storage)
        self.assertIn("SD.begin(kSdCsPin, spi_, mountFrequencyHz_)", storage)

    def test_usb_service_requires_safe_eject(self):
        service = (REPO_ROOT / "sdk/usb/src/UsbMassStorageManager.cpp").read_text(
            encoding="utf-8"
        )
        self.assertIn("if (connected()) return false", service)
        self.assertIn("tud_disconnect()", service)
        self.assertIn("storage_->endUsbAccess()", service)


if __name__ == "__main__":
    unittest.main(verbosity=2)
