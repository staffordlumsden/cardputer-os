# Architecture, Wiring & Validation Plan (Milestones 0.1–0.5)

## 1. Hardware Reference & Wiring (Cardputer ADV)

Based on the [M5Stack Cardputer-Adv documentation](https://docs.m5stack.com/en/core/Cardputer-Adv):
- **SoC**: ESP32-S3FN8 (8 MiB internal flash, 240 MHz)
- **Built-in LCD**: ST7789V2, 240×135 (`G38` BL/PWR_EN, `G33` RST, `G34` RS, `G35` DAT, `G36` SCK, `G37` CS)
- **Keyboard**: TCA8418RTWR I2C IO expander (`G8` SDA, `G9` SCL, `G11` INT)
- **microSD**: `G12` CS, `G14` MOSI, `G40` CLK, `G39` MISO

### Proposed External ILI9341 Wiring (EXT 2.54-14P)

| Signal | ADV GPIO | EXT Header Pin | Notes |
|---|---:|---:|---|
| SCK / CLK | GPIO40 | Pin 7 | Shared with microSD |
| MOSI / SDA | GPIO14 | Pin 9 | Shared with microSD |
| MISO / SDO | Not connected | No EXT connection | Test is write-only; avoids contention on the SD MISO line |
| CS | GPIO5 | Pin 13 | Separate from SD CS (`GPIO12`) |
| DC / RS | GPIO6 | Pin 5 | MakerWorld XL creator wiring |
| RESET | GPIO3 | Pin 1 | MakerWorld XL creator wiring; GPIO3 is a strapping pin |
| GND | GND | Pin 11 | Common ground |
| VCC | 3.3 V | Pin 15 | Match the XL creator's 2.8-inch module wiring |
| LED / BL | Module-rated supply | Creator wiring ties backlight to VCC or PWM | Verify backlight voltage/current rating |

For the visual test, connect only an ILI9341 SPI module whose voltage and pin
requirements have been checked against its datasheet. The test uses 40 MHz SPI3/HSPI,
GPIO40/14 for SCK/MOSI, GPIO5 for CS, GPIO6 for D/C and GPIO3 for reset.
Leave the module's SDO/MISO pin unconnected. In the launcher, open **Displays** and press
The attached-screen launcher build sends a pattern automatically at boot; `T`
re-sends it. The external panel shows a perimeter, orientation markers, colour patches
and a short status label. Press `R` to cycle rotation and `I` to restore
internal-only mode. The driver cannot sense panel presence or verify pixels;
successful initialisation means only that software accepted the configuration.
Hardware validation established rotation `1` as upright with panel rotation offset `4` and RGB565 writes;
both behaviours are preserved here.
The panel and SD use the same SPI host and wires. This visual test does not
validate concurrent SD transfers; that remains a separate hardware test.

## 2. Fixed 8 MiB Flash Layout (`partitions.csv`)

Verified against [ESP-IDF Partition Tables](https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-guides/partition-tables.html):
- `nvs`: `0x9000` (20 KiB)
- `otadata`: `0xE000` (8 KiB)
- `factory`: `0x10000` (2 MiB) — Persistent launcher
- `ota_0`: `0x210000` (5 MiB) — Replaceable active native app
- `storage`: `0x710000` (960 KiB) — Local data partition (end of flash `0x800000`)

## 3. USB Download & Recovery Procedure

**Do not run these commands without explicit authorisation and a verified backup.** Writing a new partition table can make existing data inaccessible. These commands do not back up or restore NVS, OTA metadata, application data or the prior firmware. Record the existing flash contents and partition layout before any migration. App-only writes at `0x10000` have been tested on this device; the full bootloader/partition-table procedure below has not.

1. Set the Cardputer ADV side power switch to **OFF**.
2. Press and hold **G0** while connecting USB-C to the host computer, then release **G0**.
3. Reflash the factory launcher + bootloader + partition table:
   ```bash
   pio run -e launcher-cardputer-adv -t upload
   ```
   Or using `esptool.py` with the exported artifacts in `dist/launcher-cardputer-adv/`:
   ```bash
   esptool.py --chip esp32s3 write_flash \
     0x0000 dist/launcher-cardputer-adv/bootloader.bin \
     0x8000 dist/launcher-cardputer-adv/partitions.bin \
     0x10000 dist/launcher-cardputer-adv/launcher-cardputer-adv-firmware.bin
   ```

### USB SD-card export

The launcher's USB tool is distinct from download/recovery mode. Selecting it
temporarily ends USB-JTAG serial, transfers the internal USB PHY to TinyUSB MSC
and exposes the inserted microSD as `ADV Console SD`. Raw-sector callbacks and
external-screen drawing share the same SPI mutex. FatFs operations are rejected
while the host owns the card. macOS `SYNCHRONIZE CACHE` is accepted; an eject
request disconnects MSC, returns the PHY to USB-JTAG and fully remounts the SD
filesystem so stale FAT metadata is discarded. This flow is build- and
flash-verified but still needs physical mount, copy, eject and remount testing.

### Wi-Fi SD-card file server

Open `APPS` in the factory launcher and select the SD `file-server` package.
The persistent launcher has no Files item and does not link the server. After
the package is installed into `ota_0` and launched, the app opens an HTTP
SD-card file server on port 80 (`sdk/fileserver/`), using the saved Wi-Fi
connection and `StorageManager`'s
`SpiBusLock` to coordinate `SPI3_HOST` access with the external ILI9341 panel.
The HTTP transport is Espressif `esp_http_server`, which runs its own request
task; the launcher/application render loop does not poll `WebServer`.
The external display shows the server URL (`http://<ip>/`), an 8-digit session
access code (`C` regenerates, `O` toggles open LAN mode), SD usage, and live
transfer progress (`X` requests cancellation). The browser UI is served from
`PROGMEM` and supports folder browsing, 4 KiB streamed downloads, raw file
uploads, folder creation, and confirmed deletion with path-traversal protection.
The standalone file-server app and launcher host tests pass, and both builds
complete. The user physically accepted File Server v0.2.0 installation/boot
through `APPS` and browser access. Individual upload, download, cancellation,
deletion and concurrent display/SD testing remain pending.

### SD app catalogue & `ota_0` installer

Selecting `APPS` in the launcher opens the SD app installer (`sdk/installer/`).
It scans `SD:/apps/<id>/manifest.json` under `SpiBusLock`, validates `schema_version`,
`id`, `target == "cardputer-adv"`, relative `binary`, `sdk_version`, `0xE9` image
magic, file size, and SHA-256, streams valid packages to `ota_0` (`0x210000`) in
4 KiB chunks via `esp_ota_*`, re-hashes `ota_0` from flash to verify bit-for-bit
readback, saves installed metadata to NVS (`adv_apps`), and arms `ota_0` for boot.
Cooperative return to `factory` relies on `AppLifecycle::commitCooperativeRecovery()`;
bootloader-level non-cooperative recovery (Milestone 0.5) remains pending.

### Weather app

`apps/weather/` is an SD-installable MET Norway application. It uses the saved
`adv_network` credentials and shared clock, then keeps HTTPS requests in a
bounded background FreeRTOS worker. The app validates the MET Norway forecast
and Nominatim search response shapes into fixed-size models, stores places in
NVS namespace `adv_weather`, and renders current, five-hour, details, settings,
search and results pages with orange PHOSPHOR/83 vector weather icons. Search
uses OpenStreetMap Nominatim. Arduino-ESP32's HTTP client must register the
`Content-Type` and `Retry-After` response headers before `GET`; otherwise a
successful response is rejected as invalid data. A host transport regression
exercises this behavior using the actual client request and parsing code. The
package is `dist/sd/apps/weather/`. The user confirmed the forecast displayed
correctly on physical hardware on 25 November 2026; physical search/save and
the remaining pages have not been individually accepted.

### RSS Reader app

`apps/rss-reader/` is complete through Part 5. Parts 1–5 provide
PHOSPHOR/83 dual-display navigation and management, a `NetworkManager`-backed
background HTTPS worker, bounded RSS 2.0/Atom 1.0 parsing, HTML-to-text
conversion, per-feed offline caches at `SD:/data/rss-reader/feed-<id>.json`, and
a bounded 48-article summary index at
`SD:/data/rss-reader/articles.json`. The embedded ESP x509 CA bundle is used
with `WiFiClientSecure::setCACertBundle()`; TLS verification is not globally
disabled. Network requests run without the SD/display SPI mutex. Configuration
and cache writes use the shared recursive mutex and temporary-file readback
verification.

Part 4 adds allocation-free word wrapping and source-anchor scrolling shared by
independent internal and external reader layouts. The external panel is the
primary reading surface; the internal panel shows compact context while it is
available and becomes the reading surface otherwise. Reader text supports
integer 1x/2x/3x zoom through the Cardputer-native `Ctrl+_` and `Ctrl+=` chords,
with BLE-compatible `-`/`=` aliases. An article is marked read only after its
cached body loads successfully. Background index updates preserve the open
article by stable ID. Scrolling and zoom redraw only the reader body/status
rectangle; menu, article and network-state transitions use a full direct redraw.
The reader does not allocate a full-screen framebuffer or sprite.

Part 5 adds OPML 1.0/2.0 import with a bounded SD directory browser, 64 KiB
input cap, non-DOM parsing, nested group extraction via `xmlUrl` outlines,
preview, duplicate and invalid-URL accounting, and category mapping against the
five-category limit. The user must explicitly confirm the import. Configuration
is saved through the existing defensive replacement path; a persistence failure
rolls back the in-memory catalogue. The packaged application is
`dist/sd/apps/rss-reader/` and includes `curated_feeds.opml` for
on-device import.

The v0.5.4 downloader decodes chunked HTTP framing and feeds an incremental
XML parser with fixed state below 10 KiB (24 nesting levels, 2 KiB tags and
4 KiB retained raw field text). No full feed response is allocated. Cache JSON
and readback buffers use their measured sizes; merges reuse the old cache in
place, parsed feed state is freed before writing, and JSON state is freed before
readback. HTTP/TLS/clock/parser/SD failure details survive the final batch status.
Host transport tests pass downloaded ABC, SMH, Guardian and Hackaday responses,
including both chunked and Content-Length representations. This does not verify
the device's TLS, Wi-Fi or physical SD operation.

Final limits are 1 MiB decoded / 2 MiB wire bytes per feed response, 20 cached articles per feed, 768
plain-text characters per article, 32 KiB per-feed cache files, 48 indexed
article summaries in RAM, 32 subscriptions, five user categories, a 64 KiB
OPML file and 32 mapped OPML groups. Physical HTTPS retrieval, SD browsing and
OPML import, reader rendering, keyboard chords, concurrent SD/display traffic,
installer boot and power-loss durability remain unverified.

RSS Reader 0.5.5 corrects the old Arduino CA-bundle callback's cross-signed
trust-anchor handling. The immutable 118-root bundle is unchanged. An
application-only linker wrapper installs a verifier that recognises an exact
trusted CA subject **and public key**, or checks a certificate's signature
against its trusted issuer. Hostname, expiry, usage and non-anchor signature
policy failures remain enforced. No removed root is added back. Parsed feed
and XML buffers are allocated after HTTPS headers, preserving heap during
certificate verification. Host Mbed TLS 2.28.7 tests reproduced the old
`-12288` on 16/34 captured chains; the repaired callback validates all 34 and
completes live TLS handshakes with all 34 initial feed hosts. These are host
results. See `docs/RSS_READER_TLS_HANDOFF.md` for security tests and pending
physical acceptance.

## 4. Shared SPI Validation Plan (Milestone 0.3)

1. Inspect how Arduino SPI/SD and M5GFX each initialise and own `SPI3_HOST`; a shared mutex and `bus_shared` do not prove the two bus implementations coexist. Resolve ownership before concurrent use. Check chip selects stay inactive during startup.
2. Run 1,000 interleaved iterations of:
   - Read a 4 KiB block from `SD:/test.bin`
   - Draw a status/colour update on the external ILI9341
3. Measure `ESP.getFreeHeap()`, `heap_caps_get_free_size(MALLOC_CAP_DMA)`, and frame time; confirm zero pixel corruption and zero SD CRC/mount errors.

## 5. One-Shot Boot & Recovery Plan (Milestone 0.5)

- **Current Prototype (Milestone 0.2)**: Cooperative recovery via `AppLifecycle::commitCooperativeRecovery()` in `setup()`, which calls `esp_ota_set_boot_partition()` targeting `factory`. Limitation: does not recover if an app crashes before `setup()` or is non-cooperative.
- **Target (Milestone 0.5)**: Custom ESP-IDF bootloader hook or versioned one-shot boot record consumed and cleared **before** transferring control to `ota_0`, failing closed to `factory` on invalid metadata, corrupt app image, or reset/watchdog failure.
