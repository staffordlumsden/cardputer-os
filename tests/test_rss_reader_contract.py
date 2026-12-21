#!/usr/bin/env python3
"""Static, manifest and compiled host tests for the Cardputer ADV RSS Reader through Part 5."""

import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from typing import Optional
import unittest

REPO_ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO_ROOT / "tools"))

import package_app  # noqa: E402


def find_arduinojson_headers() -> Optional[Path]:
    candidates = [
        REPO_ROOT / ".pio/libdeps/app-rss-reader/ArduinoJson/src",
        REPO_ROOT / ".pio/libdeps/app-weather/ArduinoJson/src",
    ]
    candidates.extend(sorted((REPO_ROOT / ".pio/libdeps").glob("*/ArduinoJson/src")))
    for candidate in candidates:
        if candidate.is_dir():
            return candidate
    return None


def compile_and_run(sources, include_dirs, output_name, expected_message):
    with tempfile.TemporaryDirectory() as tmp:
        exe = os.path.join(tmp, output_name)
        command = [
            "c++", "-std=c++11", "-Wall", "-Wextra", "-Werror",
            *[str(REPO_ROOT / source) for source in sources],
            "-o", exe,
        ]
        command[5:5] = [f"-I{path}" for path in include_dirs]
        comp = subprocess.run(command, capture_output=True, text=True)
        assert comp.returncode == 0, f"Compile failed:\n{comp.stderr}"
        run = subprocess.run([exe], capture_output=True, text=True)
        assert run.returncode == 0, f"Run failed:\n{run.stderr}\n{run.stdout}"
        assert expected_message in run.stdout


