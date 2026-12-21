# RSS Reader 0.5.4 refresh repair — 27 November 2026

## Outcome and evidence

RSS Reader 0.5.4 handles the four reported feed responses in host
download/parser/cache tests, builds successfully, and was copied to the SD
card with byte-for-byte verification. A successful refresh on the physical
Cardputer has **not** yet been observed.

The user reported failures for ABC, SMH, Guardian and Hackaday on 0.5.3.
Host HTTPS requests to their configured URLs returned HTTP 200 with:

| Feed | Response bytes | Observed framing | Articles retained in host test |
|---|---:|---|---:|
| ABC | 85,962 | Chunked | 20 |
| SMH | 17,728 | Content-Length | 20 |
| Guardian Australia | 406,513 | Content-Length | 20 |
| Hackaday | 48,278 | Chunked | 7 |

Three responses exceeded the previous 32 KiB download cap. The previous raw
socket reader also passed HTTP chunk headers into the XML body. SMH was below
the old cap: its exact device failure remains unknown, because no Cardputer
serial port was available. Review additionally identified excessive temporary
cache allocations and two errors in failure reporting: parser errors could
appear as `CACHE: OK`, and the final batch count hid the specific error.

## Files changed for this repair

Existing application files modified (earlier Parts 1–5 were retained):

- `apps/rss-reader/manifest.json`
- `apps/rss-reader/README.md`
- `apps/rss-reader/src/FeedParser.h`
- `apps/rss-reader/src/FeedParser.cpp`
- `apps/rss-reader/src/FeedRefreshClient.h`
- `apps/rss-reader/src/FeedRefreshClient.cpp`
- `apps/rss-reader/src/ArticleCache.h`
- `apps/rss-reader/src/ArticleCache.cpp`
- `apps/rss-reader/src/RssConfigStore.h`
- `apps/rss-reader/src/SdRssFileSystem.h`
- `apps/rss-reader/src/SdRssFileSystem.cpp`
- `apps/rss-reader/src/main.cpp`

New application files:

- `apps/rss-reader/src/FeedStreamParser.h`
- `apps/rss-reader/src/FeedStreamParser.cpp`
- `apps/rss-reader/src/FeedResponseDecoder.h`
- `apps/rss-reader/src/FeedResponseDecoder.cpp`
- `apps/rss-reader/src/FeedRefreshStatus.cpp`

Tests modified or added:

- `tests/test_rss_cache.cpp`
- `tests/test_rss_reader_contract.py`
- `tests/test_rss_feed_stream.cpp`
- `tests/test_rss_refresh_http.cpp`
- `tests/fakes/rss_http/Arduino.h`
- `tests/fakes/rss_http/HTTPClient.h`
- `tests/fakes/rss_http/WiFiClient.h`
- `tests/fakes/rss_http/WiFiClientSecure.h`
- `tests/fakes/rss_http/freertos/FreeRTOS.h`
- `tests/fakes/rss_http/freertos/queue.h`
- `tests/fakes/rss_http/freertos/task.h`

Documentation modified/added:

- `README.md`
- `docs/ARCHITECTURE_AND_VALIDATION.md`
- `docs/RSS_READER_REFRESH_HANDOFF.md`

Generated firmware/package files regenerated using PlatformIO and the packager:

- `dist/app-rss-reader/app-rss-reader-firmware.bin`
- `dist/app-rss-reader/app-rss-reader-firmware.bin.sha256`
- `dist/sd/apps/rss-reader/app.bin`
- `dist/sd/apps/rss-reader/manifest.json`

The bundled `curated_feeds.opml` is byte-identical to the prior file.
Launcher/display-test build exports were compared with a pre-build snapshot;
their contents did not change. No shared SDK source, launcher source,
bootloader configuration or partition layout was changed.

## Behaviour changed

- The network worker incrementally parses RSS/Atom instead of allocating a
  complete XML response. Existing text conversion, article identifiers and
  storage formats are reused. The older bounded `parseRssAtomFeed()` API is
  retained, with fixture compatibility tests for the new streaming path.
- HTTP Content-Length, chunked bodies with extensions/trailers, and
  connection-close bodies are supported. Framing never reaches the XML parser.
- Size, idle and total-body time limits apply while data is arriving as well as
  while waiting. A stalled connection cannot trap the worker indefinitely.
- TLS verification remains enabled using the existing embedded CA bundle.
  ClockManager gets up to 15 seconds to establish certificate time; a missing
  clock produces an explicit retry message. HTTP status and TLS error codes
  are retained, rather than reporting every HTTPS transport failure as a
  certificate failure.
- Single-feed failures retain their specific reason. Multi-feed summaries
  retain the last failure reason and count. Article-index save failures count
  as failures and include their storage reason.
- Cache merges reuse the old cache in place. Parsed feed state is released
  before JSON writing; JSON state is released before readback. Cache read,
  output and verification buffers use measured file sizes.
- JSON allocation failure or failure reading the previous cache aborts the
  update. Neither can silently replace valid cached articles/read state with
  partial data. Existing temporary-file verification and rollback remain.
- PHOSPHOR/83 rendering, font sizes, Fn+M, R, navigation, zoom, categories,
  subscription names, OPML and SD formats retain their existing behaviour.

