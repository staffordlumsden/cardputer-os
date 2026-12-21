# ADV Console

**Project page & screenshots:** [staffordlumsden.github.io/cardputer-os](https://staffordlumsden.github.io/cardputer-os/)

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

