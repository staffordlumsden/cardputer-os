import importlib.util
from pathlib import Path
import tempfile
import unittest


MODULE_PATH = Path(__file__).parents[1] / "tools" / "device_recovery.py"
SPEC = importlib.util.spec_from_file_location("device_recovery", MODULE_PATH)
device_recovery = importlib.util.module_from_spec(SPEC)
assert SPEC.loader is not None
SPEC.loader.exec_module(device_recovery)


class DeviceRecoveryTests(unittest.TestCase):
    def test_python_from_script_shebang(self):
        with tempfile.TemporaryDirectory() as directory:
            interpreter = Path(directory) / "python"
            interpreter.write_text("", encoding="utf-8")
            script = Path(directory) / "pio"
            script.write_text(f"#!{interpreter}\n", encoding="utf-8")
            self.assertEqual(
                device_recovery.python_from_script_shebang(script),
                str(interpreter),
            )

            script.write_text("#!/usr/bin/env python3\n", encoding="utf-8")
            self.assertIsNone(device_recovery.python_from_script_shebang(script))

    def test_parse_mac(self):
        output = "Chip is ESP32-S3\nMAC: 00:11:22:33:44:55\n"
        self.assertEqual(device_recovery.parse_mac(output), "00:11:22:33:44:55")

    def test_parse_flash_size(self):
        self.assertEqual(
            device_recovery.parse_flash_size("Detected flash size: 8MB\n"),
            8 * 1024 * 1024,
        )
        self.assertEqual(
            device_recovery.parse_flash_size("Detected flash size: 512KB\n"),
            512 * 1024,
        )

    def test_verify_backup_rejects_wrong_size(self):
        with tempfile.TemporaryDirectory() as directory:
            image = Path(directory) / "cardputer-adv-full-flash-8MiB.bin"
            image.write_bytes(b"not a full flash image")
            with self.assertRaises(device_recovery.RecoveryError):
                device_recovery.verify_backup_file(image)

    def test_backup_images_newest_first(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            older = root / "older" / "cardputer-adv-full-flash-8MiB.bin"
            newer = root / "newer" / "cardputer-adv-full-flash-8MiB.bin"
            older.parent.mkdir()
            newer.parent.mkdir()
            older.write_bytes(b"old")
            newer.write_bytes(b"new")
            older.touch()
            newer.touch()
            older_mtime = older.stat().st_mtime - 10
            import os

            os.utime(older, (older_mtime, older_mtime))
            self.assertEqual(device_recovery.backup_images(root), [newer, older])


if __name__ == "__main__":
    unittest.main()
