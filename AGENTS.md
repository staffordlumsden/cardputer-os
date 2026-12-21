# AGENTS.md — Cardputer OS Contributor Contract

This file applies to the entire repository. Every automated coding agent and
human contributor MUST read it before changing files. The requirements below
are mandatory. A model name, a user prompt, or an inferred implementation plan
does not override these constraints unless the user explicitly changes this
file or explicitly authorises the otherwise-prohibited hardware action.

## 1. Project objective and current state

Cardputer OS is an experimental launcher and shared SDK for the M5Stack
Cardputer ADV (ESP32-S3FN8, 8 MiB flash). It is not yet a finished operating
system or SD application installer.

As of 24 November 2026, the attached 2.8-inch ILI9341 external display is
working on physical hardware. The user confirmed all eight `RGBCMYWK` colour
patches, `SPI 40 MHz`, `SDO OFF`, and the complete TFT test pattern. Rotation
`1` is upright and is persisted in NVS. The current launcher firmware was
flashed at factory-app offset `0x10000` and readback-verified.

Do not reinterpret a successful driver return value as proof of a working
screen. The physical result above is the acceptance evidence.

The working hardware invariants are:

| Item | Required value |
|---|---|
| Panel | ILI9341, 320×240 landscape at rotation `1` |
| SPI host | `SPI3_HOST` / Arduino `HSPI` |
| SPI write frequency | 40 MHz |
| External SCK | GPIO40, EXT pin 7 |
| External MOSI | GPIO14, EXT pin 9 |
| External MISO/SDO | Not connected; software value `-1` |
| External CS | GPIO5, EXT pin 13 |
| External D/C | GPIO6, EXT pin 5 |
| External reset | GPIO3, EXT pin 1 |
| Power | 3.3 V on EXT pin 15; GND on EXT pin 11 |
| Panel rotation offset | `4` |
| Pixel write format | RGB565 |
| SD bus | Shares GPIO40/GPIO14 on SPI3; SD CS is GPIO12 |

The Cardputer is not managed from this host over Wi-Fi. ADV Console now has a
non-blocking Wi-Fi manager, on-device SSID/password workflow, saved NVS
credentials, boot reconnect and NTP clock sync. Development, flashing, and
logs still use USB. The user physically accepted scanning and connection on
24 November 2026; saved reconnect and NTP remain pending. Do not confuse a
successful build or flash readback with those remaining physical results.

The launcher also contains a USB mass-storage tool based on M5Launcher's
runtime USB-PHY hand-off. It replaces the Storage icon, exports the SD card as
`ADV Console SD`, prevents firmware filesystem access while the host owns the
medium, and remounts only after host eject. It is built, app-only flashed and
digest-verified, but Mac mounting, the animated/connected interface and safe
eject/remount have not yet been physically accepted.

The factory launcher contains `APPS`, an SD package catalogue and `ota_0`
installer. File Server is discoverable only through `APPS`; the persistent
launcher has no Files icon, does not link `FileServerManager`, and cannot start
the server directly. The repaired launcher is flashed at factory offset
`0x10000` with readback verification.
The standalone File Server package is present at `dist/sd/apps/file-server/`.
The user physically accepted v0.2.0 installation/boot through `APPS` and browser
access on 24 November 2026. Individual upload, download, cancellation, deletion,
USB safe-eject and sustained SD/display concurrency tests remain pending.
The standalone server uses `esp_http_server`; do not reintroduce an embedded
Arduino `WebServer` instance or a Files launcher item in the factory firmware.

The standalone Weather app lives in `apps/weather/` and is packaged at
`dist/sd/apps/weather/`. It ports the CYD Weather Micro workflow to the ADV:
MET Norway forecasts, OpenStreetMap search, saved places, current/5-hour/details
screens, and orange PHOSPHOR/83 weather icons. Host tests and firmware build
pass; the user confirmed the forecast displayed correctly on 25 November 2026.
Physical search/save and the remaining individual pages remain unverified.

An in-development standalone Clock app exists in `apps/clock/`; its build and
core host tests pass, but no Clock package is present in `dist/sd/apps/` and
physical installation, city search, timekeeping and speaker/alarm testing
remain unverified. Do not treat a build or speaker API call as audible evidence.

## 2. Collaboration roles and authority

Codex is the project's hardware specialist, but this is a default division of
labour rather than an exclusive ownership boundary. Gemini and other models may
contribute across the launcher, SDK, native apps, SD packaging, app loading,
recovery and firmware integration when the assigned task requires it.

