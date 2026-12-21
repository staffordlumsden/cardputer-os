#!/usr/bin/env python3
"""
Host-side static and unit tests for Cardputer OS (Milestone 0.1 & 0.2).
Verifies partition alignment/bounds, manifest validation, path traversal checks,
pin conflict rules, and app binary header checks.
"""
import csv
import json
import os
import sys
import tempfile
import unittest

REPO_ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
sys.path.insert(0, os.path.join(REPO_ROOT, "tools"))

import package_app  # noqa: E402

FLASH_SIZE_BYTES = 0x800000  # 8 MiB
APP_ALIGN_BYTES = 0x10000    # 64 KiB
RESERVED_PINS = {8, 9, 10, 11, 12, 33, 34, 35, 36, 37, 38, 41, 42, 43, 44, 46}


def parse_partitions(csv_path: str) -> list[dict]:
    rows = []
    with open(csv_path, "r", encoding="utf-8") as f:
        for line in f:
            stripped = line.strip()
            if not stripped or stripped.startswith("#"):
                continue
            parts = [p.strip() for p in stripped.split(",")]
            rows.append({
                "name": parts[0],
                "type": parts[1],
                "subtype": parts[2],
                "offset": int(parts[3], 0),
                "size": int(parts[4], 0),
            })
    return rows


def validate_display_pins(pins: dict) -> bool:
    for key in ("cs", "dc", "rst"):
        val = pins[key]
        if val in RESERVED_PINS:
            return False
    if len({pins["cs"], pins["dc"], pins["rst"]}) != 3:
        return False
    return pins["cs"] == 5 and (pins["dc"], pins["rst"]) in {(6, 3), (15, 13)}


class TestCardputerOS(unittest.TestCase):
    def test_partitions_fixed_layout(self):
        parts = parse_partitions(os.path.join(REPO_ROOT, "partitions.csv"))
        names = [p["name"] for p in parts]
        self.assertEqual(names, ["nvs", "otadata", "factory", "ota_0", "storage"])

        # Verify no overlaps and exact 8 MiB end-of-flash
        prev_end = 0x9000
        for p in parts:
            self.assertGreaterEqual(p["offset"], prev_end, f"Overlap in {p['name']}")
            if p["type"] == "app":
                self.assertEqual(p["offset"] % APP_ALIGN_BYTES, 0, f"{p['name']} not 64 KiB aligned")
            prev_end = p["offset"] + p["size"]

        self.assertEqual(prev_end, FLASH_SIZE_BYTES)
        by_name = {p["name"]: p for p in parts}
        self.assertEqual(by_name["factory"]["offset"], 0x10000)
        self.assertEqual(by_name["factory"]["size"], 0x200000)
        self.assertEqual(by_name["ota_0"]["offset"], 0x210000)
        self.assertEqual(by_name["ota_0"]["size"], 0x500000)

    def test_display_test_manifest_valid(self):
        manifest_path = os.path.join(REPO_ROOT, "apps", "display-test", "manifest.json")
        with open(manifest_path, "r", encoding="utf-8") as f:
            manifest = json.load(f)
        self.assertEqual(package_app.validate_manifest(manifest), [])

    def test_file_server_manifest_valid(self):
        manifest_path = os.path.join(REPO_ROOT, "apps", "file-server", "manifest.json")
        with open(manifest_path, "r", encoding="utf-8") as f:
            manifest = json.load(f)
        self.assertEqual(package_app.validate_manifest(manifest), [])

    def test_clock_manifest_valid(self):
        manifest_path = os.path.join(REPO_ROOT, "apps", "clock", "manifest.json")
        with open(manifest_path, "r", encoding="utf-8") as f:
            manifest = json.load(f)
        self.assertEqual(package_app.validate_manifest(manifest), [])

    def test_packaged_file_server_integrity(self):
        root = os.path.join(REPO_ROOT, "dist", "sd", "apps", "file-server")
        manifest_path = os.path.join(root, "manifest.json")
        binary_path = os.path.join(root, "app.bin")
        with open(manifest_path, "r", encoding="utf-8") as f:
            manifest = json.load(f)
        self.assertEqual(package_app.validate_manifest(manifest), [])
        size, sha256 = package_app.validate_app_binary(binary_path)
        self.assertEqual(manifest["size"], size)
        self.assertEqual(manifest["sha256"], sha256)

    def test_packaged_weather_integrity(self):
        root = os.path.join(REPO_ROOT, "dist", "sd", "apps", "weather")
        manifest_path = os.path.join(root, "manifest.json")
        binary_path = os.path.join(root, "app.bin")
        with open(manifest_path, "r", encoding="utf-8") as f:
            manifest = json.load(f)
        self.assertEqual(package_app.validate_manifest(manifest), [])
        size, sha256 = package_app.validate_app_binary(binary_path)
        self.assertEqual(manifest["size"], size)
        self.assertEqual(manifest["sha256"], sha256)

    def test_manifest_rejects_path_traversal(self):
        bad = {
            "schema_version": 1,
            "id": "../evil",
            "target": "cardputer-adv",
            "binary": "../app.bin",
            "sdk_version": 1,
        }
        errors = package_app.validate_manifest(bad)
        self.assertGreaterEqual(len(errors), 2)

    def test_pin_conflict_validation(self):
        proposed = {"sck": 40, "mosi": 14, "miso": -1, "cs": 5, "dc": 6, "rst": 3}
        self.assertTrue(validate_display_pins(proposed))

        guicmg = dict(proposed, dc=15, rst=13)
        self.assertTrue(validate_display_pins(guicmg))

        sd_cs_bad = dict(proposed, cs=12)
        self.assertFalse(validate_display_pins(sd_cs_bad))

        dup_bad = dict(proposed, dc=5)
        self.assertFalse(validate_display_pins(dup_bad))

    def test_binary_header_and_size_checks(self):
        with tempfile.TemporaryDirectory() as tmp:
            good_bin = os.path.join(tmp, "good.bin")
            with open(good_bin, "wb") as f:
                f.write(b"\xE9\x00\x00\x00" + b"\x00" * 1020)
            size, sha = package_app.validate_app_binary(good_bin)
            self.assertEqual(size, 1024)
            self.assertEqual(len(sha), 64)

            bad_bin = os.path.join(tmp, "bad.bin")
            with open(bad_bin, "wb") as f:
                f.write(b"\x00\x00\x00\x00")
            with self.assertRaises(ValueError):
                package_app.validate_app_binary(bad_bin)


if __name__ == "__main__":
    unittest.main(verbosity=2)
