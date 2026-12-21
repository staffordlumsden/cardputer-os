#!/usr/bin/env python3
"""Static contract tests for the ADV Console Wi-Fi SD-card file server."""

from pathlib import Path
import unittest


REPO_ROOT = Path(__file__).resolve().parents[1]


class TestFileServerContract(unittest.TestCase):
    def test_file_server_is_only_an_apps_package(self):
        ui = (REPO_ROOT / "launcher/src/PhosphorUi.h").read_text(encoding="utf-8")
        launcher = (REPO_ROOT / "launcher/src/main.cpp").read_text(encoding="utf-8")
        self.assertNotIn("Files,", ui)
        self.assertNotIn("ConsoleIcon::Files", launcher)
        self.assertNotIn("openFileServerPackageTool", launcher)
        self.assertNotIn("FileServerManager.h", launcher)
        self.assertNotIn("gFileServer", launcher)

    def test_file_server_uses_spi_bus_lock_and_auth(self):
        mgr = (REPO_ROOT / "sdk/fileserver/src/FileServerManager.cpp").read_text(
            encoding="utf-8"
        )
        self.assertIn("SpiBusLock lock(storage_->spiMutex())", mgr)
        self.assertIn("if (!isAuthorized(request))", mgr)
        self.assertIn("std::strcmp(target, \"/\") == 0", mgr)
        self.assertIn("kFileServerIndexHtml", mgr)
        self.assertIn('{"/health", HTTP_GET, RouteId::Health}', mgr)
        self.assertIn("httpd_start(&server_, &config)", mgr)
        self.assertIn("httpd_resp_send(request, html, strlen_P(html))", mgr)

    def test_file_server_bounded_chunk_and_progmem_html(self):
        hdr = (REPO_ROOT / "sdk/fileserver/src/FileServerManager.h").read_text(
            encoding="utf-8"
        )
        html = (REPO_ROOT / "sdk/fileserver/src/FileServerHtml.h").read_text(
            encoding="utf-8"
        )
        self.assertIn("kChunkSize = 4096", hdr)
        self.assertIn("kMaxDirEntries = 128", hdr)
        self.assertIn("PROGMEM", html)
        self.assertIn("/api/list", html)
        self.assertIn("/api/download", html)
        self.assertIn("/api/upload", html)
        self.assertIn("/api/mkdir", html)
        self.assertIn("/api/delete", html)


if __name__ == "__main__":
    unittest.main(verbosity=2)
