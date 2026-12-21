#!/usr/bin/env python3
"""Static contract & C++ unit tests for the standalone SD Voice Memo app."""

import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


REPO_ROOT = Path(__file__).resolve().parents[1]


class TestVoiceMemoAppContract(unittest.TestCase):
    def test_voice_memo_is_standalone_sd_app(self):
        manifest_path = REPO_ROOT / "apps/voice-memo/manifest.json"
        self.assertTrue(manifest_path.is_file(), "apps/voice-memo/manifest.json missing")
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        self.assertEqual(manifest["schema_version"], 1)
        self.assertEqual(manifest["id"], "voice-memo")
        self.assertEqual(manifest["target"], "cardputer-adv")
        self.assertEqual(manifest["binary"], "app.bin")
        self.assertTrue(manifest["external_display"])
        self.assertTrue(manifest["internal_display"])

        platformio = (REPO_ROOT / "platformio.ini").read_text(encoding="utf-8")
        self.assertIn("[env:app-voice-memo]", platformio)
        self.assertIn("+<apps/voice-memo/src/>", platformio)
        self.assertIn("pre:tools/pio_guard.py", platformio)

    def test_voice_memo_mic_sd_and_playback_contracts(self):
        main_cpp = (REPO_ROOT / "apps/voice-memo/src/main.cpp").read_text(encoding="utf-8")
        renderer_cpp = (REPO_ROOT / "apps/voice-memo/src/VoiceRenderer.cpp").read_text(encoding="utf-8")

        self.assertIn("AppLifecycle::commitCooperativeRecovery()", main_cpp)
        self.assertIn("AppLifecycle::returnToLauncher()", main_cpp)
        self.assertIn("gDisplay.renderExternal(", main_cpp)
        self.assertIn("gStorage.spiMutex()", main_cpp)
        self.assertIn("M5Cardputer.Mic.record(", main_cpp)
        self.assertIn("M5Cardputer.Speaker.playRaw(", main_cpp)
        self.assertIn("analyzeMicFrame(", main_cpp)
        self.assertIn("DOM FREQ", renderer_cpp)
        self.assertIn("SD RECORDINGS", renderer_cpp)

    def test_cpp_core_unit_tests(self):
        src_dir = REPO_ROOT / "apps/voice-memo/src"
        with tempfile.TemporaryDirectory() as tmp:
            exe = os.path.join(tmp, "voice_memo_core_test")
            comp = subprocess.run(
                [
                    "c++", "-std=c++11", "-Wall", "-Wextra", "-Werror",
                    f"-I{src_dir}",
                    str(REPO_ROOT / "tests/test_voice_memo_core.cpp"),
                    str(src_dir / "VoiceMath.cpp"),
                    "-o", exe,
                ],
                capture_output=True,
                text=True,
            )
            self.assertEqual(comp.returncode, 0, msg=f"Compile failed:\n{comp.stderr}")
            run = subprocess.run([exe], capture_output=True, text=True)
            self.assertEqual(run.returncode, 0, msg=f"Run failed:\n{run.stderr}\n{run.stdout}")
            self.assertIn("Voice Memo App C++ host tests passed!", run.stdout)

    def test_packaged_voice_memo_integrity(self):
        pkg_dir = REPO_ROOT / "dist/sd/apps/voice-memo"
        manifest_path = pkg_dir / "manifest.json"
        bin_path = pkg_dir / "app.bin"
        self.assertTrue(manifest_path.is_file(), "dist/sd/apps/voice-memo/manifest.json missing")
        self.assertTrue(bin_path.is_file(), "dist/sd/apps/voice-memo/app.bin missing")
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        data = bin_path.read_bytes()
        self.assertEqual(data[0], 0xE9)
        self.assertEqual(manifest["size"], len(data))
        self.assertEqual(manifest["sha256"], hashlib.sha256(data).hexdigest())


if __name__ == "__main__":
    unittest.main(verbosity=2)
