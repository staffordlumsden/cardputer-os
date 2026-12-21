# GEMINI_HANDOFF.md — ADV Console Current State

> Updated: 2026-11-25 Australia/Sydney
>
> Repository: `<repo-root>`

## Outcome

The persistent ADV Console launcher is flashed on the attached Cardputer ADV
and readback-verified. It contains the SD-card firmware installer (`APPS`) and
the USB export tool. Wi-Fi File Server is a separate SD-card application, not
part of the persistent launcher. There is no Files launcher item. File Server
is selected from `APPS`; selecting it installs the image into `ota_0` and
launches it. Weather is another standalone SD application, ported from the CYD
Weather Micro workflow into an orange PHOSPHOR/83 ADV interface.

This file records the implementation and the work still requiring physical
acceptance. `AGENTS.md` remains the contributor contract.

## What is implemented

### SD application installer

Code: `sdk/installer/`, launched from the internal `APPS` icon.

- Scans `/apps/<id>/manifest.json` on the microSD card.
- Validates schema version, app ID, `cardputer-adv` target, safe relative binary
  name, SDK version, size, ESP image magic `0xE9`, and SHA-256.
- Streams a valid package into the `ota_0` partition at flash offset `0x210000`.
- Uses `esp_ota_begin`, `esp_ota_write`, and `esp_ota_end`.
- Reads `ota_0` back from flash and verifies its SHA-256.
- Stores installed metadata in NVS namespace `adv_apps`.
- Arms `ota_0` and restarts when the user chooses to launch.
- Applications call `AppLifecycle::commitCooperativeRecovery()` first in
  `setup()`, making `factory` the next boot target. `Esc`/`Q` can also return to
  `factory` immediately.

Repair made in this pass: the installer now copies the SD directory name before
closing the Arduino `File` object, rather than retaining a pointer whose storage
may be invalid after `close()`.

### Wi-Fi file server

Code: `sdk/fileserver/`, compiled only into the standalone app at
`apps/file-server/`. The factory launcher does not link `FileServerManager` and
contains no Files icon.

The server uses Espressif `esp_http_server` on port 80 with its own request
task, avoiding the Arduino `WebServer` polling loop that stalled on this device.
The browser UI supports browsing, streamed downloads, raw file uploads, folder
creation, and confirmed recursive deletion. Paths are normalized and traversal
is rejected. The external display shows the URL, access code, SD capacity, and
transfer progress. SD access is guarded by the shared SPI mutex.

### USB SD export

Code: `sdk/usb/`, launched from the internal `USB` icon. It performs a
M5Launcher-style runtime hand-off from USB-JTAG to TinyUSB MSC and exposes the
card as `ADV Console SD`. It requires a host eject before the launcher remounts
FatFs and reclaims USB serial.

### Weather

Code: `apps/weather/`, packaged as the SD-only `weather` application.

- Uses MET Norway hourly forecasts and OpenStreetMap Nominatim search with no API key.
- Reuses the saved ADV Wi-Fi credentials and shared NTP-backed clock.
- Keeps HTTPS work in a bounded background FreeRTOS worker.
- Registers `Content-Type` and `Retry-After` before the HTTP request. In
  v0.1.1 neither header was retained by Arduino-ESP32, so HTTP 200 responses
  were falsely rejected as invalid weather data before JSON parsing.
- Stores up to six searched places and Celsius/Fahrenheit units in NVS
  namespace `adv_weather`.
- Provides NOW, 5H, DETAILS, SETTINGS, SEARCH and result-selection screens.
- Uses direct Cardputer keyboard entry for city search.
- Draws all weather symbols and the interface as orange PHOSPHOR/83 line art,
  including sun, moon, cloud, rain, snow, fog and storm glyphs.
- Credits MET Norway and OpenStreetMap in the source documentation.

## Installed firmware and SD package

### Factory launcher

- Image: `.pio/build/launcher-cardputer-adv/firmware.bin`
- Distribution copy:
  `dist/launcher-cardputer-adv/launcher-cardputer-adv-firmware.bin`
- Size: 1,061,952 bytes
- SHA-256: `c0913dd6f7e4cc37d7edecbba24c74309751c9e1b184a9f04cf083cc543be3eb`
- Device: ESP32-S3, MAC `<redacted>`, 8 MiB flash
- Flash offset: `0x10000` only
- Flash and full-image readback: digest matched
- OTA metadata before flashing: empty (`0xFF`), so factory is active

The flash operation did not write the bootloader, partition table, NVS, SD
partition, or full chip.

### File Server SD package

- Repository package: `dist/sd/apps/file-server/`
- Device SD path when mounted on the Mac: `<sd-mount>/apps/file-server/`
- Binary: `app.bin`, 1,046,992 bytes
- SHA-256: `6ff64b87c5daf507969c2af2e4eddd52c80f7e95b43b1b8c24834f37c223030a`
- Manifest records the same size and SHA-256 and was byte-compared with the
  repository package after copying.

### Weather SD package