Gemini is explicitly authorised to:

- Design and implement interfaces, services and native applications.
- Create firmware intended for distribution and selection from the SD card.
- Implement or improve the SD catalogue, manifest validation, installer and
  loader that copies a selected ESP32 image into the `ota_0` flash partition.
- Build, package, flash and physically test firmware on the attached Cardputer.
- Edit SDK, lifecycle, tooling, tests and documentation as needed for its task.
- Improve recovery behaviour, provided destructive bootloader or partition-table
  changes are separately approved by the user.

Normal app-only writes are authorised after verifying the exact serial device,
chip and target offset. The user must separately approve any full-chip erase,
partition-table or bootloader write, NVS erase, recovery-backup restoration,
wiring/voltage change, or other action that could make existing data or the
factory launcher difficult to recover.

All contributors MUST:

- Preserve the physically validated display wiring and bus configuration unless
  the user explicitly asks to change the hardware.
- Preserve the external-display/SD shared-bus locking discipline. Do not draw
  through an unguarded raw external-display pointer.
- Inspect and preserve existing worktree changes; never reset, clean, stash or
  discard work that belongs to another contributor.
- Distinguish source review, host tests, build success, flash verification and
  direct user-observed hardware acceptance.
- Keep a recoverable factory launcher and document any remaining failure mode.
- Avoid editing generated artifacts by hand; regenerate them from the build.
- Commit, push, publish, release or open a pull request only when the user asks.

## 3. Hardware-sensitive files

These files are not forbidden, but changes require careful review because they
can affect boot, recovery, wiring or shared-bus safety:

- `platformio.ini`
- `partitions.csv`
- `sdk/config/src/ConfigStore.cpp`
- `sdk/config/src/ConfigStore.h`
- `sdk/config/src/DisplayProfile.cpp`
- `sdk/config/src/DisplayProfile.h`
- `sdk/display/src/DisplayManager.cpp`
- `sdk/display/src/DisplayManager.h`
- `sdk/display/src/Panel_ILI9341_Local.hpp`
- `sdk/keyboard/src/`
- `sdk/network/src/`
- `sdk/clock/src/`
- `sdk/storage/src/StorageManager.cpp`
- `sdk/storage/src/StorageManager.h`
- `sdk/usb/src/`
- `sdk/lifecycle/src/`
- `tools/pio_guard.py`
- `tools/export_artifacts.py`
- `dist/`

`launcher/src/main.cpp` is shared across interface and integration work. Preserve
validated behaviour unless the assigned task deliberately replaces it and the
change is covered by an appropriate recovery and acceptance plan.

## 4. Interface design constraints

- `PHOSPHOR-83-STYLE-GUIDE.md` is the normative visual and interaction
  specification. Read it in full before interface work. Do not substitute a
  generic retro, neon, green-screen, or modern card-based theme.
- Use the guide's shared `PEAK`, `MAIN`, `MID`, `DIM`, `GRID`, `OFF`, and
  `BLACK` roles. The internal panel uses the normative values. The external
  panel has a physically calibrated warmer RGB565 mapping for those same
  roles because the normative values appeared yellow/white on that panel; do
  not alter either mapping without user-observed hardware calibration.
- CLEAN mode is the default. CRT effects are optional on the external display
  only and must never reduce text legibility or input responsiveness.
- The internal display is 240×135. Its launcher is intentionally sparse: 2.5×
  bitmap text, radio/time/battery header, one selected icon and its title.
  Do not add instructions, status paragraphs, or secondary copy to it.
- The validated external display is 320×240 at rotation `1` and hosts the
  detailed tool interface, including SSID selection and password entry.
- The application must remain usable when no SD card is mounted.
- The application must remain usable if external display initialisation fails;
  the internal display is the recovery surface.
- Never block boot on SD, Wi-Fi, or external-panel availability.
- Keyboard input flows through `KeyboardManager` and `KeyEvent`. Preserve
  keyboard navigation; do not make touch or mouse input a requirement.
- `KeyboardManager::poll()` must call the M5Cardputer library's `isChange()`
  even while no key is pressed. That library tracks pressed-key count; skipping
  the release-to-zero transition makes consecutive bare keys disappear and
  creates the false impression that Fn is required.
- `Tab` is the global internal/external keyboard-focus toggle in ADV Console
  and is the standard for future dual-display firmware. Both displays render
  from shared application state; they are not one stretched framebuffer.
