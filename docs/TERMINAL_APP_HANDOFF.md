# Terminal App Handoff (`apps/terminal/`) — For Codex Hardware Integration

**Date:** 25 November 2026
**Branch:** `codex/winamp-sd-app` (preserved dirty worktree; uncommitted)
**Evidence level completed:** Source review, host-side C++11 and Python tests, `app-terminal` ESP32-S3 firmware build, SD packaging, and byte-for-byte SD-card readback verification.
**Not performed:** Installation into `ota_0`, live Wi-Fi/SSH connection testing, and physical hardware acceptance. Do **not** treat Terminal as connecting on the Cardputer until observed on physical hardware.

---

## 1. Outcome

Implemented and reviewed v0.1.2 of **Terminal**, an SD-installable PHOSPHOR/83 SSHv2 client (`apps/terminal/`) targeting the Cardputer ADV `ota_0` partition using `ewpa/LibSSH-ESP32@5.10.0`. v0.1.2 displays password characters verbatim while they are being entered so physical keyboard mapping can be diagnosed; passwords remain excluded from persistence and logs and are scrubbed after submit or cancellation. Persistent `1×`/`2×`/`3×` terminal text zoom remains available on both displays with Terminal-only `Ctrl+-`/`Ctrl+_` and `Ctrl+=`/`Ctrl++` controls while retaining the fixed `50×24` SSH PTY.

### Codex correction review

- Retained ownership of the TCP file descriptor passed through `SSH_OPTIONS_FD` and now closes it after libssh cleanup. Libssh 0.10 and later do not close caller-supplied descriptors.
- Added checked failures for every SSH session option.
- Added complete handling for short channel writes so queued input cannot lose an unwritten suffix.
- Cleared scrollback on each successful new connection so one host cannot expose terminal history from a prior host.
- Added regression checks for socket ownership, short-write handling, and cross-session scrollback clearing.
- Added Terminal-screen-only `Ctrl+-/_` and `Ctrl+=/+` zoom interception before SSH transmission, bounded to `1×`/`2×`/`3×` and persisted in `adv_terminal` NVS.
- Kept the SSH PTY fixed at `50×24`; zoom changes only the cursor-following view on both displays and requires no extra framebuffer.

---

## 2. Architecture

Terminal separates hardware-independent C++11 logic from ESP32/M5GFX platform adapters:

