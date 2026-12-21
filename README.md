# ADV Console

Persistent, extensible application launcher and shared SDK for the **M5Stack Cardputer ADV (ESP32-S3FN8, 8 MiB flash)**. The repository remains named `cardputer-os`; the resident user-facing firmware is **ADV Console**.

**Prototype status:** ADV Console is the persistent PHOSPHOR/83 keyboard-first launcher and SD firmware installer. It also contains a USB tool which temporarily presents the microSD card to a connected computer as mass storage. Applications such as the Wi-Fi File Server remain on the SD card and are launched through `APPS` into `ota_0`. The repaired launcher was flashed at `0x10000` and digest-verified. The user physically accepted File Server v0.2.0 launched through `APPS`; its browser interface works. USB safe-eject recovery and exhaustive upload/download/cancel/concurrency testing remain outstanding.

## Repository Layout

- `platformio.ini` — Reproducible build environments (`launcher-cardputer-adv`, `app-display-test`, `app-file-server`, `app-weather`, `app-clock`, `app-markdown-editor`, `app-rss-reader`, `app-mp3-player`, `app-terminal`)
- `partitions.csv` — Fixed 8 MiB flash layout (`factory` 2 MiB @ `0x10000`, `ota_0` 5 MiB @ `0x210000`)
- `launcher/` — Factory launcher shell (Milestones 0.1 & 0.2)
- `sdk/` — Shared libraries (`config`, `display`, `keyboard`, `storage`, `usb`, `lifecycle`, `network`, `clock`, `fileserver`, `installer`)
- `apps/display-test/` — Minimal native reference app using the shared SDK
- `apps/file-server/` — Standalone Wi-Fi SD-card file-server app for SD installation
- `apps/weather/` — Standalone MET Norway weather app for SD installation
- `apps/clock/` — Clock app prototype; the user-confirmed SD package is not mirrored in this checkout
- `apps/markdown-editor/` — Standalone dual-screen PHOSPHOR/83 Markdown editor (`SD:/documents/`, 2×/2.5×/3× scales; physical hardware verification pending)
- `apps/rss-reader/` — Standalone dual-screen RSS Reader with PHOSPHOR/83 navigation, feed/category management, certificate-verified HTTPS retrieval, RSS/Atom and OPML parsing, bounded offline caching and a wrapped-text article reader
- `apps/mp3-player/` — PHOSPHOR/83 SD-installable MP3 player adapted from AndyAiCardputer's MIT-licensed Winamp player
- `apps/terminal/` — PHOSPHOR/83 SD-installable SSH terminal client backed by `ewpa/LibSSH-ESP32`
- `apps/radar/` — Passive Wi-Fi/BLE discovery and proximity radar with PHOSPHOR/83 dual-display UI
- `dist/sd/apps/file-server/` — Validated `SD:/apps/file-server/` package
- `dist/sd/apps/weather/` — Validated `SD:/apps/weather/` package
- `dist/sd/apps/markdown-editor/` — Packaged `SD:/apps/markdown-editor/` app (host-tested and build-verified; physical hardware testing pending)
- `dist/sd/apps/mp3-player/` — Packaged `SD:/apps/mp3-player/` MP3 player build (pending hardware acceptance)
- `dist/sd/apps/terminal/` — Packaged `SD:/apps/terminal/` SSH terminal build (pending hardware acceptance)
- `dist/sd/apps/radar/` — Packaged `SD:/apps/radar/` Wi-Fi/BLE radar build (pending hardware acceptance)
- `dist/sd/apps/rss-reader/` — Packaged `SD:/apps/rss-reader/` RSS Reader, including the curated OPML sample (hardware acceptance pending)
- `tools/` — Upload guard (`pio_guard.py`), artifact exporter (`export_artifacts.py`), SD packager (`package_app.py`), full-device recovery utility (`device_recovery.py`)
- `tests/` — Host-side static/unit tests, including USB ownership and recovery contracts
- `docs/` — Wiring, recovery, and Milestone 0.3/0.5 validation plans

## Build Commands

