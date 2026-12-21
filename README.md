# ADV Console

**Project page & screenshots:** [staffordlumsden.github.io/cardputer-os](https://staffordlumsden.github.io/cardputer-os/)

Persistent, extensible application launcher and shared SDK for the **M5Stack Cardputer ADV (ESP32-S3FN8, 8 MiB flash)**. The repository remains named `cardputer-os`; the resident user-facing firmware is **ADV Console**.

**Prototype status:** ADV Console is the persistent PHOSPHOR/83 keyboard-first launcher and SD firmware installer. It also contains a USB tool which temporarily presents the microSD card to a connected computer as mass storage. Applications such as the Wi-Fi File Server remain on the SD card and are launched through `APPS` into `ota_0`. The repaired launcher was flashed at `0x10000` and digest-verified. The user physically accepted File Server v0.2.0 launched through `APPS`; its browser interface works. USB safe-eject recovery and exhaustive upload/download/cancel/concurrency testing remain outstanding.

## Firmware

The resident **ADV Console** firmware provides a keyboard-first launcher, Wi-Fi and SD app installer, plus a USB tool for sharing the microSD card with a computer. The apps below are independently built firmware packages, selected from the launcher's **APPS** menu. Source and packaged versions are listed in their respective folders; a package's presence does not by itself confirm physical-device testing.

| Firmware | Version | Description |
|---|---|---|
| [Battery](apps/battery/) | 0.1.0 | Battery telemetry and visualisations. |
| [Cardputer 3D](apps/cardputer-3d/) | 0.1.0 | An interactive wireframe model of the Cardputer, driven by its motion sensor. |
| [Clock](apps/clock/) | 0.2.0 | A clock with world time, alarms, a stopwatch and countdown timer. |
| [Display Test](apps/display-test/) | 0.2.0 | A reference and diagnostic app for display colours, rotation and wiring. |
| [File Server](apps/file-server/) | 0.2.0 | Access and manage microSD files in a web browser over Wi-Fi. |
| [Markdown Editor](apps/markdown-editor/) | 0.1.1 | Write, preview and save Markdown documents on the SD card. |
| [Matrix Rain](apps/matrix-rain/) | 0.2.0 | An animated matrix-rain display and clock screensaver. |
| [MP3 Player](apps/mp3-player/) | 0.1.1 | Browse folders and play MP3 files from the SD card. |
| [Phosphor Pet](apps/tamagotchi/) | 1.0.0 | A virtual pet game with saved state on the SD card. |
| [RSS Reader](apps/rss-reader/) | 0.5.5 | Read RSS and Atom feeds with OPML import and offline caching. |
| [Sensors](apps/sensors/) | 0.1.0 | View live onboard sensor and motion readings. |
| [Terminal](apps/terminal/) | 0.1.3 | An SSH terminal with host-key pinning and scrollback. |
| [Voice Memo](apps/voice-memo/) | 1.0.0 | Record and play voice memos stored on the SD card. |
| [Weather](apps/weather/) | 0.1.2 | View MET Norway forecasts and search for places using OpenStreetMap. |
| [Wi-Fi BLE Radar](apps/radar/) | 0.1.1 | Passively discover nearby Wi-Fi and BLE signals and log observations. |

**Remote Cast** is a shared feature in 12 of the apps, not a separate firmware. When a supported app is running and connected to Wi-Fi, open its displayed IP address in a browser to view the external-screen output and send keyboard input. The File Server serves its own file-management page.

## Screenshots

These existing captures show the external display or the File Server browser interface. More screenshots and project details are on the [project page](https://staffordlumsden.github.io/cardputer-os/).

| Cardputer 3D | Clock — local view |
|---|---|
| <img src="docs/screenshots/cardputer-3d.png" alt="Cardputer 3D wireframe display" width="320"> | <img src="docs/screenshots/clock-local.png" alt="Clock local time and wireframe clock" width="320"> |

| Clock — stopwatch | Clock — countdown timer |
|---|---|
| <img src="docs/screenshots/clock-stopwatch.png" alt="Clock stopwatch view" width="320"> | <img src="docs/screenshots/clock-timer.png" alt="Clock countdown timer view" width="320"> |

| Battery | Sensors |
|---|---|
| <img src="docs/screenshots/battery.png" alt="Battery telemetry and wireframe battery" width="320"> | <img src="docs/screenshots/sensors.png" alt="Sensors motion readings and orientation cube" width="320"> |

**File Server browser login**

<img src="docs/screenshots/file-server.png" alt="File Server browser login screen" width="320">

## Repository Layout

- [`launcher/`](launcher/) — resident ADV Console firmware.
- [`apps/`](apps/) — source and manifests for the SD app firmwares.
- [`dist/sd/apps/`](dist/sd/apps/) — packaged app firmware.
- [`sdk/`](sdk/) — shared display, keyboard, storage, network, Remote Cast and other components.
- [`platformio.ini`](platformio.ini) and [`partitions.csv`](partitions.csv) — build targets and flash layout.
- [`tools/`](tools/) and [`tests/`](tests/) — packaging, recovery and host-side checks.
- [`docs/`](docs/) — architecture, validation, screenshots and project website.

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