| Component | Files | Responsibility | Host-testable? |
|---|---|---|---|
| Shared types & helpers | `apps/terminal/src/TerminalTypes.h` | Fixed dimensions (`50×24` grid, `120`-line scrollback, `38×12` internal viewport at `1×`), bounded `1×`/`2×`/`3×` text scale, 2-byte `TerminalCell`, bounded string copies, `secureZeroMemory` | Yes (pure C++11) |
| Bounded ring buffer | `apps/terminal/src/RingBuffer.h` | Fixed-capacity `FixedByteRing<N>` with explicit dropped-byte counters (`4096 B` RX, `512 B` TX) | Yes (pure C++11) |
| Secure password buffer | `apps/terminal/src/PasswordBuffer.h` | `PasswordBuffer<64>` with bounded storage and volatile zeroing on `backspace()`, `clear()`, and destruction; renderer shows its current contents only while typing | Yes (pure C++11) |
| Screen & scrollback model | `apps/terminal/src/TerminalBuffer.h`, `.cpp` | Primary + alternate `50×24` screens, `120`-line circular scrollback, delayed VT100 xenl wrap, scroll regions, save/restore cursor, dirty row bitmask (`uint32_t`) | Yes (pure C++11) |
| ANSI/VT + UTF-8 parser | `apps/terminal/src/AnsiParser.h`, `.cpp` | Incremental byte-wise state machine: C0 controls, CSI cursor/erase/insert/delete/scroll/SGR/DEC private modes (`?1`, `?6`, `?7`, `?25`, `?47`, `?1047`, `?1049`), bounded OSC title (`0;`, `2;`), DCS/APC/PM skip, incremental UTF-8 with ASCII/replacement (`?`) mapping | Yes (pure C++11) |
| Keyboard encoder | `apps/terminal/src/KeyEncoder.h`, `.cpp` | Maps `KeyEvent`-equivalent input into ANSI sequences, Ctrl bytes, DEL/BS, CR/CRLF, repeat throttling, and local chords (`Ctrl+Enter`, `Fn+Tab`, `Ctrl+Arrows`, `Ctrl+-/_`, `Ctrl+=/+`) | Yes (pure C++11) |
| Host profile & known-host model | `apps/terminal/src/HostProfile.h`, `.cpp` | Up to `8` host profiles (`ProfileCatalog`), DNS/IPv4/port/username validation, constant-time SHA-256 host-key comparison (`FirstUse`/`Match`/`Mismatch`/`Invalid`), 2-line 35-char fingerprint formatter | Yes (pure C++11) |
| Connection state machine | `apps/terminal/src/ConnectionState.h`, `.cpp` | All 12 explicit states (`NoWifi`, `Resolving`, `Connecting`, `SshHandshake`, `HostVerification`, `Authenticating`, `OpeningPty`, `Connected`, `Disconnecting`, `Disconnected`, `Failed`, `Cancelled`), validated transitions, no auto-reconnect | Yes (pure C++11) |
| Transport interface & host mock | `apps/terminal/src/SshTransport.h`, `MockSshTransport.h`, `.cpp` | Abstract `ISshTransport` + deterministic `MockSshTransport` (excluded from firmware `build_src_filter`) | Yes (pure C++11) |
| Application controller | `apps/terminal/src/TerminalController.h`, `.cpp` | Pure C++11 state machine for all 10 screens, profile editing, password lifecycle, host-key TOFU & mismatch double-confirm, local scrollback, local menu, and bounded RX drain (`512 B/tick`) | Yes (pure C++11) |
| Real SSH transport | `apps/terminal/src/LibSshTransport.h`, `.cpp` | Persistent FreeRTOS Core 0 worker (`28,672 B` stack), `lwip_getaddrinfo`, non-blocking `select()` TCP connect with `150 ms` cancel slices, non-blocking `ssh_connect` & `ssh_userauth_password`, `ssh_get_server_publickey` + SHA-256 hash, `xterm` PTY (`50×24`), bidirectional streaming | ESP32-S3 firmware |
| NVS persistence | `apps/terminal/src/TerminalStorage.h`, `.cpp` | Dedicated NVS namespace `adv_terminal`; stores profiles, pinned SHA-256 fingerprints, and terminal settings; never writes passwords | ESP32-S3 firmware |
| PHOSPHOR/83 renderer | `apps/terminal/src/TerminalRenderer.h`, `.cpp` | External `320×240` (warmer calibrated orange palette) & internal `240×135` (normative amber palette); dirty-row batched run rendering; zero heap allocation during drawing | ESP32-S3 firmware |
| App entry point | `apps/terminal/src/main.cpp` | `AppLifecycle::commitCooperativeRecovery()`, `ConfigStore` + validated external display wiring, `StorageManager::beginBus()` shared SPI3 mutex, `DisplayManager::renderExternal(...)`, `NetworkManager`, `ClockManager`, `KeyboardManager` | ESP32-S3 firmware |

No shared SDK files, launcher files, partition tables, or display wiring files were modified.

---

## 3. Exact Files Changed

### New files created
- `apps/terminal/manifest.json`
- `apps/terminal/README.md`
- `apps/terminal/LICENSE`
- `apps/terminal/src/TerminalTypes.h`
- `apps/terminal/src/RingBuffer.h`
- `apps/terminal/src/PasswordBuffer.h`
- `apps/terminal/src/TerminalBuffer.h`
- `apps/terminal/src/TerminalBuffer.cpp`
- `apps/terminal/src/AnsiParser.h`
- `apps/terminal/src/AnsiParser.cpp`
- `apps/terminal/src/KeyEncoder.h`
- `apps/terminal/src/KeyEncoder.cpp`
- `apps/terminal/src/HostProfile.h`
- `apps/terminal/src/HostProfile.cpp`
- `apps/terminal/src/ConnectionState.h`
- `apps/terminal/src/ConnectionState.cpp`
- `apps/terminal/src/SshTransport.h`
- `apps/terminal/src/MockSshTransport.h`
- `apps/terminal/src/MockSshTransport.cpp`
- `apps/terminal/src/TerminalController.h`
- `apps/terminal/src/TerminalController.cpp`
- `apps/terminal/src/LibSshTransport.h`
- `apps/terminal/src/LibSshTransport.cpp`
- `apps/terminal/src/TerminalStorage.h`
- `apps/terminal/src/TerminalStorage.cpp`
- `apps/terminal/src/TerminalRenderer.h`
- `apps/terminal/src/TerminalRenderer.cpp`
- `apps/terminal/src/main.cpp`
- `tests/test_terminal_core.cpp`
- `tests/test_terminal_contract.py`
- `docs/TERMINAL_APP_HANDOFF.md`
- `dist/app-terminal/` (generated by `pio run -e app-terminal` via `tools/export_artifacts.py`)
- `dist/sd/apps/terminal/` (generated by `tools/package_app.py`)