```bash
# Build factory launcher
pio run -e launcher-cardputer-adv

# Build reference app (direct upload is blocked by tools/pio_guard.py)
pio run -e app-display-test

# Build standalone Wi-Fi file server
pio run -e app-file-server

# Build standalone MET Norway weather app
pio run -e app-weather

# Build the Clock app prototype
pio run -e app-clock

# Build standalone dual-screen Markdown Editor
pio run -e app-markdown-editor

# Build the RSS Reader (Parts 1-5)
pio run -e app-rss-reader

# Build the SD-installable MP3 player
pio run -e app-mp3-player

# Build the SD-installable SSH Terminal client
pio run -e app-terminal

# Build the SD-installable Wi-Fi/BLE Radar
pio run -e app-radar

# Package reference app for SD:/apps/display-test/
python3 tools/package_app.py \
  --manifest apps/display-test/manifest.json \
  --binary dist/app-display-test/app-display-test-firmware.bin \
  --out dist/sd/apps/display-test

# Package the Wi-Fi file server for SD:/apps/file-server/
python3 tools/package_app.py \
  --manifest apps/file-server/manifest.json \
  --binary dist/app-file-server/app-file-server-firmware.bin \
  --out dist/sd/apps/file-server

# Package Weather for SD:/apps/weather/
python3 tools/package_app.py \
  --manifest apps/weather/manifest.json \
  --binary dist/app-weather/app-weather-firmware.bin \
  --out dist/sd/apps/weather

# Package Markdown Editor for SD:/apps/markdown-editor/
python3 tools/package_app.py \
  --manifest apps/markdown-editor/manifest.json \
  --binary dist/app-markdown-editor/app-markdown-editor-firmware.bin \
  --out dist/sd/apps/markdown-editor

# Package the MP3 player for SD:/apps/mp3-player/
python3 tools/package_app.py \
  --manifest apps/mp3-player/manifest.json \
  --binary dist/app-mp3-player/app-mp3-player-firmware.bin \
  --out dist/sd/apps/mp3-player

# Package Terminal for SD:/apps/terminal/
python3 tools/package_app.py \
  --manifest apps/terminal/manifest.json \
  --binary dist/app-terminal/app-terminal-firmware.bin \
  --out dist/sd/apps/terminal

# Package Radar for SD:/apps/radar/
python3 tools/package_app.py \
  --manifest apps/radar/manifest.json \
  --binary dist/app-radar/app-radar-firmware.bin \
  --out dist/sd/apps/radar

# Package RSS Reader for SD:/apps/rss-reader/
python3 tools/package_app.py \
  --manifest apps/rss-reader/manifest.json \
  --binary .pio/build/app-rss-reader/firmware.bin \
  --out dist/sd/apps/rss-reader
cp apps/rss-reader/curated_feeds.opml \
  dist/sd/apps/rss-reader/curated_feeds.opml

# Run host-side static and unit tests
python3 -m unittest discover -s tests -p "test_*.py" -v
```

## Full-device backup and restore

Run the interactive recovery utility before risky firmware work:

```bash
python3 tools/device_recovery.py
```

It verifies an ESP32-S3 with 8 MiB flash, stores a timestamped full-flash image,
SHA-256 checksum and metadata under `<local-backup-dir>`, and
can restore a selected image after an explicit destructive confirmation. A
restore offers to capture a fresh safety backup first and verifies the complete
image after writing. Full-flash images include NVS and may contain saved Wi-Fi
credentials, so keep them private.

## Session status — 24–27 November 2026