- Internal launcher navigation uses the physical labelled arrow keys directly:
  bare `,`/`/` mean left/right. The external SSID list uses bare `;`/`.` for
  up/down. Interpret these only in navigation contexts so password entry can
  still type those punctuation characters.
- Use bounded buffers and avoid large full-screen framebuffers. This is an
  embedded target with limited RAM.
- Avoid dynamic allocation in repeated render or input loops.
- Redraw only when state changes where practical. Keep the loop responsive and
  non-blocking.
- User-facing text must fit the target surface. Truncate deliberately or add
  paging; do not rely on accidental clipping.
- A new interface must expose a clear route back to Home and must retain an
  internal-only recovery action.

For external-screen UI work, prefer pure rendering functions and
hardware-independent view models where practical. Any contributor may perform
the integration, but external drawing must go through the mutex-protected
`DisplayManager::renderExternal(...)` path. Physical behaviour is not accepted
until it has been observed on the device.

## 5. Required workflow

Before editing:

1. Run `git status --short` and preserve every existing change.
2. Read this file, `README.md`, `PHOSPHOR-83-STYLE-GUIDE.md`, and
   `docs/ARCHITECTURE_AND_VALIDATION.md`.
3. Read the complete files to be changed and their direct callers.
4. State the intended scope. If implementation reveals a necessary adjacent
   change, document it rather than silently expanding into unrelated work.

While editing:

1. Keep the patch cohesive and within the assigned feature.
2. Do not mix formatting-only rewrites with behavioural changes.
3. Do not rename public SDK types or change unrelated code.
4. Add or update tests for new pure logic and navigation state where feasible.
5. Mark any unverified device assumption explicitly as unverified.

Before handoff, run:

```bash
python3 -m unittest discover -s tests -p "test_*.py" -v
c++ -std=c++11 -Isdk/config/src \
  tests/test_display_profile.cpp sdk/config/src/DisplayProfile.cpp \
  -o /tmp/cardputer-profile-test && /tmp/cardputer-profile-test
pio run -e launcher-cardputer-adv
pio run -e app-display-test
git diff --check
git status --short
```

When the task includes device integration, a contributor may flash and test the
result after verifying the serial device, ESP32-S3 identity, destination offset
and recovery path. App-only writes to the factory or OTA app partition are
normal development operations. Full-chip erase or restore, bootloader or
partition-table writes, and NVS erasure remain destructive operations requiring
the user's explicit approval.

## 6. Handoff format

Every contributor handoff must contain all of the following:

1. **Outcome** — one concise sentence.
2. **Files changed** — exact repository-relative paths.
3. **Behaviour changed** — user-visible changes and preserved behaviour.
4. **Verification** — exact commands and pass/fail results.
5. **Not verified** — especially anything requiring the physical Cardputer.
6. **Specialist review needed** — `yes` or `no`, with the exact reason.
7. **Worktree warning** — list pre-existing modified files that were not part
   of the assignment.

Do not say “done,” “working,” “fixed,” or “validated” without specifying the
level of evidence: source review, host test, successful build, flash readback,
or user-observed hardware result.

## 7. Known incomplete areas

The following are not implemented or not fully validated. Do not present them
as finished:

- External-primary launcher interface
- Physical end-to-end SD application installation and boot acceptance
- Native one-shot app boot and fail-safe recovery
- JSON configuration import/export from SD
- Sustained concurrent SD and external-display traffic
- Full keyboard validation on the physical device
- Power-loss and boot-recovery testing
- Physical acceptance of saved Wi-Fi reconnect and NTP
- Manual clock-setting interface (timezone handling and NTP service exist)

The cooperative recovery prototype does not protect against an app that fails
before its `setup()` runs.

## 8. Recovery evidence and references

The full pre-change flash backup is outside the repository at:

`<local-backup-dir>/cardputer-adv-full-flash-8MiB.bin`

Its SHA-256 is:

`81212f9333b686bf563d648e5d4892dba622b8afdbb964b80fe909da7dd14fd3`

Do not restore or modify that backup. It is recovery evidence owned by the
user. Hardware implementation references are recorded in the README and
architecture document; source projects include:

- `https://github.com/AndyAiCardputer/zx-spectrum-cardputer-ili9341`
- `https://github.com/guicmg/cardputer_adv_external_screen`
- `https://makerworld.com/en/models/2795834-cardputer-adv-xl-external-2-8-display-mod#profileId-3109591`

When instructions conflict or physical safety is uncertain, stop and ask the
user. Do not guess at pin assignments, voltage, flash offsets, or recovery.