class TestRssReaderContract(unittest.TestCase):
    def test_rss_reader_is_standalone_sd_app(self):
        manifest_path = REPO_ROOT / "apps/rss-reader/manifest.json"
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        self.assertEqual(package_app.validate_manifest(manifest), [])
        self.assertEqual(manifest["id"], "rss-reader")
        self.assertEqual(manifest["name"], "RSS Reader")
        self.assertEqual(manifest["version"], "0.5.5")
        self.assertEqual(manifest["target"], "cardputer-adv")
        self.assertEqual(manifest["sdk_version"], 1)
        self.assertTrue(manifest["external_display"])
        self.assertTrue(manifest["internal_display"])

        platformio = (REPO_ROOT / "platformio.ini").read_text(encoding="utf-8")
        self.assertIn("[env:app-rss-reader]", platformio)
        self.assertIn("+<apps/rss-reader/src/>", platformio)
        self.assertIn("board_build.embed_files = data/cert/x509_crt_bundle.bin", platformio)
        rss_environment = platformio.split("[env:app-rss-reader]", 1)[1].split("[env:", 1)[0]
        self.assertIn("-Wl,--wrap=arduino_esp_crt_bundle_attach", rss_environment)
        self.assertEqual(platformio.count("--wrap=arduino_esp_crt_bundle_attach"), 1)
        self.assertIn("pre:tools/pio_guard.py", platformio)
        self.assertTrue((REPO_ROOT / "data/cert/x509_crt_bundle.bin").is_file())

    def test_lifecycle_network_dual_display_and_shared_bus(self):
        main_cpp = (REPO_ROOT / "apps/rss-reader/src/main.cpp").read_text(encoding="utf-8")
        renderer_h = (REPO_ROOT / "apps/rss-reader/src/RssReaderRenderer.h").read_text(
            encoding="utf-8"
        )
        network_cpp = (REPO_ROOT / "apps/rss-reader/src/FeedRefreshClient.cpp").read_text(
            encoding="utf-8"
        )
        self.assertIn("AppLifecycle::commitCooperativeRecovery()", main_cpp)
        self.assertIn("AppLifecycle::returnToLauncher()", main_cpp)
        self.assertIn("gStorage.beginBus()", main_cpp)
        self.assertIn("gStorage.begin()", main_cpp)
        self.assertIn("gNetwork.begin(true)", main_cpp)
        self.assertIn("gNetwork.update()", main_cpp)
        self.assertIn("feedRefreshInit(gCacheStore)", main_cpp)
        self.assertIn("gRssStore.save(gModel.catalog())", main_cpp)
        self.assertIn("updateArticleViewport()", main_cpp)
        self.assertIn("articleTextViewport", main_cpp)
        self.assertIn("renderInternalArticleViewport", main_cpp)
        self.assertIn("renderExternalArticleViewportCallback", main_cpp)
        self.assertIn("viewportOnlyChanged", main_cpp)
        self.assertIn("gExternalArticleDirty", main_cpp)
        self.assertIn("rss_reader::FeedRefreshResult gRefreshResult;", main_cpp)
        self.assertIn("feedRefreshPoll(gRefreshResult)", main_cpp)
        self.assertNotIn("FeedRefreshResult refreshResult", main_cpp)
        self.assertIn("rss_reader::CachedArticle gLoadedArticle;", main_cpp)
        self.assertNotIn("CachedArticle content;", main_cpp)
        self.assertIn("listOpmlDirectory()", main_cpp)
        self.assertIn("openSelectedOpmlFile()", main_cpp)
        self.assertIn("parseOpml(", main_cpp)
        self.assertIn("kOpmlMaxFileBytes", main_cpp)
        self.assertIn("gDisplay.renderExternal(rss_reader::renderExternalCallback", main_cpp)
        self.assertIn("rss_reader::renderInternal(display, context)", main_cpp)
        self.assertNotIn("gDisplay.external()->", main_cpp)
        self.assertIn("void renderInternal(", renderer_h)
        self.assertIn("void renderExternalCallback(", renderer_h)
        self.assertIn("void drawInternalNow()", main_cpp)
        self.assertIn("if (!gDisplay.isExternalReady())", main_cpp)
        self.assertIn("setCACertBundle(rootca_crt_bundle_start)", network_cpp)
        self.assertNotIn("setInsecure", network_cpp)
        fetch_start = network_cpp.index("bool fetchFeed(")
        fetch_end = network_cpp.index("bool refreshOneFeed(", fetch_start)
        self.assertNotIn("SpiBusLock", network_cpp[fetch_start:fetch_end])

    def test_fn_m_and_text_entry_contract(self):
        model_cpp = (REPO_ROOT / "apps/rss-reader/src/RssReaderModel.cpp").read_text(
            encoding="utf-8"
        )
        keyboard_cpp = (REPO_ROOT / "sdk/keyboard/src/KeyboardManager.cpp").read_text(
            encoding="utf-8"
        )
        self.assertIn("ev.fn = keys.fn", keyboard_cpp)
        self.assertIn("event.fn && event.action == InputAction::Char", model_cpp)
        self.assertIn("event.ch == 'm' || event.ch == 'M'", model_cpp)
        self.assertIn("!isTextEntryActive()", model_cpp)
        self.assertIn("character == '_' || character == '-'", model_cpp)
        self.assertIn("character == '+' || character == '='", model_cpp)

    def test_tls_and_network_policy(self):
        network_cpp = (REPO_ROOT / "apps/rss-reader/src/FeedRefreshClient.cpp").read_text(
            encoding="utf-8"
        )
        main_cpp = (REPO_ROOT / "apps/rss-reader/src/main.cpp").read_text(encoding="utf-8")
        self.assertIn("setConnectTimeout(kConnectTimeoutMs)", network_cpp)
        self.assertIn("setTimeout(kReadTimeoutMs)", network_cpp)
        self.assertIn("HTTPC_DISABLE_FOLLOW_REDIRECTS", network_cpp)
        self.assertIn("kMaxRedirects = 3", network_cpp)
        self.assertIn("FeedResponseDecoder", network_cpp)
        self.assertIn("formatFeedRefreshSummary", main_cpp)
        self.assertIn("FeedCacheStore", main_cpp)

    def test_storage_and_cache_contract_is_guarded(self):
        config_h = (REPO_ROOT / "apps/rss-reader/src/RssConfigStore.h").read_text(
            encoding="utf-8"
        )
        cache_h = (REPO_ROOT / "apps/rss-reader/src/ArticleCache.h").read_text(
            encoding="utf-8"
        )
        cache_cpp = (REPO_ROOT / "apps/rss-reader/src/ArticleCache.cpp").read_text(
            encoding="utf-8"
        )
        sd_fs = (REPO_ROOT / "apps/rss-reader/src/SdRssFileSystem.cpp").read_text(
            encoding="utf-8"
        )
        self.assertIn('"/data/rss-reader/config.json"', config_h)
        self.assertIn('"/data/rss-reader/articles.json"', cache_h)
        self.assertIn('feed-%lu.json', cache_cpp)
        self.assertIn("kRssArticlesPerFeed", cache_h)
        self.assertIn("kRssMaxIndexArticles", cache_h)
        self.assertIn("mergeAndSave", cache_cpp)
        self.assertIn("markRead", cache_cpp)
        self.assertIn("SpiBusLock", sd_fs)
        self.assertIn("ensureAppDataDir", sd_fs)
        self.assertIn("storage_.isUsbOwned()", sd_fs)
        self.assertIn("storage_.isMounted()", sd_fs)
        list_start = sd_fs.index("bool SdRssFileSystem::listDirectory(")
        self.assertIn("SpiBusLock", sd_fs[list_start:])
        self.assertIn("extensionMatches", sd_fs)

    def test_no_tls_bypass_and_bounded_opml_import(self):
        src = "\n".join(
            path.read_text(encoding="utf-8")
            for path in (REPO_ROOT / "apps/rss-reader/src").glob("*")
            if path.suffix in {".cpp", ".h"}
        )
        self.assertNotIn("setInsecure", src)
        self.assertIn("IMPORT OPML", src)
        self.assertIn("constexpr size_t kOpmlMaxFileBytes = 65536", src)
        self.assertIn("parseOpml(", src)
        self.assertNotIn("DOMParser", src)
        for forbidden in (
            "= OpmlImportData{}",
            "= ParsedFeed{}",
            "= FeedCache{}",
            "= FeedRefreshResult{}",
            "ParsedFeed parsed;",
        ):
            self.assertNotIn(forbidden, src)
        self.assertIn("std::memset(&opmlData_, 0, sizeof(opmlData_))", src)
        self.assertIn("std::memset(&out, 0, sizeof(out))", src)
        self.assertIn("std::memset(&merged, 0, sizeof(merged))", src)

    def test_both_phosphor83_layouts_and_management_screens(self):
        renderer = (REPO_ROOT / "apps/rss-reader/src/RssReaderRenderer.cpp").read_text(
            encoding="utf-8"
        )
        model = (REPO_ROOT / "apps/rss-reader/src/RssReaderModel.cpp").read_text(
            encoding="utf-8"
        )
        self.assertIn("0xFE6C", renderer)
        self.assertIn("0xFD80", renderer)
        self.assertIn("0x0820", renderer)
        self.assertIn("0xFC00", renderer)
        self.assertIn("0xFB20", renderer)
        self.assertIn("0x0800", renderer)
        self.assertIn("void renderExternalMenu", renderer)
        self.assertIn("void drawInternalMenu", renderer)
        self.assertIn("renderExternalManageFeeds", renderer)
        self.assertIn("drawInternalManageFeeds", renderer)
        self.assertIn("renderExternalFeedForm", renderer)
        self.assertIn("drawInternalFeedForm", renderer)
        self.assertIn("renderExternalDeleteConfirm", renderer)
        self.assertIn("drawInternalDeleteConfirm", renderer)
        self.assertIn("void renderExternalArticleReader", renderer)
        self.assertIn("drawInternalArticleReader", renderer)
        self.assertIn("ARTICLE READER", renderer)
        self.assertIn("drawArticleBody", renderer)
        self.assertIn("articleScrollAnchor", renderer)
        self.assertIn("renderInternalArticleViewport", renderer)
        self.assertIn("renderExternalArticleViewportCallback", renderer)
        self.assertIn("renderExternalOpmlBrowser", renderer)
        self.assertIn("renderExternalOpmlPreview", renderer)
        self.assertIn("renderExternalOpmlMapping", renderer)
        self.assertIn("renderExternalOpmlConfirm", renderer)
        self.assertIn("renderExternalOpmlResult", renderer)
        self.assertIn("drawInternalOpmlBrowser", renderer)
        self.assertIn("drawInternalOpmlPreview", renderer)
        self.assertIn("drawInternalOpmlMapping", renderer)
        self.assertIn("drawInternalOpmlConfirm", renderer)
        self.assertIn("drawInternalOpmlResult", renderer)
        self.assertIn("constexpr float kInternalContentScale = 3.0f", renderer)
        self.assertIn("constexpr float kInternalChromeScale = 2.5f", renderer)
        self.assertNotIn("void drawInternalInputField(", renderer)
        self.assertNotIn("ARTICLE READER ARRIVES IN PART 4", renderer)
        self.assertNotIn("OPML IMPORT PLACEHOLDER", renderer + model)
        self.assertNotIn("createSprite", renderer)
        internal_partial = renderer[renderer.index(
            "void renderInternalArticleViewport("
        ):]
        self.assertIn("fillRect(4, 46, 232, 68", internal_partial)
        self.assertNotIn("fillScreen", internal_partial)
        external_partial = renderer[renderer.index(
            "void renderExternalArticleViewportCallback("
        ):]
        self.assertIn("fillRect(20, 87, 280, 108", external_partial)
        self.assertNotIn("fillScreen", external_partial)
        internal_reader_start = renderer.index("void drawInternalArticleReader(")
        internal_reader_end = renderer.index("void drawInternalManageFeeds(", internal_reader_start)
        internal_reader = renderer[internal_reader_start:internal_reader_end]
        self.assertIn("if (context.externalReady)", internal_reader)
        self.assertIn("drawInternalArticleReadingBody(display, palette, context)",
                      internal_reader)
        self.assertIn("drawArticleBody(display, model, false", renderer)
        for label in (
            "ALL FEEDS",
            "CATEGORIES",
            "SELECT FEED",
            "ADD FEED",
            "MANAGE FEEDS",
            "REFRESH",
            "IMPORT OPML",
            "SETTINGS",
            "EXIT TO ADV CONSOLE",
        ):
            self.assertIn(f'"{label}"', model)

    def test_packaged_rss_reader_integrity(self):
        package = REPO_ROOT / "dist/sd/apps/rss-reader"
        manifest_path = package / "manifest.json"
        binary_path = package / "app.bin"
        bundled_opml = package / "curated_feeds.opml"
        source_opml = REPO_ROOT / "apps/rss-reader/curated_feeds.opml"

        self.assertTrue(manifest_path.is_file())
        self.assertTrue(binary_path.is_file())
        self.assertTrue(bundled_opml.is_file())
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        self.assertEqual(package_app.validate_manifest(manifest), [])
        self.assertEqual(manifest["id"], "rss-reader")
        self.assertEqual(manifest["version"], "0.5.5")
        self.assertEqual(manifest["binary"], "app.bin")

        binary = binary_path.read_bytes()
        self.assertEqual(binary[0], 0xE9)
        self.assertEqual(len(binary), manifest["size"])
        self.assertEqual(hashlib.sha256(binary).hexdigest(), manifest["sha256"])
        self.assertEqual(bundled_opml.read_bytes(), source_opml.read_bytes())

    def test_cpp_catalog_unit_tests(self):
        compile_and_run(
            ["tests/test_rss_reader_catalog.cpp", "apps/rss-reader/src/RssCatalog.cpp"],
            [REPO_ROOT / "apps/rss-reader/src"],
            "rss_reader_catalog_test",
            "RSS Reader catalog C++ host tests passed!",
        )

    def test_cpp_navigation_and_form_unit_tests(self):
        compile_and_run(
            [
                "tests/test_rss_reader_model.cpp",
                "apps/rss-reader/src/RssCatalog.cpp",
                "apps/rss-reader/src/RssReaderModel.cpp",
                "apps/rss-reader/src/FeedParser.cpp",
                "apps/rss-reader/src/ArticleTextLayout.cpp",
                "apps/rss-reader/src/OpmlParser.cpp",
            ],
            [REPO_ROOT / "apps/rss-reader/src"],
            "rss_reader_model_test",
            "RSS Reader navigation C++ host tests passed!",
        )

    def test_cpp_article_layout_unit_tests(self):
        compile_and_run(
            ["tests/test_rss_article_layout.cpp", "apps/rss-reader/src/ArticleTextLayout.cpp"],
            [REPO_ROOT / "apps/rss-reader/src"],
            "rss_reader_article_layout_test",
            "RSS Reader article layout C++ host tests passed!",
        )

    def test_cpp_opml_parser_unit_tests(self):
        compile_and_run(
            [
                "tests/test_rss_opml_parser.cpp",
                "apps/rss-reader/src/OpmlParser.cpp",
                "apps/rss-reader/src/RssCatalog.cpp",
            ],
            [REPO_ROOT / "apps/rss-reader/src"],
            "rss_reader_opml_parser_test",
            "RSS Reader OPML parser C++ host tests passed!",
        )

    def test_cpp_feed_parser_fixture_tests(self):
        compile_and_run(
            ["tests/test_rss_feed_parser.cpp", "apps/rss-reader/src/FeedParser.cpp"],
            [REPO_ROOT / "apps/rss-reader/src"],
            "rss_reader_feed_parser_test",
            "RSS/Atom feed parser C++ host tests passed!",
        )

    def test_cpp_fetch_utility_tests(self):
        compile_and_run(
            ["tests/test_rss_fetch_utils.cpp", "apps/rss-reader/src/FeedFetchUtils.cpp"],
            [REPO_ROOT / "apps/rss-reader/src"],
            "rss_reader_fetch_utils_test",
            "RSS fetch utility C++ host tests passed!",
        )

    def test_cpp_streaming_feed_and_http_framing(self):
        compile_and_run(
            [
                "tests/test_rss_feed_stream.cpp",
                "apps/rss-reader/src/FeedParser.cpp",
                "apps/rss-reader/src/FeedStreamParser.cpp",
                "apps/rss-reader/src/FeedResponseDecoder.cpp",
            ],
            [REPO_ROOT / "apps/rss-reader/src"],
            "rss_reader_stream_test",
            "RSS streaming parser and HTTP framing tests passed!",
        )

    def test_cpp_http_refresh_and_failures(self):
        json_headers = find_arduinojson_headers()
        if json_headers is None:
            self.skipTest("ArduinoJson PlatformIO dependency is required")
        compile_and_run(
            [
                "tests/test_rss_refresh_http.cpp",
                "apps/rss-reader/src/FeedParser.cpp",
                "apps/rss-reader/src/FeedStreamParser.cpp",
                "apps/rss-reader/src/FeedResponseDecoder.cpp",
                "apps/rss-reader/src/FeedRefreshStatus.cpp",
                "apps/rss-reader/src/FeedFetchUtils.cpp",
                "apps/rss-reader/src/ArticleCache.cpp",
                "apps/rss-reader/src/RssConfigStore.cpp",
                "apps/rss-reader/src/RssCatalog.cpp",
            ],
            [REPO_ROOT / "tests/fakes/rss_http", REPO_ROOT / "apps/rss-reader/src", json_headers],
            "rss_reader_http_refresh_test",
            "RSS HTTP refresh and failure tests passed!",
        )

    def test_cpp_cache_unit_tests(self):
        json_headers = find_arduinojson_headers()
        if json_headers is None:
            self.skipTest("ArduinoJson PlatformIO dependency is required")
        src_dir = REPO_ROOT / "apps/rss-reader/src"
        compile_and_run(
            [
                "tests/test_rss_cache.cpp",
                "apps/rss-reader/src/RssCatalog.cpp",
                "apps/rss-reader/src/FeedParser.cpp",
                "apps/rss-reader/src/RssConfigStore.cpp",
                "apps/rss-reader/src/ArticleCache.cpp",
            ],
            [src_dir, json_headers],
            "rss_reader_cache_test",
            "RSS Reader cache C++ host tests passed!",
        )

    def test_cpp_persistence_unit_tests(self):
        json_headers = find_arduinojson_headers()
        if json_headers is None:
            self.skipTest("ArduinoJson PlatformIO dependency is required")
        src_dir = REPO_ROOT / "apps/rss-reader/src"
        compile_and_run(
            [
                "tests/test_rss_reader_persistence.cpp",
                "apps/rss-reader/src/RssCatalog.cpp",
                "apps/rss-reader/src/RssConfigStore.cpp",
            ],
            [src_dir, json_headers],
            "rss_reader_persistence_test",
            "RSS Reader persistence C++ host tests passed!",
        )


if __name__ == "__main__":
    unittest.main(verbosity=2)