### Existing files updated (preserving all pre-existing MP3 Player entries)
- `platformio.ini` (appended `[env:app-terminal]` after `[env:app-mp3-player]`)
- `README.md` (added Terminal repository listing, build/package commands, and session status bullet while preserving all MP3 Player lines)

---

## 4. User-Visible Behavior

1. **Profile List (`ProfileList`)**: Lists up to 8 saved SSH profiles (`user@host:port`, `[KEY]`/`[NEW]` indicator) plus `[ + ADD SSH PROFILE ]`. Works offline for adding/editing/deleting profiles; shows `[!] WI-FI NOT CONNECTED` when offline. Deleting requires pressing `D` twice.
2. **Add / Edit Profile (`ProfileEdit`)**: Fields for Name (1–24), Host (DNS or IPv4, 1–64), Port (`1..65535`, default `22`), Username (1–32), and Pinned Host Key status (clearable with `Del`/`Enter`), plus `[ SAVE ]` / `[ CANCEL ]`. Inline `[ERR]` validation banner.
3. **Password Prompt (`PasswordPrompt`)**: Prompts on every connect, displays entered characters verbatim with a block cursor for keyboard diagnosis, never persists or logs passwords, and wipes the password buffer immediately on submit or `Esc`.
4. **Connecting Progress (`Connecting`)**: Shows state tag and stage (`RESOLVING`, `CONNECTING`, `SSH HANDSHAKE`, `HOST VERIFY`, `AUTHENTICATING`, `OPENING PTY`), segmented 6-step bar, spinner, elapsed seconds, and `ESC CANCEL`.
5. **First-Use Host-Key Confirmation (`HostKeyFirstUse`)**: Displays host:port, key type, and full SHA-256 fingerprint on two grouped 35-character lines. Defaults to `[ REJECT ]`; choosing `[ ACCEPT & SAVE ]` pins the fingerprint in NVS `adv_terminal`.
6. **Host-Key Mismatch Warning (`HostKeyMismatch`)**: Displays `[ERR] HOST KEY CHANGED`, host:port, MITM warning, and **both** `STORED SHA-256` and `RECEIVED SHA-256` fingerprints. Defaults to `[ REJECT ]`; choosing `[ REPLACE KEY ]` requires an explicit second Enter (`[ CONFIRM REPLACE ]`) before overwriting the pinned key.
7. **Terminal (`Terminal`)**: Fixed `50×24` PTY and PHOSPHOR/83 amber terminal with incremental dirty-row redrawing, monochrome intensity mapping (bold/dim/underline/inverse), OSC title, steady block cursor, `120`-line local scrollback, and persistent `1×`/`2×`/`3×` text zoom. Zoomed views are cursor-following windows over the unchanged PTY; the internal `240×135` display shows `38×12` cells at `1×`.
8. **Local Command Menu (`LocalMenu`, opened with `Ctrl+Enter`)**: Disconnect, Reconnect, Profile List, Return to ADV Console, Clear Local Scrollback, Reset Terminal State, Toggle Local Echo, Toggle Backspace (`DEL`/`BS`), Connection & Host Key Details (`HostDetails`).
9. **Connection Error / Session Ended (`ConnectionError`)**: Displays final state (`NO WI-FI`, `FAILED`, `DISCONNECTED`, `CANCELLED`), host, short sanitized error, and explicit `[ RECONNECT ]`, `[ PROFILES ]`, `[ CONSOLE ]` buttons. Never auto-reconnects.

