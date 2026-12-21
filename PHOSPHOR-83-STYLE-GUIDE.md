# PHOSPHOR/83
## Embedded amber-phosphor UI specification · v1.0

**Targets:** M5Stack Cardputer ADV (240 × 135, ST7789V2) and external 2.8-inch TFT (assumed 320 × 240 landscape, commonly ILI9341; confirm actual module). Applicable to launcher, system utilities and applications. All dimensions are native pixels.

### 1. Visual intent

Reproduce an early-1980s amber monochrome computer terminal, informed by the supplied Apple II diagnostics, broadcast editing interface, amber CRT pixel graphics and Franklin Ace 1000 photograph. The red and green CRT references inform rendering and layout only, not palette. Use rectangular frames, bitmap lettering, inverse-video selections, technical line drawings and tabular alignment. Do not simulate a physical bezel, screen curvature or photographic perspective on either LCD. Avoid rounded cards, modern gradients, shadows, multicolour status indicators, emoji and scalable anti-aliased vector typography. Legibility wins over simulated analogue defects.

### 2. Palette (normative)

| Token | RGB888 | RGB565 | Application |
|---|---|---|---|
| PEAK | #FFCF66 | 0xFE6C | Cursor, active indicator, occasional emphasis |
| MAIN | #FFB000 | 0xFD80 | Primary text, focused fill |
| MID | #C77A19 | 0xC3C3 | Secondary text and borders |
| DIM | #79450C | 0x7A21 | Inactive decoration only |
| GRID | #382005 | 0x3900 | Nonessential grid, stipple, texture |
| OFF | #080604 | 0x0820 | Background |
| BLACK | #000000 | 0x0000 | Inverse-video text |

Use MAIN for critical labels and MID for secondary text where legible on hardware. DIM and GRID are not appropriate for essential text. Errors, warnings, success and disabled states use semantic labels, symbols and contrast, not hue. Colour words in this specification refer to the intended logical colour; perform RGB/BGR and byte-order conversion in the display adapter, not in individual applications.

```cpp
namespace Phosphor83 {
constexpr uint16_t PEAK  = 0xFE6C;
constexpr uint16_t MAIN  = 0xFD80;
constexpr uint16_t MID   = 0xC3C3;
constexpr uint16_t DIM   = 0x7A21;
constexpr uint16_t GRID  = 0x3900;
constexpr uint16_t OFF   = 0x0820;
constexpr uint16_t BLACK = 0x0000;
}
```

### 3. Native display profiles

| Metric | CARDPUTER | EXTERNAL |
|---|---:|---:|
| Width × height | 240 × 135 | 320 × 240 |
| Outer margin | 4 | 8 |
| Default glyph | 5 × 7 | 7 × 9 |
| Character advance × line height | 6 × 8 | 8 × 12 |
| Raw character grid (before chrome) | 40 × 16 | 40 × 20 |
| Header / footer height | 12 / 12 | 16 / 16 |
| Standard icon | 16 × 16 | 24 × 24 |
| Large icon | 24 × 24 | 32 × 32 |
| Borders | 1 | 1 |

Use integer positions and strokes, fixed-width bitmap fonts, transparent or explicitly filled glyph backgrounds and no subpixel rendering. Prefer the built-in 5×7 bitmap or a suitable licensed retro font, e.g. IBM BIOS/CGA or Apple II-inspired. The external 7×9 face is a design target: use a suitable available bitmap or the compact 5×7 face with 8×12 spacing until a validated face is available. Use upper case for short titles, mixed case for prose. Do not shrink glyphs to fit; abbreviate labels, wrap prose and ellipsise filenames only where their complete form is accessible. Preserve meaningful spaces in code and tables.

Coordinate convention: top-left origin; rectangles use half-open bounds. With the margin and header/footer above, body rectangles `(x,y,w,h)` are `(4,16,232,103)` and `(8,24,304,192)` respectively. Actual columns/rows depend on borders and internal padding; do not assume the raw grid is available to the content.

### 4. Layout and components

| Component | Rule |
|---|---|
| Header | App title left; short system state right. One line. |
| Footer | Persistent key hints left; relevant status right. Never overlap. |
| Window | One-pixel rectangle; active title bar MAIN filled with BLACK text; inactive outline MID. |
| Menu | Fixed rows, active row MAIN fill with BLACK text; use a prefix or border if needed. |
| Input | Single-pixel border or underline, block cursor; show placeholder as labelled hint. |
| Dialog | Square corners, one-line title, short message, explicit action buttons. Default destructive action is Cancel. |
| Buttons | `[ OK ]`, `[ CANCEL ]`, outlined or inverse-video when focused. |
| Checkbox/radio | `[X]` / `[ ]`, `(*)` / `( )`. |
| Progress | Segmented bars plus numeric value where known. Unknown progress: discrete activity marker. |
| Status | `[OK]`, `[!]`, `[ERR]`, `[--]` and explicit text. |
| Tables | Monospace aligned columns; thin rules only where meaningful. Horizontal scroll or detail view if necessary. |
| Icons | Hand-pixelled silhouette or line art, one or two amber intensities, square bounds. Text label always available. |
| Graphs | Thin amber lines, faint grid, explicit axis labels; use distinct marker shapes or line patterns for multiple series. |

CARDPUTER: one primary pane, list launcher, single focused item; show detail on Enter. EXTERNAL: split list/detail pane or 3-column icon grid where useful, same app ordering and key semantics. Use the external display for more information rather than ornamental enlargement. Preserve selected item, scroll anchor, typed input and application state when switching displays. If both displays are active, render independent layouts from the same application state; do not stretch or mirror a framebuffer by default.

