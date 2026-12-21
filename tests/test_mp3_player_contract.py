#!/usr/bin/env python3
"""Contract and compiled C++ host tests for the Cardputer ADV MP3 Player."""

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


class TestMp3PlayerContract(unittest.TestCase):
    def test_mp3_player_supports_reverse_playback_sort(self):
        manifest = json.loads(
            (REPO_ROOT / "apps/mp3-player/manifest.json").read_text(encoding="utf-8")
        )
        self.assertEqual(package_app.validate_manifest(manifest), [])
        self.assertEqual(manifest["id"], "mp3-player")

        main_cpp = (REPO_ROOT / "apps/mp3-player/src/main.cpp").read_text(encoding="utf-8")
        self.assertIn("gReverseOrder", main_cpp)
        self.assertIn("toggleSortOrder()", main_cpp)
        self.assertIn("comparePathCaseInsensitive", main_cpp)
        self.assertIn("ORDER: Z-A (REV)", main_cpp)
        self.assertIn("AppLifecycle::commitCooperativeRecovery()", main_cpp)
        self.assertIn("gDisplay.renderExternal(", main_cpp)

    def test_packaged_mp3_player_integrity(self):
        pkg_dir = REPO_ROOT / "dist/sd/apps/mp3-player"
        manifest_path = pkg_dir / "manifest.json"
        binary_path = pkg_dir / "app.bin"
        self.assertTrue(manifest_path.is_file(), "Packaged manifest.json missing")
        self.assertTrue(binary_path.is_file(), "Packaged app.bin missing")
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        self.assertEqual(package_app.validate_manifest(manifest), [])
        size, sha256 = package_app.validate_app_binary(str(binary_path))
        self.assertEqual(manifest["size"], size)
        self.assertEqual(manifest["sha256"], sha256)

    def test_cpp_order_unit_tests(self):
        src_dir = REPO_ROOT / "apps/mp3-player/src"
        with tempfile.TemporaryDirectory() as tmp:
            exe = os.path.join(tmp, "mp3_order_test")
            comp = subprocess.run(
                [
                    "c++", "-std=c++11", "-Wall", "-Wextra", "-Werror",
                    f"-I{src_dir}",
                    str(REPO_ROOT / "tests/test_mp3_player_order.cpp"),
                    "-o", exe,
                ],
                capture_output=True,
                text=True,
            )
            self.assertEqual(comp.returncode, 0, msg=f"Compile failed:\n{comp.stderr}")
            run = subprocess.run([exe], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, msg=f"Run failed:\n{run.stderr}\n{run.stdout}")
            self.assertIn("MP3 Player order C++ tests passed!", run.stdout)


if __name__ == "__main__":
    unittest.main(verbosity=2)
