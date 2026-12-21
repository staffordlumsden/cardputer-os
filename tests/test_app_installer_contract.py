#!/usr/bin/env python3
"""Static contract tests for the ADV Console SD app installer."""

from pathlib import Path
import unittest


REPO_ROOT = Path(__file__).resolve().parents[1]


class TestAppInstallerContract(unittest.TestCase):
    def test_apps_icon_wired_in_launcher(self):
        ui = (REPO_ROOT / "launcher/src/PhosphorUi.h").read_text(encoding="utf-8")
        launcher = (REPO_ROOT / "launcher/src/main.cpp").read_text(encoding="utf-8")
        self.assertIn("Apps,", ui)
        self.assertIn("ConsoleIcon::Apps", launcher)
        self.assertIn("openAppsTool()", launcher)
        self.assertIn("drawAppsTool(LovyanGFX& d)", launcher)
        self.assertIn("gInstaller.begin(gStorage)", launcher)

    def test_installer_uses_spi_lock_ota_and_readback_sha256(self):
        installer = (REPO_ROOT / "sdk/installer/src/AppInstaller.cpp").read_text(
            encoding="utf-8"
        )
        self.assertIn("SpiBusLock lock(storage_->spiMutex())", installer)
        self.assertIn("esp_ota_begin(", installer)
        self.assertIn("esp_ota_write(", installer)
        self.assertIn("esp_ota_end(", installer)
        self.assertIn("esp_partition_read(", installer)
        self.assertIn("digestsEqual(flashDigest, expectedDigest)", installer)
        self.assertIn('AppLifecycle::launchOtaPartition("ota_0")', installer)

    def test_manifest_checks_magic_size_and_target(self):
        manifest_cpp = (REPO_ROOT / "sdk/installer/src/AppManifest.cpp").read_text(
            encoding="utf-8"
        )
        installer = (REPO_ROOT / "sdk/installer/src/AppInstaller.cpp").read_text(
            encoding="utf-8"
        )
        self.assertIn("cardputer-adv", manifest_cpp)
        self.assertIn("kEspImageMagic", installer)
        self.assertIn("bf.size() != entry.manifest.size", installer)

    def test_catalogue_copies_sd_filename_before_closing_file(self):
        installer = (REPO_ROOT / "sdk/installer/src/AppInstaller.cpp").read_text(
            encoding="utf-8"
        )
        copy_at = installer.index("copyBounded(folderName")
        close_at = installer.index("child.close();", copy_at)
        self.assertLess(copy_at, close_at)

    def test_network_and_server_diagnostics_are_visible(self):
        network = (REPO_ROOT / "sdk/network/src/NetworkManager.cpp").read_text(
            encoding="utf-8"
        )
        app = (REPO_ROOT / "apps/file-server/src/main.cpp").read_text(encoding="utf-8")
        self.assertIn("[wifi] connected", network)
        self.assertIn("[files] listening url=", app)


if __name__ == "__main__":
    unittest.main(verbosity=2)