- Repository package: `dist/sd/apps/weather/`
- Device SD path when mounted on the Mac: `<sd-mount>/apps/weather/`
- Version: `0.1.2`
- Binary: `app.bin`, 1,180,528 bytes
- SHA-256: `a4efd3ceb1d01dee2e4f86da559d35e9d1c1b86e63840300831c44e97966ecfd`
- Public builds ship with no preloaded personal locations; users search and save
  their own places via OpenStreetMap Nominatim.
- Package was copied to the mounted card and SHA-256 verified. The previous
  package was saved in `<local-backup-dir>/weather-sd-before-0.1.2/`.
- The user selected Weather from `APPS` after the SD update and confirmed that
  the weather displayed correctly on the physical device on 25 November 2026.

## Verified evidence

- Python host tests: 31 passed, including the Weather HTTP regression.
- Weather-model C++ tests: passed.
- `FileServerPath` C++ tests: passed.
- `AppManifest` C++ tests: passed.
- Display-profile C++ tests: passed.
- `pio run -e launcher-cardputer-adv`: passed.
- `pio run -e app-file-server`: passed.
- `pio run -e app-weather`: passed.
- Launcher and File Server images have valid ESP image magic.
- The SD package copied to the mounted card matches `dist/sd/apps/file-server/`
  byte-for-byte.
- Physical acceptance: the user confirmed File Server v0.2.0 installed through
  `APPS` runs and its browser interface works.
- Live MET Norway forecast and Nominatim search fixtures passed the parser.
- The real Weather request path passed host tests against both stored fixtures
  and fresh responses; the test reproduces ESP32 header-collection behavior.
- Weather v0.1.2 forecast: user reported it displayed correctly on hardware.

## Not yet physically verified

- Individual upload, download, cancellation and deletion acceptance.
- Weather search/save and the remaining individual pages on physical hardware.
- USB mass-storage enumeration and safe-eject/remount.
- Sustained concurrent external-display and SD traffic.
- Recovery from an application that crashes before its first `setup()` call.

## Using it

1. Use the bare left/right arrow keys on the internal launcher.
2. Select `APPS`, then `File Server`.
3. Press `I` to reinstall the current SD package, or Enter to install it when it
   is not already marked installed. Installation writes and verifies `ota_0`,
   then launches the app.
4. In the File Server app, use Esc or `Q` to restore the factory launcher.
5. There is no resident copy: File Server always runs from the SD package.

## Safety and recovery

Normal launcher recovery is an app-only write at `0x10000`. Do not erase the
full chip, bootloader, partition table, or NVS without explicit approval.
The known pre-change full-flash recovery image is:

`<local-backup-dir>/cardputer-adv-full-flash-8MiB.bin`

SHA-256:

`81212f9333b686bf563d648e5d4892dba622b8afdbb964b80fe909da7dd14fd3`

Preserve the existing dirty worktree. Do not reset, clean, stash, commit, push,
or publish unless the user explicitly requests it.

## Weather 0.1.2 repair handoff

- Outcome: user-confirmed forecast display after repairing response-header
  collection; search request and parsing have host coverage, while on-device
  search/save acceptance remains pending.
- Changed: `apps/weather/src/WeatherClient.cpp`, `apps/weather/manifest.json`,
  `tests/test_weather_contract.py`, `tests/test_weather_http.cpp`,
  `tests/test_weather_http.py`, `tests/fakes/weather_http/`, `README.md`,
  `docs/ARCHITECTURE_AND_VALIDATION.md`, and this handoff; rebuilt
  `dist/app-weather/` and `dist/sd/apps/weather/` and copied the latter to SD.
- Verification: `python3 -m unittest discover -s tests -p 'test_*.py' -v`
  passed 31 tests; the Weather HTTP C++ test also passed using fresh MET and
  Nominatim responses. Display-profile, Weather model and parser C++ tests
  passed. `pio run -e app-weather -e launcher-cardputer-adv -e app-display-test`
  and `git diff --check` passed. SD binary and manifest readback matched.
- Specialist review needed: no; on-device search/save and other Weather pages
  remain unverified individually.
- Worktree warning: pre-existing unrelated changes were preserved, including
  `.gitignore`, `AGENTS.md`, `Icons.svg`, `compile_commands.json`,
  `platformio.ini`, `apps/display-test/`, `apps/file-server/`,
  `dist/app-display-test/`, `dist/app-file-server/`,
  `dist/launcher-cardputer-adv/`, `dist/sd/apps/file-server/`, `launcher/`,
  `sdk/clock/`, `sdk/config/`, `sdk/display/`, `sdk/fileserver/`,
  `sdk/installer/`, `sdk/keyboard/`, `sdk/network/`, `sdk/storage/`,
  `sdk/usb/`, `tests/fixtures/`, `tests/test_app_installer_contract.py`,
  `tests/test_app_manifest.cpp`, `tests/test_device_recovery.py`,
  `tests/test_display_profile.cpp`, `tests/test_file_server_contract.py`,
  `tests/test_file_server_path.cpp`, `tests/test_launcher_ui_contract.py`,
  `tests/test_partitions_and_manifest.py`, `tests/test_usb_mass_storage.py`,
  `tests/test_weather_model.cpp`, `tests/test_weather_parser.cpp`, and
  `tools/device_recovery.py`. Weather source, README, architecture, this
  handoff, and Weather distribution already contained earlier work as well.