---

## 5. Keyboard Map

- **Global / Navigation screens**: `Fn+;`/`.` (and bare `;`/`.` on lists) = Up/Down; `Fn+,`/`/` (and bare `,`/`/` on dialog buttons) = Left/Right; `Enter` = Activate; `Tab` = Toggle display focus (or next field in Profile Editor); `Esc`/`Q` on Profile List = Return to ADV Console; `N`/`E`/`D` on Profile List = New/Edit/Delete.
- **Profile Editor & Password Prompt**: Bare punctuation (`, . ; / \``) types verbatim so IPv4/hostnames and complex passwords work cleanly; `Fn+;`/`Fn+.` moves between fields in Profile Editor.
- **Active Terminal**:
  - Printable ASCII (including `, . ; / \``): sent verbatim
  - `Fn+;` / `Fn+.` / `Fn+,` / `Fn+/`: ANSI arrow keys (`CSI A/B/D/C` or `SS3` when DECCKM active)
  - `Enter`: `\r` (or `\r\n` if configured); repeat suppressed
  - `Del` (Backspace): `0x7F` (DEL default) or `0x08` (BS); repeat enabled
  - `Tab` (bare): `0x09` to remote shell; repeat suppressed
  - `Esc` (`Fn+\``): `0x1B` to remote shell (or exits scrollback view when scrolled back)
  - `Ctrl` + letter/symbol: standard control byte (`Ctrl+C` = `0x03`, `Ctrl+D` = `0x04`, `Ctrl+L` = `0x0C`, `Ctrl+Z` = `0x1A`, `Ctrl+[` = `0x1B`, etc.); repeat suppressed
  - `Ctrl+-` / `Ctrl+_`: decrease terminal text size to a minimum of `1×`; handled locally and never sent over SSH
  - `Ctrl+=` / `Ctrl++`: increase terminal text size to a maximum of `3×`; handled locally and never sent over SSH
  - **`Ctrl+Enter`**: Open/close Local Command Menu (verified conflict-free in `sdk/keyboard/src/KeyboardManager.cpp`)
  - `Fn+Tab` / `Ctrl+Tab`: Toggle internal/external display focus
  - `Ctrl+Fn+;` / `Ctrl+Fn+.`: Scroll local scrollback up/down (keys never sent to remote host)
  - `Ctrl+Fn+,` / `Ctrl+Fn+/`: Pan internal 38-col viewport horizontally

---

## 6. SSH Library, Version, License, and Limitations

- **Library:** `ewpa/LibSSH-ESP32`
- **Pinned version in `platformio.ini`:** `ewpa/LibSSH-ESP32@5.10.0`
- **Upstream base:** `libssh-0.11.5` (commit `a09fdd00`, branch `stable-0.11`)
- **Project URLs:** https://github.com/ewpa/LibSSH-ESP32 | https://www.ewan.cc/node/157 | https://www.libssh.org
- **License:** GNU LGPL-2.1-or-later with 2-Clause BSD portions (retained in `apps/terminal/LICENSE`). Note static-linking compliance obligations under LGPL-2.1 Section 6 if distributing binaries.
- **Crypto backend:** Uses Arduino-ESP32 / ESP-IDF bundled mbedTLS (`HAVE_LIBMBEDCRYPTO=1`), avoiding duplicate crypto code.
- **Build compatibility:** Compiled and linked cleanly against pinned `espressif32@6.7.0` / Arduino-ESP32 `2.0.16` / ESP32-S3 with zero warnings in `apps/terminal/src/`.
- **Known limitations:**
  1. `LibSSH-ESP32`'s README recommends disabling `CONFIG_MBEDTLS_HARDWARE_SHA` when running concurrent TLS/SSH tasks; Arduino-ESP32 `2.0.16` precompiled libs have it enabled. Terminal mitigates this by running only one serialized SSH session in a single FreeRTOS worker, but physical handshake/throughput stability must be verified on hardware.
  2. Password authentication only in v0.1.2 (no SSH private-key or keyboard-interactive auth yet).
  3. Default `LibSSH-ESP32` internal limits (`BUFFER_SIZE_MAX=16384`, `WINDOW_DEFAULT=8000`, `CHANNEL_MAX_PACKET=32768`) are used; heavy key exchange (e.g., 4096-bit RSA + DH-GEX) peak heap consumption has not yet been measured on hardware.

