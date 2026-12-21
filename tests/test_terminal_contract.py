#!/usr/bin/env python3
"""Static and packaging contract tests for the Cardputer ADV Terminal SSH app."""

import hashlib
import json
from pathlib import Path
import sys
import unittest

REPO_ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO_ROOT / "tools"))

import package_app  # noqa: E402


class TestTerminalContract(unittest.TestCase):
    def test_terminal_manifest_and_platformio_env(self):
        manifest_path = REPO_ROOT / "apps/terminal/manifest.json"
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        self.assertEqual(package_app.validate_manifest(manifest), [])
        self.assertEqual(manifest["id"], "terminal")
        self.assertEqual(manifest["name"], "Terminal")
        self.assertEqual(manifest["version"], "0.1.3")
        self.assertEqual(manifest["category"], "Network")
        self.assertEqual(manifest["target"], "cardputer-adv")
        self.assertEqual(manifest["sdk_version"], 1)
        self.assertTrue(manifest["external_display"])
        self.assertTrue(manifest["internal_display"])

        pio = (REPO_ROOT / "platformio.ini").read_text(encoding="utf-8")
        self.assertIn("[env:app-terminal]", pio)
        self.assertIn("ewpa/LibSSH-ESP32@5.10.0", pio)
        self.assertIn("[env:app-mp3-player]", pio)
        self.assertIn("pre:tools/pio_guard.py", pio)

    def test_terminal_lifecycle_and_shared_bus_discipline(self):
        main_src = (REPO_ROOT / "apps/terminal/src/main.cpp").read_text(encoding="utf-8")
        self.assertIn("AppLifecycle::commitCooperativeRecovery()", main_src)
        self.assertIn("AppLifecycle::returnToLauncher()", main_src)
        self.assertIn("gDisplay.renderExternal(", main_src)
        self.assertIn("gStorage.beginBus()", main_src)
        self.assertNotIn("gDisplay.external()->", main_src)

        kb_src = (REPO_ROOT / "sdk/keyboard/src/KeyboardManager.cpp").read_text(encoding="utf-8")
        self.assertIn("c == ';' || c == ':'", kb_src)
        self.assertIn("c == '.' || c == '>'", kb_src)

    def test_terminal_security_invariants(self):
        storage_src = (REPO_ROOT / "apps/terminal/src/TerminalStorage.cpp").read_text(
            encoding="utf-8"
        )
        storage_hdr = (REPO_ROOT / "apps/terminal/src/TerminalStorage.h").read_text(
            encoding="utf-8"
        )
        self.assertIn('"adv_terminal"', storage_hdr)
        self.assertIn('prefs.getUChar("zoom", 1)', storage_src)
        self.assertIn('prefs.putUChar("zoom"', storage_src)

        renderer_src = (REPO_ROOT / "apps/terminal/src/TerminalRenderer.cpp").read_text(
            encoding="utf-8"
        )
        self.assertIn("ctrl.passwordBuffer().c_str()", renderer_src)
        self.assertNotIn("copyMasked(", renderer_src)
        self.assertIn('"VISIBLE"', renderer_src)
        # Ensure NVS storage never writes any password/secret key
        for line in storage_src.splitlines():
            if "prefs.put" in line:
                self.assertNotIn("pass", line.lower())
                self.assertNotIn("secret", line.lower())

        ssh_src = (REPO_ROOT / "apps/terminal/src/LibSshTransport.cpp").read_text(
            encoding="utf-8"
        )
        self.assertIn("ssh_get_server_publickey", ssh_src)
        self.assertIn("ssh_get_publickey_hash", ssh_src)
        self.assertIn("SSH_PUBLICKEY_HASH_SHA256", ssh_src)
        self.assertIn("ssh_channel_request_pty_size", ssh_src)
        self.assertIn("secureZeroMemory(localPw", ssh_src)
        fd_options = ssh_src.index("SSH_OPTIONS_FD")
        set_blocking = ssh_src.index("ssh_set_blocking(session, 0)", fd_options)
        self.assertNotIn("sock = -1", ssh_src[fd_options:set_blocking])
        self.assertIn("SSH_OPTIONS_FD does not transfer ownership", ssh_src)
        self.assertIn("while (sent < txLen)", ssh_src)
        # Ensure password variable is never printed to Serial
        for line in ssh_src.splitlines():
            if "Serial." in line:
                self.assertNotIn("localPw", line)
                self.assertNotIn("password", line.lower())

    def test_terminal_packaged_binary_matches_export(self):
        pkg_dir = REPO_ROOT / "dist/sd/apps/terminal"
        pkg_manifest = json.loads((pkg_dir / "manifest.json").read_text(encoding="utf-8"))
        source_manifest = json.loads(
            (REPO_ROOT / "apps/terminal/manifest.json").read_text(encoding="utf-8")
        )
        pkg_bin = pkg_dir / pkg_manifest["binary"]
        exp_bin = REPO_ROOT / "dist/app-terminal/app-terminal-firmware.bin"

        self.assertEqual(package_app.validate_manifest(pkg_manifest), [])
        self.assertEqual(pkg_manifest["version"], source_manifest["version"])
        size, sha256 = package_app.validate_app_binary(str(pkg_bin))
        self.assertEqual(pkg_manifest["size"], size)
        self.assertEqual(pkg_manifest["sha256"], sha256)

        self.assertTrue(exp_bin.is_file())
        exp_bytes = exp_bin.read_bytes()
        pkg_bytes = pkg_bin.read_bytes()
        self.assertEqual(pkg_bytes, exp_bytes)
        self.assertEqual(hashlib.sha256(exp_bytes).hexdigest(), sha256)
        self.assertEqual(pkg_bytes[0], 0xE9)


if __name__ == "__main__":
    unittest.main(verbosity=2)
