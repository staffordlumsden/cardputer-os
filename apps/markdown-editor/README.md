# Markdown Editor (`markdown-editor`)

Standalone, SD-installable dual-screen PHOSPHOR/83 Markdown editor for **ADV Console** on the **M5Stack Cardputer ADV** (ESP32-S3FN8).

- **App ID:** `markdown-editor`
- **SD package location:** `SD:/apps/markdown-editor/` (`dist/sd/apps/markdown-editor/`)
- **User documents folder:** `SD:/documents/`
- **Maximum document size:** `32,768` bytes (32 KiB statically bounded buffer; zero dynamic allocation during editing, wrapping, or rendering)
- **Preferences namespace (NVS):** `adv_mdedit` (persists content font scale and CLEAN/CRT preference)

## Viewing Modes

| Mode | External Display (320 × 240 ILI9341) | Internal Display (240 × 135 ST7789V2) |
|---|---|---|
| **EDIT** (default) | Monospaced Markdown source editor with block cursor, word wrapping, and scrollbar | Filename, modified indicator (`*`), `LN:COL`, byte usage, SD status, and compact quick-nav bar |
| **PREVIEW** | Read-only formatted Markdown view | Source context around current cursor line and document metadata |
| **DUAL** | Formatted Markdown preview updated on a 150 ms debounce after edits | Live editable Markdown source operating on the shared document model |

If external display initialisation fails, the editor falls back to an **internal-only** mode supporting editing, formatted preview, file browser, save/open dialogs, and returning to ADV Console.

## Keyboard Shortcuts (Cardputer ADV)

| Shortcut | Action | Cardputer ADV Key Matrix Notes |
|---|---|---|
| `Ctrl + N` | New document | Prompts before discarding unsaved edits (default: `[ CANCEL ]`) |
| `Ctrl + O` | Open Markdown document | Opens `SD:/documents/` file browser |
| `Ctrl + S` | Save current document | Opens filename dialog if untitled; auto-appends `.md` |
| `Ctrl + Shift + S` | Save As | Saves under a new filename with overwrite confirmation |
| `Ctrl + P` | Toggle Edit / Preview | Preserves cursor, contents, scroll position, and modified state |
| `Ctrl + D` | Toggle Dual Mode | Switches between Dual (internal edit + external preview) and Edit |
| `Ctrl + -` | Decrease font scale | Clamps at `2x`; matches both `-` and `_` (M5Cardputer reports `value_second` under `Ctrl`) |
| `Ctrl + =` | Increase font scale | Clamps at `3x`; matches both `=` and `+` (M5Cardputer reports `value_second` under `Ctrl`) |
| `Ctrl + M` / `Esc` (`Fn + \``) | Command menu / Back / Cancel | Keyboard-accessible fallback for every essential operation |
| `Ctrl + Q` | Return to ADV Console | Prompts before discarding unsaved edits |
| `Fn + ; / . / , / /` | Arrow keys (Up/Down/Left/Right) | Bare `; . , /` remain normal punctuation while typing; also navigate in menus/preview |
| `Enter` | Newline (preserves indent) / Confirm | Preserves leading indentation up to 16 spaces |
| `Backspace` | Delete previous character | Also steps up a directory in the file browser |
| `Tab` | Switch display focus | Global ADV Console internal/external focus toggle |

Any unmapped `Ctrl + <key>` combination is consumed rather than inserted into the document.

## Adjustable Content Font Scales

Rendered using M5GFX fixed-point 5×7 GLCD bitmap scaling (`2.0f`, `2.5f`, `3.0f`) with exact integer cell metrics:

| Scale | Label | Cell Size (W × H) | External Grid (306 × 204) | Internal Grid (230 × 106) |
|---|---|---|---|---|
| `2×` | Compact | `12 × 16 px` | `25 cols × 12 rows` | `19 cols × 6 rows` |
| `2.5×` | Standard (default) | `15 × 20 px` | `20 cols × 10 rows` | `15 cols × 5 rows` |
| `3×` | Large | `18 × 24 px` | `17 cols × 8 rows` | `12 cols × 4 rows` |

## Supported Markdown Syntax

- Headings: `#`, `##`, `###` (with visual hierarchy and underlines)
- Bold (`**text**`, `__text__`), italic (`*text*`, `_text_`), and bold+italic (`***text***`)
- Unordered lists (`-`, `*`, `+`), ordered lists (`1.`), and task lists (`- [ ]`, `- [x]`)
- Blockquotes (`>`)
- Inline code (`` `code` ``) and fenced code blocks (```` ``` ```` / `~~~` with optional language label)
- Horizontal rules (`---`, `***`, `___`)
- Links (`[label](url)`) displaying readable label and destination
- Ordinary paragraphs, blank lines, and line breaks
- Unsupported constructs (e.g., images `![alt](url)`, unclosed markers) degrade gracefully without modifying the raw source

## Failure-Aware SD Save Procedure

All SD operations execute under `StorageManager`'s `SpiBusLock` (coordinating `SPI3_HOST` access with the external ILI9341 panel) and refuse filesystem I/O while USB mass-storage owns the card.

Saves perform:
1. Validate path stays strictly under `/documents/` with FAT32-safe filename characters and `.md` extension.
2. Write full UTF-8 document bytes to a sibling `<target>.tmp` file in bounded 1 KiB chunks.
3. Read back `<target>.tmp` and verify exact byte length and byte-for-byte content match.
4. Rotate any existing `<target>` to `<target>.bak`, move `<target>.tmp` into `<target>`, roll back from `<target>.bak` if replacement fails, and remove `<target>.bak` on success.

> **Note:** Standard FAT32 on microSD does not guarantee power-loss atomic multi-entry directory renames. This staged write-and-verify workflow protects against full-disk/short-write corruption and never discards the in-memory document buffer on failure, but physical power-loss durability has not been tested on hardware.

## Build, Package, and Install

```bash
# Build firmware (direct upload is intentionally blocked by tools/pio_guard.py)
pio run -e app-markdown-editor

# Package for SD:/apps/markdown-editor/
python3 tools/package_app.py \
  --manifest apps/markdown-editor/manifest.json \
  --binary dist/app-markdown-editor/app-markdown-editor-firmware.bin \
  --out dist/sd/apps/markdown-editor

# Run host-side C++ and Python tests
python3 -m unittest discover -s tests -p "test_*.py" -v
```

Copy `dist/sd/apps/markdown-editor/` to `SD:/apps/markdown-editor/` on the microSD card (via USB tool or SD card reader), then open **APPS** in ADV Console to validate, flash to `ota_0`, and launch **Markdown Editor**.

## Known Limitations & Unverified Hardware Items

- **Physical hardware verification pending:** Real-device testing on the Cardputer ADV (TCA8418 `Ctrl+-`/`Ctrl+=` key chords, visual inspection of `2x`/`2.5x`/`3x` on both displays, concurrent SD save + ILI9341 redraws, `APPS` installation/launch, and cooperative return to ADV Console) has not yet been performed on physical hardware.
- Maximum document size is bounded at 32 KiB; larger files are rejected cleanly without truncation.
- Cooperative recovery (`AppLifecycle::commitCooperativeRecovery()`) does not protect against crashes occurring before `setup()` executes.
