# PHOSPHOR/83 Terminal (SSH Client)

Standalone SD-installable SSH terminal application (`id: "terminal"`, `version: "0.1.3"`) for the M5Stack Cardputer ADV (`ota_0` partition).

> **Verification status:** Source review, host C++11/Python tests, `pio run -e app-terminal` firmware build, `tools/package_app.py` packaging, and SD-card copy/readback verification have passed. Installation, live Wi-Fi/SSH connectivity, and physical display/keyboard acceptance on the Cardputer ADV remain unverified and are recorded in [`docs/TERMINAL_APP_HANDOFF.md`](../../docs/TERMINAL_APP_HANDOFF.md).

## Features

- **Real SSHv2 client** over the Cardputer's saved Wi-Fi connection (`adv_network`), supporting DNS names and IPv4 addresses, configurable port (default `22`), password authentication, `xterm` PTY allocation (`50×24`), bidirectional non-blocking streaming, timeout/cancellation, and SHA-256 server host-key verification.
- **PHOSPHOR/83 dual-display UI:**
  - External 320×240 ILI9341 display: dynamic terminal grid (`50×24` at `1.0×` down to `16×8` at `3.0×`) with 7 persistent zoom steps (`1.0×`, `1.3×`, `1.7×`, `2.0×`, `2.3×`, `2.7×`, `3.0×`), soft-wrap text reflow, automatic SSH PTY resize (`SIGWINCH`), calibrated warmer amber-orange palette, incremental dirty-row redrawing, steady block cursor, header/footer chrome.
  - Internal 240×135 ST7789V2 display: normative PHOSPHOR/83 palette with the same persistent zoom setting and a cursor-following viewport (`38×12` at `1.0×`), plus full fallback access to all menus/dialogs and ADV Console return if the external panel is absent.
- **Bounded terminal engine:**
  - Primary and alternate screen buffers (`50×24`, 2 bytes/cell = 2,400 bytes each).
  - Fixed `120`-line circular scrollback buffer (12,000 bytes).
  - Incremental ANSI/VT100/xterm parser + UTF-8 decoder with safe ASCII/replacement (`?`) mapping, OSC window title parsing, scroll regions, insert/delete chars & lines, SGR monochrome intensity mapping (`Dim`/`Mid`/`Main`/`Peak` + bold/dim/underline/inverse), and hard sequence bounds.
- **Security & profiles (`adv_terminal` NVS namespace):**
  - Up to `8` saved host profiles (name, host, port, username, auth mode, optional pinned SHA-256 fingerprint and key type).
  - Passwords are shown verbatim while typing so keyboard input can be checked, but are never saved; they are scrubbed with `secureZeroMemory` immediately after authentication or cancellation and excluded from serial logs.
  - First-use SHA-256 host-key confirmation (default action `[ REJECT ]`).
  - Host-key mismatch warning displaying both stored and received SHA-256 fingerprints, defaulting to `[ REJECT ]` and requiring explicit double confirmation to replace a pinned key.

## SSH Library & Dependency Notes

| Item | Value |
|---|---|
| Library | `ewpa/LibSSH-ESP32` |
| Pinned version | `5.10.0` (upstream `libssh-0.11.5`, commit `a09fdd00`, branch `stable-0.11`) |
| Project URL | https://github.com/ewpa/LibSSH-ESP32 (`https://www.ewan.cc/node/157`) |
| Upstream URL | https://www.libssh.org |
| License | GNU LGPL-2.1-or-later with 2-Clause BSD portions (see [`LICENSE`](LICENSE)) |
| Crypto backend | ESP-IDF bundled mbedTLS (`HAVE_LIBMBEDCRYPTO`) |
| Compiled binary size | `1,245,616` bytes (`23.8%` of 5 MiB `ota_0` partition; ~`194 KiB` over `app-file-server`) |
| Static RAM (`pio run`) | `77,316` bytes (`23.6%` of 320 KiB internal SRAM) |
| Runtime worker stack | `28,672` bytes (single persistent FreeRTOS task pinned to Core 0) |
| LibSSH buffer defaults | `BUFFER_SIZE_MAX=16384`, `WINDOW_DEFAULT=8000`, `CHANNEL_MAX_PACKET=32768` |
| App static buffers | `16,800` B screen+alt+scrollback + `4,608` B RX/TX rings = `21,408` B |