---

## 7. Security Decisions

1. **No saved passwords:** Passwords are never written to NVS (`adv_terminal`), SD, logs, manifests, or test fixtures. `test_terminal_contract.py` enforces that `TerminalStorage.cpp` writes no password/secret keys and `LibSshTransport.cpp` never logs password variables to `Serial`.
2. **Immediate secret scrubbing:** `PasswordBuffer::clear()`, `SshConnectParams::wipeSecrets()`, and `secureZeroMemory(localPw, sizeof(localPw))` use `volatile uint8_t*` writes immediately after submit, authentication attempt, cancel, or disconnect.
3. **Fail-closed TOFU & pinned SHA-256 verification:** Every session fetches the server host key via `ssh_get_server_publickey()` + `ssh_get_publickey_hash(..., SSH_PUBLICKEY_HASH_SHA256, ...)`. Unknown hosts prompt with default `[ REJECT ]`; changed keys display both stored and received SHA-256 fingerprints, default to `[ REJECT ]`, and require explicit navigation plus a second Enter confirmation to replace.
4. **No raw TCP fallback:** Transport is genuine SSHv2 via `libssh`; there is no unencrypted fallback.
5. **No uncontrolled reconnect loop:** All reconnects require an explicit user action (and password re-entry).

---

## 8. RAM and Firmware-Size Measurements

Measured from `/opt/homebrew/bin/pio run -e app-terminal`:

- **Static RAM (`.data` + `.bss`):** `77,316` bytes (`23.6%` of `327,680` bytes internal SRAM; comparable to the `75,828`-byte factory launcher).
- **App static terminal/queue structures included in static RAM:**
  - Primary screen (`50×24 × 2 B`): `2,400` bytes
  - Alternate screen (`50×24 × 2 B`): `2,400` bytes
  - Fixed scrollback (`120 × 50 × 2 B`): `12,000` bytes
  - RX + TX fixed ring buffers (`4096 + 512 B`): `4,608` bytes
  - Total terminal/queue buffers: `21,408` bytes (zero dynamic allocation during rendering or I/O loops).
- **Runtime dynamic allocations to verify on hardware:**
  - Dedicated persistent `ssh_worker` FreeRTOS stack: `28,672` bytes (allocated once in `setup()`).
  - Wi-Fi/lwIP + `libssh` session/channel/crypto buffers during active handshake & session.
- **Exported & packaged binary size:** `1,245,616` bytes (`23.76%` of the 5 MiB `ota_0` partition `0x500000` / `5,242,880` bytes). Note PlatformIO displays `59.4%` against the 2 MiB `factory` slot in `partitions.csv`.
- **ESP32 image magic:** `0xE9` (verified).
- **SHA-256:** `2c4b38c24b62152764a0d27162f3f402077e384e8cf13480fa66b4bbbecef131` (verified identical across the exported build, repository package, and SD-card readback).

---

## 9. Exact Verification Commands and Results

