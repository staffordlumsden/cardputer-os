#!/usr/bin/env python3
"""Static contract & C++ unit tests for the standalone SD Tamagotchi app."""

import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


REPO_ROOT = Path(__file__).resolve().parents[1]


class TestTamagotchiAppContract(unittest.TestCase):
    def test_tamagotchi_is_standalone_sd_app(self):
        manifest_path = REPO_ROOT / "apps/tamagotchi/manifest.json"
        self.assertTrue(manifest_path.is_file(), "apps/tamagotchi/manifest.json missing")
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        self.assertEqual(manifest["schema_version"], 1)
        self.assertEqual(manifest["id"], "tamagotchi")
        self.assertEqual(manifest["target"], "cardputer-adv")
        self.assertEqual(manifest["binary"], "app.bin")
        self.assertTrue(manifest["external_display"])
        self.assertTrue(manifest["internal_display"])

        platformio = (REPO_ROOT / "platformio.ini").read_text(encoding="utf-8")
        self.assertIn("[env:app-tamagotchi]", platformio)
        self.assertIn("+<apps/tamagotchi/src/>", platformio)
        self.assertIn("pre:tools/pio_guard.py", platformio)

    def test_tamagotchi_palette_3d_wireframe_and_sd_persistence(self):
        main_cpp = (REPO_ROOT / "apps/tamagotchi/src/main.cpp").read_text(encoding="utf-8")
        types_h = (REPO_ROOT / "apps/tamagotchi/src/TamaTypes.h").read_text(encoding="utf-8")
        renderer_cpp = (REPO_ROOT / "apps/tamagotchi/src/TamaRenderer.cpp").read_text(encoding="utf-8")

        # Cooperative recovery, shared-bus discipline, and SD persistence
        self.assertIn("AppLifecycle::commitCooperativeRecovery()", main_cpp)
        self.assertIn("AppLifecycle::returnToLauncher()", main_cpp)
        self.assertIn("gDisplay.renderExternal(", main_cpp)
        self.assertIn("gStorage.spiMutex()", main_cpp)
        self.assertIn("ensureAppDataDir(", main_cpp)
        self.assertIn("save.json", main_cpp)

        # Strictly constrained 4-colour Orange Phosphor palette
        self.assertIn("0xFE6C", types_h)
        self.assertIn("0xFD80", types_h)
        self.assertIn("0xC3C3", types_h)
        self.assertIn("0x7A21", types_h)
        for forbidden in ("0xFC00", "0xFB20", "0xCA60", "0x7980", "0x3900", "0x38C0", "0x0820", "0x0800"):
            self.assertNotIn(forbidden, types_h)
            self.assertNotIn(forbidden, renderer_cpp)

        self.assertIn("projectTamaScene3D(", renderer_cpp)
        self.assertIn("setColorDepth(4)", renderer_cpp)

    def test_cpp_core_unit_tests(self):
        src_dir = REPO_ROOT / "apps/tamagotchi/src"
        with tempfile.TemporaryDirectory() as tmp:
            exe = os.path.join(tmp, "tama_core_test")
            comp = subprocess.run(
                [
                    "c++", "-std=c++11", "-Wall", "-Wextra", "-Werror",
                    f"-I{src_dir}",
                    str(REPO_ROOT / "tests/test_tamagotchi_core.cpp"),
                    str(src_dir / "TamaEngine.cpp"),
                    str(src_dir / "Tama3D.cpp"),
                    "-o", exe,
                ],
                capture_output=True,
                text=True,
            )
            self.assertEqual(comp.returncode, 0, msg=f"Compile failed:\n{comp.stderr}")
            run = subprocess.run([exe], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, msg=f"Run failed:\n{run.stderr}\n{run.stdout}")
            self.assertIn("Tamagotchi App C++ host tests passed!", run.stdout)

    def test_packaged_tamagotchi_integrity(self):
        pkg_dir = REPO_ROOT / "dist/sd/apps/tamagotchi"
        manifest_path = pkg_dir / "manifest.json"
        bin_path = pkg_dir / "app.bin"
        self.assertTrue(manifest_path.is_file(), "dist/sd/apps/tamagotchi/manifest.json missing")
        self.assertTrue(bin_path.is_file(), "dist/sd/apps/tamagotchi/app.bin missing")
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        data = bin_path.read_bytes()
        self.assertEqual(data[0], 0xE9)
        self.assertEqual(manifest["size"], len(data))
        self.assertEqual(manifest["sha256"], hashlib.sha256(data).hexdigest())


if __name__ == "__main__":
    unittest.main(verbosity=2)