**Known library caveat:** `LibSSH-ESP32`'s README recommends disabling `CONFIG_MBEDTLS_HARDWARE_SHA` for maximum concurrency stability in custom ESP-IDF builds. Arduino-ESP32 2.0.16 ships a precompiled SDK with hardware SHA enabled; because `apps/terminal/` runs a single serialized SSH worker task (no concurrent TLS/SSH sessions), risk is minimized, but hardware testing on the ESP32-S3 is required to verify stability during SHA-256/HMAC traffic.

## Keyboard Map

### Navigation Screens (Profile List, Menus, Dialogs)

| Key | Action |
|---|---|
| `Fn+;` / `Fn+.` (or bare `;` / `.` on lists) | Up / Down |
| `Fn+,` / `Fn+/` (or bare `,` / `/` on buttons) | Left / Right |
| `Enter` | Select / Connect / Confirm |
| `N` / `E` / `D` (on Profile List) | New profile / Edit profile / Delete profile (press `D` twice) |
| `Tab` | Toggle display focus (internal / external), or next field in Profile Editor |
| `Esc` (`Fn+\``) or `Q` (on Profile List) | Back / Cancel / Return to ADV Console |

### Active Terminal Input Mode

| Key | Action |
|---|---|
| Printable ASCII (including `, . ; / \``) | Sent verbatim to remote SSH session |
| `Fn+;` / `Fn+.` | Scroll local scrollback up / down on the main shell (sends ANSI Up/Down inside full-screen alt-screen apps such as `nano`/`vim`/`less`) |
| `Ctrl+;` / `Ctrl+.` (or `Ctrl+Fn+;` / `Ctrl+Fn+.`) | ANSI Up / Down arrow sequences (`CSI A/B` or `SS3` in DECCKM — bash history & line editing) |
| `Fn+,` / `Fn+/` | ANSI Left / Right arrow sequences (`CSI D/C` or `SS3` in DECCKM) |
| `Enter` | Negotiated Enter (`\r` by default, or `\r\n`) |
| `Del` (Backspace) | `0x7F` (DEL, default) or `0x08` (BS), configurable in Local Menu |
| `Tab` (bare) | Sends `0x09` to remote shell |
| `Esc` (`Fn+\``) | Sends `0x1B` to remote session (or exits local scrollback view) |
| `Ctrl` + letter / symbol | Standard control bytes (`Ctrl+C` = `0x03`, `Ctrl+D` = `0x04`, `Ctrl+L` = `0x0C`, `Ctrl+Z` = `0x1A`, etc.) |
| `Ctrl+-` / `Ctrl+_` | Decrease terminal text size (`3.0×` → `2.7×` → `2.3×` → `2.0×` → `1.7×` → `1.3×` → `1.0×`) with live reflow and PTY resize |
| `Ctrl+=` / `Ctrl++` | Increase terminal text size (`1.0×` → `1.3×` → `1.7×` → `2.0×` → `2.3×` → `2.7×` → `3.0×`) with live reflow and PTY resize |
| **`Fn+Enter`** (or `Ctrl+Enter`) | **Open / close Local Command Menu** |
| `Fn+Tab` or `Ctrl+Tab` | Toggle internal/external display focus without leaving session |
| `Ctrl+Fn+,` / `Ctrl+Fn+/` | Pan internal viewport left / right |

### Local Command Menu (`Fn+Enter` / `Ctrl+Enter`)

1. `DISCONNECT SESSION`
2. `RECONNECT HOST` (prompts for password)
3. `PROFILE LIST`
4. `RETURN TO ADV CONSOLE`
5. `CLEAR LOCAL SCROLLBACK`
6. `RESET TERMINAL STATE`
7. `LOCAL ECHO: OFF/ON`
8. `BACKSPACE: DEL (0x7F) / BS (0x08)`
9. `CONNECTION & HOST KEY` (shows target, state, key type, full SHA-256 fingerprint, RX/TX and dropped counts)

## Build and Package

```bash
pio run -e app-terminal

python3 tools/package_app.py \
  --manifest apps/terminal/manifest.json \
  --binary dist/app-terminal/app-terminal-firmware.bin \
  --out dist/sd/apps/terminal
```

Copy `dist/sd/apps/terminal/` to `SD:/apps/terminal/`, then select **APPS** in ADV Console to install **Terminal** into `ota_0`.