| Level | Command | Result |
|---|---|---|
| Host Python tests | `python3 -m unittest discover -s tests -p "test_*.py" -v` | **PASS** — `36` tests run (`35 ok`, `1 skipped`: pre-existing `test_weather_http` requires `app-weather` libdeps) |
| Terminal C++11 host tests | `c++ -std=c++11 -Wall -Wextra -Werror -Iapps/terminal/src tests/test_terminal_core.cpp apps/terminal/src/{TerminalBuffer,AnsiParser,KeyEncoder,HostProfile,ConnectionState,MockSshTransport,TerminalController}.cpp -o /tmp/cardputer-terminal-core-test && /tmp/cardputer-terminal-core-test` | **PASS** — `ALL TERMINAL CORE TESTS PASSED` (zero warnings) |
| Existing C++11 host tests | `test_display_profile.cpp`, `test_app_manifest.cpp`, `test_file_server_path.cpp`, `test_mp3_folder_catalog.cpp` | **PASS** — all 4 compiled & exited 0 |
| Firmware build | `/opt/homebrew/bin/pio run -e app-terminal` | **PASS** — `RAM 77316 B (23.6%)`, `Flash 1245249 B`, exported `1245616 B` |
| Packaging | `python3 tools/package_app.py --manifest apps/terminal/manifest.json --binary dist/app-terminal/app-terminal-firmware.bin --out dist/sd/apps/terminal` | **PASS** — `1245616 bytes, sha256=2c4b38c24b62...` |
| Package binary comparison | `cmp -s dist/app-terminal/app-terminal-firmware.bin dist/sd/apps/terminal/app.bin` + magic & SHA-256 check | **PASS** — `BINARY_IDENTICAL=OK`, `MAGIC=0xE9`, SHA-256 matches `manifest.json` |
| SD-card copy/readback | Copy package files to `<sd-mount>/apps/terminal/`, `sync`, then compare both files and recheck manifest size/SHA-256/image magic | **PASS** — both files match; manifest size and SHA-256 match; `MAGIC=0xE9` |
| Launcher & display-test builds | `pio run -e launcher-cardputer-adv` and `pio run -e app-display-test` | **SKIPPED INTENTIONALLY** — `post:tools/export_artifacts.py` would overwrite pre-existing modified `dist/launcher-cardputer-adv/launcher-cardputer-adv-firmware.bin` and `dist/app-display-test/app-display-test-firmware.bin` (and `.sha256` files) already dirty in the worktree |
| Hygiene | `git diff --check` and `git status --short` | **PASS** — clean whitespace, all pre-existing dirty files preserved |
| Flash verification | Not run (prohibited for this handoff) | **NOT VERIFIED** |
| Physical hardware acceptance | Not run (prohibited for this handoff) | **NOT VERIFIED** |

---

## 10. Build and Package Paths

- PlatformIO environment: `app-terminal`
- Exported firmware artifacts: `dist/app-terminal/app-terminal-firmware.bin` (`.sha256`, `bootloader.bin`, `partitions.bin`)
- Packaged SD bundle: `dist/sd/apps/terminal/` (`app.bin` + `manifest.json`)
- Mounted SD bundle: `<sd-mount>/apps/terminal/` (byte-for-byte readback verified)
- Target SD path on Cardputer ADV: `SD:/apps/terminal/`

---

## 11. Known Limitations

1. **Auth modes:** Password authentication only in v0.1.2 (no public-key or keyboard-interactive auth).
  2. **Terminal features:** Fixed `50×24` PTY with persistent `1×`/`2×`/`3×` display zoom (not PTY resize), monochrome PHOSPHOR/83 attribute mapping (no multicolor), UTF-8 mapped to printable ASCII / `?` replacement rather than full Unicode glyph tables, no mouse reporting or SFTP/SCP.
3. **DNS cancel latency:** `lwip_getaddrinfo` is synchronous during the `Resolving` stage (cancel is checked immediately when DNS returns, whereas TCP connect, SSH handshake, host verification, and password auth check cancel every `15–150 ms`).
4. **Cooperative recovery limitation:** Same as all Cardputer OS apps (`AppLifecycle::commitCooperativeRecovery()` cannot recover from a crash prior to `setup()`).
5. **External/internal redraw coupling:** Both displays update from the same `loop()` tick; under very high remote output bursts (`cat` of large files), `kMaxRxDrainPerTick = 512` bounds work per frame, though real SPI transfer latency should be benchmarked on hardware.

---

## 12. Hardware Assumptions (Unverified on Physical Device)

- External ILI9341 panel (`320×240`, rotation `1`, 40 MHz HSPI/SPI3, `GPIO40/14/5/6/3`, `MISO=-1`) initializes reliably with `StorageManager::beginBus()` without mounting SD.
- Cardputer ADV TCA8418 keyboard simultaneously reports `keys.ctrl` + `keys.enter` for `Ctrl+Enter`, `keys.ctrl` + `keys.fn` + `;`/`.` for `Ctrl+Up`/`Ctrl+Down`, and `keys.fn` + `keys.tab` for `Fn+Tab`.
- `28,672`-byte FreeRTOS worker stack is sufficient for `libssh-0.11.5` key exchange (ed25519, ecdsa-sha2-nistp256, rsa-sha2-256/512, curve25519-sha256) without stack overflow or heap exhaustion alongside Wi-Fi + M5GFX.
- Arduino-ESP32 2.0.16 precompiled `CONFIG_MBEDTLS_HARDWARE_SHA` does not destabilize single-session `LibSSH-ESP32` handshakes or sustained traffic.
- `M5Cardputer.Speaker.tone(1800.0f, 35)` on BEL does not interfere with SPI/Wi-Fi.

