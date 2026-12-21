"""Bounds and real Mbed TLS regression tests for the RSS trust-anchor repair."""

import os
from pathlib import Path
import subprocess
import sys
import unittest

from test_rss_reader_contract import compile_and_run

ROOT = Path(__file__).resolve().parents[1]


class TestRssTls(unittest.TestCase):
    def test_bundle_bounds_and_embedded_roots(self):
        compile_and_run(
            ["tests/test_rss_tls_bundle.cpp", "apps/rss-reader/src/TlsRootBundle.cpp"],
            [ROOT / "apps/rss-reader/src"], "rss_tls_bundle_test",
            "RSS TLS bundle bounds tests passed!",
        )

    def test_native_cross_signed_roots_and_negative_security_cases(self):
        cache = Path(os.environ.get("RSS_TLS_NATIVE_CACHE", ROOT / ".pio/rss-tls-native"))
        if not (cache / "mbedtls-2.28.7.tar.gz").is_file():
            self.skipTest("Prepare native TLS tests with python3 tools/test_rss_tls_native.py")
        subprocess.run([sys.executable, str(ROOT / "tools/test_rss_tls_native.py"),
                        "--cache", str(cache), "--no-download"], cwd=ROOT, check=True)