## Verification

Final results:

| Command | Result |
|---|---|
| `python3 -m unittest discover -s tests -p 'test_*.py' -v` | PASS, 73 tests, including 18 RSS Reader contract/C++ test groups |
| `c++ -std=c++11 -Isdk/config/src tests/test_display_profile.cpp sdk/config/src/DisplayProfile.cpp -o /tmp/cardputer-profile-test && /tmp/cardputer-profile-test` | PASS |
| `pio run -e app-rss-reader` | PASS |
| `pio run -e launcher-cardputer-adv` | PASS |
| `pio run -e app-display-test` | PASS |
| `python3 tools/package_app.py --manifest apps/rss-reader/manifest.json --binary .pio/build/app-rss-reader/firmware.bin --out dist/sd/apps/rss-reader` | PASS |
| `git diff --check` | PASS |
| Build/export/package binary comparison, ESP magic, manifest length and SHA-256 | PASS |
| SD staged copy and final file comparison | PASS |
| Preservation comparison for 18 configuration/OPML/unrelated app files | PASS, unchanged |

New regressions exercise 1-byte and split-buffer XML/CDATA/entities, fixture
compatibility, a generated feed over 400 KiB, the 20-article limit, bounded
field/tag/depth sizes, truncated/malformed XML, duplicate IDs, HTML paragraph
conversion, chunk extensions/trailers, corrupt/truncated HTTP framing,
oversized responses, HTTP 403/429/503, redirects and HTTPS downgrade rejection,
transport/TLS failures, an unset clock, idle and continuously sending timeouts,
missing SD, USB ownership, failed writes, cache retention, and specific final
error messages. Cache tests also cover in-place merge order and read-state
preservation when a full cache evicts older entries.

The downloaded responses are temporary diagnostic inputs, not committed news
content. Both new C++ executables were also compiled with
`-fsanitize=address,undefined -fno-omit-frame-pointer` and run against all four
files: PASS. The actual `FeedRefreshClient.cpp` path, using host HTTP doubles,
successfully cached all four inputs both as Content-Length and chunked bodies.
These doubles do not exercise the ESP32 Wi-Fi stack or TLS handshake.

An intermediate package integrity test correctly detected the still-old 0.5.3
package before regeneration. The regenerated package passes the final suite.

## Capacity, firmware and memory

- Firmware binary: **1,350,160 bytes**.
- SHA-256: `c5302f6a03e0d78612b0c2921fa0b2a5b0521098ad199418baf13212a77b93b6`.
- PlatformIO linked program size: 1,349,797 bytes.
- Static RAM: **161,880 / 327,680 bytes (49.4%)**.
- Worker stack configuration: 16,384 bytes; job/result queues retain one item
  each. Worker serial diagnostics include heap and stack high-water information.
- No full-screen framebuffer was added.
- Decoded response cap: 1 MiB; HTTP wire cap: 2 MiB. Input blocks are 1 KiB.
- Incremental XML state is below 10 KiB, independent of response length:
  24 nesting levels, 63-byte names, 2 KiB tag and 4 KiB retained raw field.
- HTTP chunk header/trailer lines: 256 bytes; trailer total: 4 KiB.
- Existing limits remain: 32 subscriptions, five user categories, 20 cached
  articles per feed, 768 plain-text characters per article, 48 article summaries
  in RAM and 32 KiB per cache/index file.
- Compression other than identity and XML DTD/entity declarations are rejected
  explicitly. Deeply nested XML, huge tag attributes or larger feeds can still
  exceed the documented limits. Cached text remains a bounded article excerpt.
- Heap/stack minima during an actual device refresh remain unmeasured.

## SD deployment and hardware acceptance

The mounted 32 GB FAT32 `<sd-volume>` volume was identified as `/dev/disk4s1`.
The verified 0.5.4 package replaced 0.5.3 at `SD:/apps/rss-reader/`; the obsolete
temporary directory and RSS AppleDouble sidecar were removed after verification.
The curated OPML, saved configuration and other app files were preserved.
Only the SD package was updated; no firmware was flashed from the host.

Reinsert the card and install/launch **RSS Reader 0.5.4** through **APPS** before
retesting R on ABC, SMH, Guardian and Hackaday. Copying an SD package does not
replace the currently running OTA application. Any remaining refresh error
will now show its actual reason; serial output also records error codes.

Not verified: successful physical feed retrieval/TLS/cache writes, sustained
heap/stack behaviour, concurrent reader/refresh operation, physical keyboard
and display rendering, and interrupted-write/power-loss durability. The user's
prior report confirms the failed-refresh screen was visible on the device;
it does not establish success of this repaired build.

Specialist review needed: **no** additional specialist is required for this
application-local repair. Physical hardware acceptance remains required.

## Worktree warning

The worktree was already dirty: `README.md`,
`docs/ARCHITECTURE_AND_VALIDATION.md` and `platformio.ini` were modified;
`apps/rss-reader/`, `data/`, the RSS build/package directories and prior RSS
tests/fixtures were untracked. Existing work was preserved. `platformio.ini`,
`data/` and all unlisted prior RSS files were left unchanged. No commit, push
or publication was performed.