- Factory launcher, reference app, file-server, weather and Clock builds: PASS, PlatformIO espressif32 6.7.0 / Arduino-ESP32 2.0.16, using the pinned direct dependencies in `platformio.ini`.
- Python host tests: PASS (75 tests). Display-profile, file-server path, app-manifest, weather-model, ClockCore and RSS Reader RSS/Atom/OPML/cache/navigation/HTTP-streaming host tests: PASS.
- External display bring-up: PASS on hardware. The 2.8-inch XL panel displayed the full `RGBCMYWK` test pattern at 40 MHz with `SDO OFF`; rotation `1` is upright. A full pre-change 8 MiB flash backup was captured and every flashed image was digest-verified.
- ADV Console persistent launcher artifact: 1,062,832 bytes; 50.7% of the 2 MiB factory partition. Static RAM reported by PlatformIO: 75,908 bytes (23.2%). SHA-256: `0354cda6bd130e0d8163534f27ff956de492711b83c0a8ebdd000584a4dabd67`. The internal icon title is rendered at 2.5× (25% larger than 2×). This direct-launch build was written to the factory partition at `0x10000` on an identified ESP32-S3 with 8 MiB flash; the full 1,062,832-byte flash readback matched the artifact byte-for-byte. The persistent launcher has no linked `FileServerManager` and no Files launcher item.
- The launcher auto-starts the panel using the MakerWorld creator's GPIO40/14/5/6/3 wiring on HSPI/SPI3 and forces RGB565. The internal display provides the simplified icon launcher, battery/radio header and clock; Network, Apps, and USB open on the external display. Selecting the internal **Terminal** or **Clock** icon now finds that exact SD package by manifest ID, launches it immediately when the same digest is already installed in `ota_0`, or installs and readback-verifies the current SD package before booting it. Missing or invalid packages fail safely into the Apps tool with an explicit error. Ordinary typing and navigation use bare keys; Fn is needed only for its printed alternate symbols. Bare labelled left/right keys navigate the internal launcher, bare labelled up/down keys navigate external lists, and `Tab` toggles keyboard focus between displays. Password entry keeps the same punctuation keys available as characters.
- File Server is available only as the SD package under `dist/sd/apps/file-server/`. It is discovered through `APPS`, installed into `ota_0`, and launched from there. The app uses Espressif's native HTTP server task rather than the Arduino `WebServer` polling loop. The app is 1,046,992 bytes with SHA-256 `6ff64b87c5daf507969c2af2e4eddd52c80f7e95b43b1b8c24834f37c223030a`. Physical acceptance: PASS for v0.2.0 launch and browser access.
- Weather v0.1.2 is an SD-only application at `dist/sd/apps/weather/`. It uses MET Norway hourly forecasts and OpenStreetMap Nominatim search with no API key, saved places in NVS, C/F units, current conditions, five-hour forecast, rain/wind/sun/moon details and direct keyboard search. It ships with no preloaded personal locations; users search and save their own locations via OpenStreetMap Nominatim. HTTPS uses Arduino `HTTPClient`; v0.1.2 registers response headers before the request, fixing a defect that rejected valid responses as invalid weather data. The device reads the declared response length before parsing. MET's timestamp is authoritative, so a stale RTC no longer causes valid forecasts to be rejected, and an ArduinoJson field filter reduces on-device heap use. The external UI and all weather icons use a red-dominant orange PHOSPHOR/83 line-art palette with subtle CRT scanlines. The app is 1,180,528 bytes with SHA-256 `a4efd3ceb1d01dee2e4f86da559d35e9d1c1b86e63840300831c44e97966ecfd`; this package was copied to the SD card and verified. On 25 November the user confirmed weather displayed correctly on the Cardputer. Physical search/save and the remaining pages are not yet individually accepted.
- Clock is a development prototype in `apps/clock/`. Its firmware and core host tests build successfully, and the user confirmed that a Clock package already exists on the SD card. The repository does not currently mirror that package under `dist/sd/apps/clock/`; installation, city search, timekeeping and speaker/alarm behaviour on the Cardputer have not been physically verified in this checkout.
- MP3 Player v0.1.0 is an SD-installable PHOSPHOR/83 app in `apps/mp3-player/`. It builds against ESP8266Audio 1.9.7, scans up to 100 MP3 files in the SD root and subfolders, and uses `F` to choose a music folder before showing its filtered playlist. The player UI appears externally, transport controls internally, and audio uses the Cardputer speaker. The folder chooser and playback remain to be physically checked.
- Terminal v0.1.2 is an SD-installable PHOSPHOR/83 SSH client in `apps/terminal/`, packaged at `dist/sd/apps/terminal/`. It pins `ewpa/LibSSH-ESP32@5.10.0` (libssh 0.11.5), runs SSH I/O in a bounded FreeRTOS worker with fixed RX/TX ring buffers, enforces first-use SHA-256 host-key pinning and mismatch rejection in NVS namespace `adv_terminal`, displays the entered password verbatim for keyboard diagnosis but never saves or logs it, renders a 50×24 amber terminal externally with 120-line scrollback and persistent 1×/2×/3× text zoom on both displays, and retains an internal 38×12 fallback viewport at 1×. Host tests, firmware build, packaging, and SD-card readback status are recorded in `docs/TERMINAL_APP_HANDOFF.md`.
- Radar v0.1.0 is an independently implemented SD app in `apps/radar/`, packaged at `dist/sd/apps/radar/`. It alternates passive 2.4 GHz Wi-Fi and BLE scans, sorts fixed-capacity target lists by RSSI, provides proximity tracking and CSV logging, and labels its sweep as a visualisation rather than a bearing measurement. Source review, model tests, firmware build and package digest verification pass; SD transfer, installation, live radio results and physical display/keyboard acceptance remain pending.
- RSS Reader v0.5.5 is packaged at `dist/sd/apps/rss-reader/` for installation through `APPS`. Parts 1–5 provide dual-screen PHOSPHOR/83 navigation, feed/category management, certificate-verified HTTPS retrieval through `NetworkManager`, bounded RSS 2.0/Atom 1.0 parsing, per-feed offline caches for up to 20 recent articles plus a bounded 48-article summary index, a complete wrapped-text article reader with shared scroll anchoring and 1x/2x/3x text zoom, and bounded OPML 1.0/2.0 import with directory browsing, preview, duplicate/invalid reporting and five-category mapping. The package includes `curated_feeds.opml`. Refresh now incrementally parses responses up to 1 MiB, decodes HTTP chunks, reduces cache-write memory and retains specific failure messages. Host tests exercise downloaded ABC/SMH/Guardian/Hackaday responses, parser/cache/configuration/navigation/layout/OPML logic and transport failures. An RSS-only trust-anchor repair recognises cross-signed roots without weakening verification or changing the CA set. The production verifier passes native Mbed TLS 2.28.7 security tests and live host TLS handshakes for all 34 curated feed hosts. Device acceptance remains pending; see `docs/RSS_READER_TLS_HANDOFF.md` for current evidence.
- The `APPS` launcher icon opens the SD app catalogue and `ota_0` installer (`sdk/installer/`). It enumerates `SD:/apps/<id>/manifest.json`, validates schema, target, size, `0xE9` magic byte, and SHA-256, streams valid binaries to `ota_0` (`0x210000`) via `esp_ota_begin`/`esp_ota_write`/`esp_ota_end`, verifies full `ota_0` flash readback against SHA-256, persists installed metadata in NVS, and boots `ota_0`. The catalogue now copies the SD directory name before closing its `File` handle. Cooperative recovery remains active in `AppLifecycle::commitCooperativeRecovery()`; non-cooperative pre-`setup()` bootloader recovery remains unimplemented.
- Wi-Fi is non-blocking. Only a successful connection persists the entered SSID/password in NVS. Saved credentials reconnect on boot and trigger NTP using the Australia/Sydney timezone. The USB launcher item performs an M5Launcher-style runtime hand-off from USB-JTAG to TinyUSB MSC, grants macOS exclusive raw-sector ownership, accepts macOS cache-sync/eject commands and remounts FatFs only after eject. Its on-device and macOS behaviour is flashed but not yet physically accepted. Bluetooth, manual date/time UI, sustained SD/M5GFX coexistence, power loss and boot recovery remain unverified or unimplemented.
- Physical end-to-end acceptance of SD installation/boot, native one-shot boot, JSON import/export from SD, and a full external-primary interface remain incomplete. The cooperative app lifecycle is experimental and cannot recover from an app failing before its startup code.
- First flashing, migration and restoration require explicit authorisation, a verified flash/data backup and a hardware-specific recovery plan. The fixed partition layout must not be written over existing data without that preparation.