---

## 13. Work That Needs Codex Hardware Review

1. **Discover Terminal in ADV Console `APPS`**, install it to `ota_0`, verify the installer readback SHA-256, and boot Terminal. The package is already present and readback-verified at `SD:/apps/terminal/`.
2. **Measure runtime heap & worker stack high-water mark** (`ESP.getFreeHeap()`, `uxTaskGetStackHighWaterMark()`) across idle, DNS/TCP connect, Ed25519 & RSA SSH handshakes, sustained `ls -laR` / `top` / `nano` traffic, and repeated disconnect/reconnect cycles. Adjust `kWorkerStackBytes` if margin is tight.
3. **Verify hardware keyboard matrix chords** on the Cardputer ADV TCA8418:
   - `Ctrl+Enter` opens/closes Local Menu
   - `Ctrl+-/_` and `Ctrl+=/+` change text scale only on the Terminal screen, persist across restart, and never leak bytes to the remote shell
   - `Ctrl+C`, `Ctrl+D`, `Ctrl+L`, `Ctrl+Z` send expected control bytes
   - `Fn+;`, `Fn+.`, `Fn+,`, `Fn+/` send arrow keys; bare `; . , /` type punctuation in Terminal, Profile Editor, and Password Prompt
   - `Ctrl+Fn+;` / `Ctrl+Fn+.` scroll local history without leaking bytes to remote shell
   - `Fn+Tab` toggles focus in active Terminal; bare `Tab` triggers remote shell completion
4. **Test real SSH servers (e.g., OpenSSH on macOS/Linux/Raspberry Pi):**
   - First-use SHA-256 fingerprint match against `ssh-keygen -lf` (Note: Terminal displays uppercase hex SHA-256 grouped in 8-char blocks; verify readability and confirm whether OpenSSH base64 SHA256 display should also be shown if desired)
   - Pin persistence across reboot (`adv_terminal` NVS namespace)
   - Host-key mismatch rejection and double-confirm replacement
   - Wrong password rejection, timeout, and mid-connect `Esc` cancellation
   - Interactive shell (`bash`/`zsh`), full-screen alternate-screen TUI (`vi`/`nano`/`top`), scrollback, and clean disconnect
5. **Verify visual legibility & external-absent fallback:**
   - External 320×240 amber contrast (bold/dim/underline/inverse/cursor), absence of flicker or clipping
   - Disconnect/disable external screen and confirm every screen (Profile List -> Edit -> Password -> Host Key -> Terminal -> Local Menu -> Return to ADV Console) works on the internal 240×135 panel
6. **Verify clean return to ADV Console** via `AppLifecycle::returnToLauncher()` from Profile List, Error screen, and Local Menu.

---

## 14. Pre-Existing MP3 and Other Worktree Changes Preserved

All pre-existing uncommitted work on branch `codex/winamp-sd-app` was inspected and preserved untouched:

- `apps/mp3-player/` (all files untouched)
- `dist/app-mp3-player/` (untouched)
- `dist/sd/apps/mp3-player/` and `dist/sd/mp3-player-package.zip` (untouched)
- `tests/test_mp3_folder_catalog.cpp` (untouched; executed and passing)
- `dist/app-display-test/app-display-test-firmware.bin` & `.sha256` (untouched; build skipped to preserve byte-for-byte)
- `dist/launcher-cardputer-adv/launcher-cardputer-adv-firmware.bin` & `.sha256` (untouched; build skipped to preserve byte-for-byte)
- All numbered duplicate firmware files under `dist/app-display-test/` (`2.bin`, `3.bin`, `4.bin`) and `dist/launcher-cardputer-adv/` (`3.bin`, `4.bin`, `5.bin`) (preserved untouched)
- Pre-existing MP3 Player entries in `platformio.ini` and `README.md` (preserved intact)