Keyboard: Up/Down moves selection; Left/Right navigates applicable controls; Enter activates; Esc/Back returns or cancels; printable text types in focused inputs. Map these logical actions to actual ADV key combinations through an input adapter. Tab cycles focus if available; direct mnemonic shortcuts only when not typing. External touch (if present) invokes the same actions, with larger hit regions than visible borders. Focus is always visible; no hover-only functionality.

### 5. Phosphor rendering

Default: CLEAN mode — solid bitmap glyphs and no overlay. Optional CRT mode on external display only: a subtle static scanline or 1-bit stipple on decorative graphics; never obscure primary text or alter hit targets. No per-frame full-screen shader, geometric distortion, RGB separation, jitter, rolling noise, or forced flicker. On native 240×135, a one-pixel scanline can remove a large proportion of a 5×7 glyph: do not overlay text. For optional glow, use an offline/precomputed low-intensity one-pixel halo on large splash artwork only. No glow around body text. Dither images with a 4×4 ordered Bayer matrix and a small palette; reserve bright pixels for important outlines. Use a discrete block cursor (steady by default, optional 500 ms on/off); avoid flashing alerts. Allow user-adjustable backlight independently of theme; preserve high-contrast clean mode.

### 6. Firmware architecture and performance

Keep a shared theme, display profiles, font registry, drawing primitives and input adapter separate from app state. Apps call semantic drawing functions (window, label, list row, button, status, progress, icon) rather than embedding RGB constants or fixed hardware assumptions. Use M5GFX/LovyanGFX or the project's existing renderer, not an unnecessary parallel GUI framework. Check actual library signatures in the repository. Keep external display bus/pin setup outside the theme. The factory launcher and separately built SD apps can share the same versioned source/header or asset contract; a resident launcher alone does not automatically provide callable UI functions to independently flashed applications.

A full RGB565 framebuffer costs 64,800 bytes (240×135) or 153,600 bytes (320×240); both together cost 218,400 bytes before overhead. Double buffering doubles those values. Prefer row/region sprites or dirty rectangles; avoid two full double buffers without measuring heap and transfer bandwidth. Redraw selection, cursor, progress and status regions only when changed. If RGB565 full-screen transfers are used, budget for SPI traffic and bus contention. Do not impose a fixed FPS for static UI. Verify no visible tearing or flicker on actual hardware; keep input responsive during SD or Wi-Fi operations. Provide a fallback to the built-in display if the external one is unavailable.

### 7. Acceptance checklist

- [ ] Shared palette and font/profile definitions; no arbitrary app-local colours.
- [ ] Native layouts on 240×135 and confirmed external resolution; no clipping, overlap or fractional coordinates.
- [ ] Main information readable at physical size and under normal room lighting; DIM not used for essential content.
- [ ] Keyboard-first focus, consistent Back and Enter, accessible error text; all actions work without colour differentiation.
- [ ] Long filenames, text wrapping, empty/loading/error states and destructive confirmations tested.
- [ ] Display switch and missing external screen preserve usability and state.
- [ ] Clean mode is default; effects disabled without losing content; no distracting flicker.
- [ ] Heap, redraw latency and SPI/SD coexistence checked on hardware; no performance claims without measurement.
- [ ] New apps and launcher retain the same conventions.

### References

- User-supplied reference images: amber and red CRT terminal imagery; green technical windows; amber RPG interface; broadcast edit terminal; Apple IIe diagnostics.
- Henry Lowe, Franklin Ace 1000 monitor photo: https://henrylowe.net/wp-content/uploads/2024/12/tempimageccjqqy.jpg?w=768
- M5Stack Cardputer ADV specifications: https://docs.m5stack.com/en/core/Cardputer-Adv
- Example 2.8-inch ILI9341 module: https://www.lcdwiki.com/2.8inch_IPS_SPI_Module_ILI9341 (external module identity not confirmed).

### Reference image gallery

These user-supplied images are design references, not firmware assets. The green and red examples inform structure and rendering only. Source rights remain with their respective owners.

**Red CRT window — rectangular framing and pixel graphics.**

![Red CRT window — rectangular framing and pixel graphics.](docs/phosphor-83/references/red-crt-window.png)

**Green technical windows — dense technical data and overlapping panels.**

![Green technical windows — dense technical data and overlapping panels.](docs/phosphor-83/references/green-technical-windows.png)

**Amber dithered graphics — phosphor intensity and ordered texture.**

![Amber dithered graphics — phosphor intensity and ordered texture.](docs/phosphor-83/references/amber-dithered-graphics.png)

**Amber RPG interface — bitmap typography and information panels.**

![Amber RPG interface — bitmap typography and information panels.](docs/phosphor-83/references/amber-rpg-interface.png)

**Broadcast editing terminal — tabular alignment and amber colour temperature.**

![Broadcast editing terminal — tabular alignment and amber colour temperature.](docs/phosphor-83/references/broadcast-editing-terminal.png)

**Apple IIe diagnostics — inverse-video selection and restrained chrome.**

![Apple IIe diagnostics — inverse-video selection and restrained chrome.](docs/phosphor-83/references/apple-iie-diagnostics.png)

**Additional linked reference:** [Franklin Ace 1000 monitor photograph](https://henrylowe.net/wp-content/uploads/2024/12/tempimageccjqqy.jpg?w=768).
