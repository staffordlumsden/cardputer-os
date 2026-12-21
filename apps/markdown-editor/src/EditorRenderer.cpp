#include "EditorRenderer.h"

#include "MarkdownParser.h"
#include "PathSafety.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace cardputer_os {
namespace markdown_editor {

namespace {

struct PhosphorPalette {
    uint16_t peak;
    uint16_t main;
    uint16_t mid;
    uint16_t dim;
    uint16_t grid;
    uint16_t off;
    uint16_t black;
};

// Normative PHOSPHOR/83 internal ST7789V2 palette.
constexpr PhosphorPalette kInternalPalette = {
    0xFE6C,  // PEAK
    0xFD80,  // MAIN
    0xC3C3,  // MID
    0x7A21,  // DIM
    0x3900,  // GRID
    0x0820,  // OFF
    0x0000,  // BLACK
};

// Physically calibrated warm-amber external ILI9341 palette (matches ADV Console launcher).
constexpr PhosphorPalette kExternalPalette = {
    0xFC00,  // PEAK
    0xFB20,  // MAIN
    0xCA60,  // MID
    0x7980,  // DIM
    0x38C0,  // GRID
    0x0800,  // OFF
    0x0000,  // BLACK
};

// Shared static viewport scratch buffers keep the 8 KiB ESP32-S3 loopTask stack
// safe when rendering source or formatted Markdown preview.
VisualRow sVisRows[16];
PreviewLine sPreviewLines[16];

void drawTruncated1x(LovyanGFX& d,
                     int x,
                     int y,
                     const char* text,
                     int maxWidthPx,
                     uint16_t fg,
                     uint16_t bg) {
    if (!text || maxWidthPx < 6) return;
    const size_t maxChars = static_cast<size_t>(maxWidthPx / 6);
    char buf[64];
    const size_t len = std::strlen(text);
    const size_t cap = std::min(maxChars, sizeof(buf) - 1);
    if (len <= cap) {
        std::memcpy(buf, text, len);
        buf[len] = '\0';
    } else if (cap >= 2) {
        std::memcpy(buf, text, cap - 2);
        buf[cap - 2] = '.';
        buf[cap - 1] = '.';
        buf[cap] = '\0';
    } else {
        buf[0] = '\0';
    }
    d.setFont(&fonts::Font0);
    d.setTextWrap(false);
    d.setTextSize(1.0f);
    d.setTextColor(fg, bg);
    d.setCursor(x, y);
    d.print(buf);
}

// Minimum readable internal-display text size matching ADV Console's scrollable
// launcher (2.5x bitmap scale = 15x20 px per character).
void drawTruncated25x(LovyanGFX& d,
                      int x,
                      int y,
                      const char* text,
                      int maxWidthPx,
                      uint16_t fg,
                      uint16_t bg) {
    if (!text || maxWidthPx < 15) return;
    constexpr int kCharW = 15;
    const size_t maxChars = static_cast<size_t>(maxWidthPx / kCharW);
    char buf[32];
    const size_t len = std::strlen(text);
    const size_t cap = std::min(maxChars, sizeof(buf) - 1);
    if (len <= cap) {
        std::memcpy(buf, text, len);
        buf[len] = '\0';
    } else if (cap >= 2) {
        std::memcpy(buf, text, cap - 1);
        buf[cap - 1] = '~';
        buf[cap] = '\0';
    } else {
        buf[0] = '\0';
    }
    d.setFont(&fonts::Font0);
    d.setTextWrap(false);
    d.setTextSize(2.5f);
    d.setTextColor(fg, bg);
    d.setCursor(x, y);
    d.print(buf);
}

void drawScaledChar(LovyanGFX& d,
                    int x,
                    int y,
                    char c,
                    const FontMetrics& fm,
                    uint16_t fg,
                    uint16_t bg,
                    bool bold,
                    bool italic,
                    bool underline) {
    char s[2] = {c, '\0'};
    d.setFont(&fonts::Font0);
    d.setTextWrap(false);
    d.setTextSize(fm.scale);
    d.setTextColor(fg, bg);
    d.setCursor(x, y);
    d.print(s);

    if (bold && c != ' ') {
        d.setTextColor(fg);  // Transparent background for bitmap embolden.
        d.setCursor(x + 1, y);
        d.print(s);
        if (fm.scale >= 2.5f) {
            d.setCursor(x + 2, y);
            d.print(s);
        }
    }
    if (underline && c != ' ') {
        d.drawFastHLine(x, y + fm.charH - 2, fm.charW - 1, fg);
    } else if (italic && c != ' ') {
        // Subtle dotted amber baseline marks italic without distorting bitmap glyphs.
        for (int px = 0; px < fm.charW - 2; px += 3) {
            d.drawPixel(x + px, y + fm.charH - 2, fg);
        }
    }
}

void drawScrollbar(LovyanGFX& d,
                   int x,
                   int y,
                   int h,
                   size_t scroll,
                   size_t visible,
                   size_t total,
                   const PhosphorPalette& pal) {
    if (h < 8) return;
    d.fillRect(x, y, 3, h, pal.off);
    d.drawFastVLine(x + 1, y, h, pal.grid);
    if (total <= visible || total == 0) {
        d.fillRect(x, y, 3, h, pal.dim);
        return;
    }
    int thumbH = static_cast<int>((static_cast<uint32_t>(visible) * h) / total);
    thumbH = std::max(8, std::min(h, thumbH));
    const size_t maxScroll = total - visible;
    const size_t clampedScroll = std::min(scroll, maxScroll);
    const int thumbY = y + static_cast<int>(
                               (static_cast<uint32_t>(clampedScroll) * (h - thumbH)) /
                               std::max<size_t>(1, maxScroll));
    d.fillRect(x, thumbY, 3, thumbH, pal.mid);
}

void drawSourceViewport(LovyanGFX& d,
                        const EditorSession& s,
                        int x0,
                        int y0,
                        int w,
                        int h,
                        bool isExternal,
                        size_t scrollRow,
                        bool showCursor,
                        const PhosphorPalette& pal) {
    d.fillRect(x0, y0, w, h, pal.off);

    const FontScale effectiveScale = isExternal ? s.fontScale : internalMinFontScale(s.fontScale);
    const FontMetrics fm = getFontMetrics(effectiveScale);
    const ViewportGeometry vg = computeViewportGeometry(isExternal, effectiveScale);
    const size_t cols = vg.cols;
    const size_t rows = vg.rows;

    const size_t maxCap = std::min<size_t>(rows, 16);
    const size_t collected = s.doc.collectVisibleRows(scrollRow, maxCap, cols, sVisRows);
    const CursorVisualPos cpos = s.doc.computeCursorVisual(cols);
    const char* raw = s.doc.data();

    for (size_t r = 0; r < collected; ++r) {
        const VisualRow& vr = sVisRows[r];
        const int py = y0 + static_cast<int>(r * fm.lineH);
        const size_t rowLen = vr.endOffset - vr.startOffset;
        const bool cursorOnRow = showCursor && (scrollRow + r == cpos.visualRow);

        for (size_t c = 0; c < rowLen && c < cols; ++c) {
            char ch = raw[vr.startOffset + c];
            if (ch == '\t') ch = ' ';
            const bool isCursorCell = cursorOnRow && (c == cpos.visualCol);
            const uint16_t fg = isCursorCell ? pal.black : pal.main;
            const uint16_t bg = isCursorCell ? pal.peak : pal.off;
            drawScaledChar(d, x0 + static_cast<int>(c * fm.charW), py, ch, fm,
                           fg, bg, false, false, false);
        }

        // Draw block cursor at end-of-row / empty-line position.
        if (cursorOnRow && cpos.visualCol >= rowLen && cpos.visualCol < cols) {
            const int cx = x0 + static_cast<int>(cpos.visualCol * fm.charW);
            d.fillRect(cx, py, fm.charW - 1, fm.charH - 1, pal.peak);
        }
    }

    drawScrollbar(d, x0 + w - 3, y0, h, scrollRow, rows, cpos.totalVisualRows, pal);
}

void drawPreviewViewport(LovyanGFX& d,
                         const EditorSession& s,
                         int x0,
                         int y0,
                         int w,
                         int h,
                         bool isExternal,
                         const PhosphorPalette& pal) {
    d.fillRect(x0, y0, w, h, pal.off);

    const uint16_t textAreaW = static_cast<uint16_t>(std::max(16, w - 5));
    const FontScale effectiveScale = isExternal ? s.fontScale : internalMinFontScale(s.fontScale);
    const PreviewLayoutSummary sum = MarkdownLayout::collectVisibleLines(
        s.doc.data(), s.doc.length(), textAreaW, effectiveScale,
        s.previewScrollLine, 16, sPreviewLines, s.doc.cursorLogicalLine());

    int py = y0;
    size_t drawnRows = 0;

    for (size_t i = 0; i < sum.visibleCount; ++i) {
        const PreviewLine& ln = sPreviewLines[i];
        if (py >= y0 + h) break;
        const FontScale lineScale = isExternal ? ln.textScale : internalMinFontScale(ln.textScale);
        const FontMetrics fm = getFontMetrics(lineScale);
        if (py + fm.charH > y0 + h + 4 && drawnRows > 0) break;

        if (ln.kind == PreviewLineKind::Blank) {
            py += ln.heightPx;
            ++drawnRows;
            continue;
        }

        if (ln.kind == PreviewLineKind::HorizontalRule) {
            const int ry = py + ln.heightPx / 2;
            d.drawFastHLine(x0, ry, textAreaW, pal.mid);
            d.drawFastHLine(x0, ry + 1, textAreaW, pal.dim);
            py += ln.heightPx;
            ++drawnRows;
            continue;
        }

        if (ln.kind == PreviewLineKind::CodeFenceHeader) {
            const int hdrH = isExternal ? 12 : 22;
            d.fillRect(x0, py, textAreaW, hdrH, pal.grid);
            d.drawFastVLine(x0, py, hdrH, pal.mid);
            char tag[24];
            std::snprintf(tag, sizeof(tag), "[%s]", ln.marker[0] ? ln.marker : "CODE");
            if (isExternal) {
                drawTruncated1x(d, x0 + 5, py + 2, tag, textAreaW - 8, pal.peak, pal.grid);
                py += ln.heightPx;
            } else {
                drawTruncated25x(d, x0 + 4, py + 1, tag, textAreaW - 8, pal.peak, pal.grid);
                py += hdrH + 2;
            }
            ++drawnRows;
            continue;
        }

        if (ln.kind == PreviewLineKind::Heading1) {
            d.fillRect(x0, py, textAreaW, ln.heightPx - 2, pal.grid);
            d.fillRect(x0, py, 3, ln.heightPx - 2, pal.peak);
        } else if (ln.kind == PreviewLineKind::Heading2) {
            d.fillRect(x0, py + 1, 3, fm.charH - 2, pal.peak);
        } else if (ln.kind == PreviewLineKind::Heading3) {
            d.fillRect(x0, py + 2, 2, fm.charH - 4, pal.mid);
        } else if (ln.kind == PreviewLineKind::CodeBlockLine) {
            d.fillRect(x0, py, textAreaW, ln.heightPx, pal.grid);
            d.drawFastVLine(x0, py, ln.heightPx, pal.mid);
            d.drawFastVLine(x0 + 1, py, ln.heightPx, pal.mid);
        } else if (ln.kind == PreviewLineKind::Blockquote) {
            d.fillRect(x0 + 4, py, textAreaW - 4, ln.heightPx, pal.grid);
            d.fillRect(x0 + 2, py, 3, ln.heightPx, pal.peak);
        }

        // Draw list bullets, ordered numbers, or checkboxes on first line of block.
        if (ln.isFirstLineOfBlock) {
            if (ln.kind == PreviewLineKind::UnorderedList) {
                const int bx = x0 + std::max(0, static_cast<int>(ln.indentPx) - 10);
                const int by = py + fm.charH / 2 - 2;
                d.fillRect(bx, by, 4, 4, pal.peak);
            } else if (ln.kind == PreviewLineKind::TaskUnchecked ||
                       ln.kind == PreviewLineKind::TaskChecked) {
                const int boxSz = std::min<int>(12, fm.charH - 4);
                const int bx = x0 + std::max(0, static_cast<int>(ln.indentPx) - boxSz - 5);
                const int by = py + (fm.charH - boxSz) / 2;
                const bool checked = (ln.kind == PreviewLineKind::TaskChecked);
                d.drawRect(bx, by, boxSz, boxSz, checked ? pal.peak : pal.mid);
                if (checked) {
                    d.fillRect(bx + 2, by + 2, boxSz - 4, boxSz - 4, pal.peak);
                }
            } else if (ln.kind == PreviewLineKind::OrderedList && ln.marker[0] != '\0') {
                const size_t mLen = std::strlen(ln.marker);
                const int mx = x0 + std::max(0, static_cast<int>(ln.indentPx) -
                                                    static_cast<int>((mLen + 1) * fm.charW));
                for (size_t k = 0; k < mLen; ++k) {
                    drawScaledChar(d, mx + static_cast<int>(k * fm.charW), py,
                                   ln.marker[k], fm, pal.peak, pal.off, true, false, false);
                }
            }
        }

        // Draw inline spans.
        const int baseX = x0 + ln.indentPx;
        int cx = baseX;
        const uint16_t lineBg =
            (ln.kind == PreviewLineKind::CodeBlockLine ||
             ln.kind == PreviewLineKind::Heading1 ||
             ln.kind == PreviewLineKind::Blockquote)
                ? pal.grid
                : pal.off;

        for (uint8_t spIdx = 0; spIdx < ln.spanCount; ++spIdx) {
            const PreviewSpan& sp = ln.spans[spIdx];
            const bool isBold = (sp.style & kStyleBold) != 0;
            const bool isItalic = (sp.style & kStyleItalic) != 0;
            const bool isCode = (sp.style & kStyleCode) != 0;
            const bool isLinkText = (sp.style & kStyleLinkText) != 0;
            const bool isLinkUrl = (sp.style & kStyleLinkUrl) != 0;

            uint16_t fg = pal.main;
            uint16_t bg = lineBg;
            if (ln.kind == PreviewLineKind::Heading1 ||
                ln.kind == PreviewLineKind::Heading2 ||
                ln.kind == PreviewLineKind::Heading3) {
                fg = pal.peak;
            } else if (ln.kind == PreviewLineKind::Blockquote) {
                fg = isBold ? pal.peak : pal.main;
            } else if (isCode && ln.kind != PreviewLineKind::CodeBlockLine) {
                fg = pal.black;
                bg = pal.main;  // Inverse-video inline code pill.
            } else if (isLinkText) {
                fg = pal.peak;
            } else if (isLinkUrl) {
                fg = pal.mid;
            } else if (isBold || isItalic) {
                fg = pal.peak;
            }

            for (uint16_t k = 0; k < sp.len; ++k) {
                if (cx + fm.charW > x0 + textAreaW) break;
                const char ch = ln.text[sp.start + k];
                drawScaledChar(d, cx, py, ch, fm, fg, bg, isBold, isItalic, isLinkText);
                cx += fm.charW;
            }
        }

        // Heading underlines on final line of H1 / H2 / H3.
        if (ln.kind == PreviewLineKind::Heading1 && ln.heightPx > fm.lineH) {
            d.drawFastHLine(x0, py + fm.charH + 2, textAreaW, pal.peak);
            d.drawFastHLine(x0, py + fm.charH + 3, textAreaW, pal.peak);
            d.drawFastHLine(x0, py + fm.charH + 5, textAreaW, pal.mid);
        } else if (ln.kind == PreviewLineKind::Heading2 && ln.heightPx > fm.lineH) {
            d.drawFastHLine(x0, py + fm.charH + 2, textAreaW, pal.mid);
            d.drawFastHLine(x0, py + fm.charH + 3, textAreaW, pal.dim);
        } else if (ln.kind == PreviewLineKind::Heading3 && ln.heightPx > fm.lineH) {
            d.drawFastHLine(x0, py + fm.charH + 1, textAreaW, pal.dim);
        }

        py += ln.heightPx;
        ++drawnRows;
    }

    if (sum.totalLines == 0 || (s.doc.length() == 0)) {
        if (isExternal) {
            drawTruncated1x(d, x0 + 6, y0 + 10, "[EMPTY DOCUMENT]", textAreaW - 12,
                            pal.mid, pal.off);
        } else {
            drawTruncated25x(d, x0 + 4, y0 + 10, "[EMPTY DOC]", textAreaW - 8,
                             pal.mid, pal.off);
        }
    }

    drawScrollbar(d, x0 + w - 3, y0, h, s.previewScrollLine,
                  std::max<size_t>(1, drawnRows), sum.totalLines, pal);
}

void drawMenuOverlay(LovyanGFX& d,
                     const EditorSession& s,
                     int w,
                     int h,
                     const PhosphorPalette& pal) {
    const int marginX = w >= 300 ? 22 : 6;
    const int marginY = h >= 200 ? 22 : 8;
    const int boxW = w - marginX * 2;
    const int boxH = h - marginY * 2;

    d.fillRect(marginX, marginY, boxW, boxH, pal.off);
    d.drawRect(marginX, marginY, boxW, boxH, pal.peak);
    d.fillRect(marginX + 1, marginY + 1, boxW - 2, 13, pal.main);
    drawTruncated1x(d, marginX + 5, marginY + 4, "COMMAND MENU", boxW - 10, pal.black, pal.main);

    char modeLabel[32];
    char fontLabel[32];
    char crtLabel[32];
    std::snprintf(modeLabel, sizeof(modeLabel), "VIEW MODE: %s", viewModeLabel(s.viewMode));
    std::snprintf(fontLabel, sizeof(fontLabel), "FONT SIZE: %s", fontScaleLongLabel(s.fontScale));
    std::snprintf(crtLabel, sizeof(crtLabel), "EXT CRT: %s", s.crtScanlines ? "SCANLINES" : "CLEAN");

    const char* items[static_cast<size_t>(MenuItemId::Count)] = {
        "NEW DOCUMENT      ^N",
        "OPEN DOCUMENT     ^O",
        "SAVE              ^S",
        "SAVE AS...      ^S+S",
        modeLabel,
        fontLabel,
        crtLabel,
        "SHORTCUTS HELP",
        s.btConnected ? "BT KEYBOARD [ON]  ^B" : "BT KEYBOARD       ^B",
        s.wifiCastRunning ? "WIFI CAST [ON]    ^W" : "WIFI CAST         ^W",
        "RETURN TO ADV CONSOLE",
    };

    const size_t total = static_cast<size_t>(MenuItemId::Count);
    const int rowH = h >= 200 ? 16 : 11;
    const int listY = marginY + 17;
    const int maxRows = std::max(1, (boxH - 30) / rowH);
    size_t scroll = 0;
    if (s.menuCursor >= static_cast<size_t>(maxRows)) {
        scroll = s.menuCursor - static_cast<size_t>(maxRows) + 1;
    }

    for (int i = 0; i < maxRows && scroll + static_cast<size_t>(i) < total; ++i) {
        const size_t idx = scroll + static_cast<size_t>(i);
        const bool sel = (idx == s.menuCursor);
        const int ry = listY + i * rowH;
        const uint16_t bg = sel ? pal.main : pal.off;
        const uint16_t fg = sel ? pal.black : pal.main;
        d.fillRect(marginX + 3, ry, boxW - 6, rowH - 1, bg);
        drawTruncated1x(d, marginX + 7, ry + (rowH - 8) / 2, items[idx], boxW - 14, fg, bg);
    }

    d.drawFastHLine(marginX + 1, marginY + boxH - 13, boxW - 2, pal.mid);
    drawTruncated1x(d, marginX + 5, marginY + boxH - 10,
                    ";/.:MOVE  ENTER:OK  ESC:BACK", boxW - 10, pal.mid, pal.off);
}

void drawFileBrowserOverlay(LovyanGFX& d,
                            const EditorSession& s,
                            int w,
                            int h,
                            const PhosphorPalette& pal) {
    const int m = w >= 300 ? 10 : 3;
    const int boxW = w - m * 2;
    const int boxH = h - m * 2;

    d.fillRect(m, m, boxW, boxH, pal.off);
    d.drawRect(m, m, boxW, boxH, pal.peak);
    d.fillRect(m + 1, m + 1, boxW - 2, 13, pal.main);

    char title[80];
    std::snprintf(title, sizeof(title), "OPEN %s", s.browserDir);
    drawTruncated1x(d, m + 5, m + 4, title, boxW - 10, pal.black, pal.main);

    const int listY = m + 17;
    const int rowH = h >= 200 ? 15 : 11;
    const int maxRows = std::max(1, (boxH - 31) / rowH);

    if (s.browserError != FsError::Ok) {
        char errLine[80];
        std::snprintf(errLine, sizeof(errLine), "[!] %s", fsErrorMessage(s.browserError));
        drawTruncated1x(d, m + 8, listY + 12, errLine, boxW - 16, pal.peak, pal.off);
        drawTruncated1x(d, m + 8, listY + 28, "PRESS R TO RETRY SD", boxW - 16, pal.mid, pal.off);
    } else if (s.browserCount == 0) {
        drawTruncated1x(d, m + 8, listY + 12, "[--] NO FILES IN /documents", boxW - 16,
                        pal.mid, pal.off);
        drawTruncated1x(d, m + 8, listY + 28, "USE ^S TO SAVE A .MD FILE", boxW - 16,
                        pal.mid, pal.off);
    } else {
        size_t scroll = 0;
        if (s.browserCursor >= static_cast<size_t>(maxRows)) {
            scroll = s.browserCursor - static_cast<size_t>(maxRows) + 1;
        }
        for (int i = 0; i < maxRows && scroll + static_cast<size_t>(i) < s.browserCount; ++i) {
            const size_t idx = scroll + static_cast<size_t>(i);
            const BrowserEntry& e = s.browserEntries[idx];
            const bool sel = (idx == s.browserCursor);
            const int ry = listY + i * rowH;
            const uint16_t bg = sel ? pal.main : pal.off;
            const uint16_t fg = sel ? pal.black : (e.isDir ? pal.peak : pal.main);
            d.fillRect(m + 3, ry, boxW - 6, rowH - 1, bg);

            char label[80];
            if (e.isDir) {
                std::snprintf(label, sizeof(label), "[DIR] %s", e.name);
            } else {
                std::snprintf(label, sizeof(label), " %s", e.name);
            }
            const int sizeColW = w >= 300 ? 48 : 34;
            drawTruncated1x(d, m + 6, ry + (rowH - 8) / 2, label,
                            boxW - 14 - sizeColW, fg, bg);

            if (!e.isDir) {
                char sz[16];
                if (e.sizeBytes < 1024) {
                    std::snprintf(sz, sizeof(sz), "%uB", static_cast<unsigned>(e.sizeBytes));
                } else {
                    std::snprintf(sz, sizeof(sz), "%uK",
                                  static_cast<unsigned>((e.sizeBytes + 512) / 1024));
                }
                drawTruncated1x(d, m + boxW - sizeColW - 4, ry + (rowH - 8) / 2,
                                sz, sizeColW, sel ? pal.black : pal.mid, bg);
            }
        }
    }

    d.drawFastHLine(m + 1, m + boxH - 13, boxW - 2, pal.mid);
    drawTruncated1x(d, m + 5, m + boxH - 10,
                    "ENTER:OPEN  DEL:UP  R:RETRY  ESC:BACK", boxW - 10, pal.mid, pal.off);
}

void drawFilenameOverlay(LovyanGFX& d,
                         const EditorSession& s,
                         int w,
                         int h,
                         const PhosphorPalette& pal) {
    const int boxW = w >= 300 ? 276 : 224;
    const int boxH = h >= 200 ? 112 : 96;
    const int x = (w - boxW) / 2;
    const int y = (h - boxH) / 2;

    d.fillRect(x, y, boxW, boxH, pal.off);
    d.drawRect(x, y, boxW, boxH, pal.peak);
    d.fillRect(x + 1, y + 1, boxW - 2, 13, pal.main);
    drawTruncated1x(d, x + 6, y + 4,
                    s.filenameIsSaveAs ? "SAVE DOCUMENT AS" : "SAVE DOCUMENT",
                    boxW - 12, pal.black, pal.main);

    char dirLine[96];
    std::snprintf(dirLine, sizeof(dirLine), "DIR: %s", s.currentDir);
    drawTruncated1x(d, x + 8, y + 20, dirLine, boxW - 16, pal.mid, pal.off);

    // Input box with block cursor.
    const int inX = x + 8;
    const int inY = y + 34;
    const int inW = boxW - 16;
    const int inH = 22;
    d.drawRect(inX, inY, inW, inH, pal.peak);
    d.fillRect(inX + 1, inY + 1, inW - 2, inH - 2, pal.off);

    const size_t maxVis = static_cast<size_t>(std::max(1, (inW - 14) / 6));
    const char* disp = s.filenameInput;
    if (s.filenameLen > maxVis) {
        disp = s.filenameInput + (s.filenameLen - maxVis);
    }
    drawTruncated1x(d, inX + 4, inY + 7, disp, inW - 14, pal.peak, pal.off);
    const int curX = inX + 4 + static_cast<int>(std::strlen(disp) * 6);
    if (curX + 6 < inX + inW - 2) {
        d.fillRect(curX, inY + 6, 6, 10, pal.peak);
    }

    drawTruncated1x(d, x + 8, y + 62, "UTF-8 .MD ADDED AUTOMATICALLY",
                    boxW - 16, pal.mid, pal.off);

    d.drawFastHLine(x + 1, y + boxH - 16, boxW - 2, pal.mid);
    drawTruncated1x(d, x + 8, y + boxH - 12,
                    "ENTER:[ SAVE ]   ESC:[ CANCEL ]", boxW - 16, pal.main, pal.off);
}

void drawConfirmOverlay(LovyanGFX& d,
                        const EditorSession& s,
                        int w,
                        int h,
                        const PhosphorPalette& pal) {
    const int boxW = w >= 300 ? 268 : 224;
    const int boxH = h >= 200 ? 104 : 92;
    const int x = (w - boxW) / 2;
    const int y = (h - boxH) / 2;

    const bool isOverwrite = (s.overlay == UiOverlay::ConfirmOverwrite);
    d.fillRect(x, y, boxW, boxH, pal.off);
    d.drawRect(x, y, boxW, boxH, pal.peak);
    d.fillRect(x + 1, y + 1, boxW - 2, 13, pal.main);
    drawTruncated1x(d, x + 6, y + 4,
                    isOverwrite ? "OVERWRITE EXISTING FILE?" : "UNSAVED CHANGES",
                    boxW - 12, pal.black, pal.main);

    if (isOverwrite) {
        char base[kMaxFilenameLen + 1];
        extractBasename(s.pendingSavePath, base, sizeof(base));
        drawTruncated1x(d, x + 8, y + 24, base, boxW - 16, pal.peak, pal.off);
        drawTruncated1x(d, x + 8, y + 38, "REPLACE FILE ON SD CARD?", boxW - 16,
                        pal.main, pal.off);
    } else {
        drawTruncated1x(d, x + 8, y + 24, "DOCUMENT HAS UNSAVED EDITS.", boxW - 16,
                        pal.peak, pal.off);
        drawTruncated1x(d, x + 8, y + 38, "DISCARD CHANGES AND CONTINUE?", boxW - 16,
                        pal.main, pal.off);
    }

    // Two explicit buttons; default is CANCEL.
    const int btnY = y + boxH - 28;
    const int btnW = (boxW - 28) / 2;
    const int cancelX = x + 10;
    const int okX = x + 18 + btnW;

    const bool cancelFocused = !s.confirmYesFocused;
    d.fillRect(cancelX, btnY, btnW, 18, cancelFocused ? pal.main : pal.off);
    d.drawRect(cancelX, btnY, btnW, 18, cancelFocused ? pal.peak : pal.mid);
    drawTruncated1x(d, cancelX + 10, btnY + 5, "[ CANCEL ]", btnW - 12,
                    cancelFocused ? pal.black : pal.main,
                    cancelFocused ? pal.main : pal.off);

    const bool yesFocused = s.confirmYesFocused;
    d.fillRect(okX, btnY, btnW, 18, yesFocused ? pal.main : pal.off);
    d.drawRect(okX, btnY, btnW, 18, yesFocused ? pal.peak : pal.mid);
    drawTruncated1x(d, okX + 6, btnY + 5,
                    isOverwrite ? "[ OVERWRITE ]" : "[ DISCARD ]", btnW - 8,
                    yesFocused ? pal.black : pal.main,
                    yesFocused ? pal.main : pal.off);
}

void drawHelpOverlay(LovyanGFX& d, int w, int h, const PhosphorPalette& pal) {
    const int m = w >= 300 ? 12 : 4;
    const int boxW = w - m * 2;
    const int boxH = h - m * 2;
    d.fillRect(m, m, boxW, boxH, pal.off);
    d.drawRect(m, m, boxW, boxH, pal.peak);
    d.fillRect(m + 1, m + 1, boxW - 2, 13, pal.main);
    drawTruncated1x(d, m + 5, m + 4, "CARDPUTER ADV SHORTCUTS", boxW - 10,
                    pal.black, pal.main);

    static const char* kLines[] = {
        "CTRL+N   NEW DOCUMENT",
        "CTRL+O   OPEN FROM SD",
        "CTRL+S   SAVE  (+SHIFT SAVE AS)",
        "CTRL+P   SOURCE / PREVIEW",
        "CTRL+D   TOGGLE DUAL MODE",
        "CTRL+-   SMALLER FONT (2x..3x)",
        "CTRL+=   LARGER FONT  (2x..3x)",
        "FN+ENTER / ESC / ^M   MENU",
        "FN+; . , /   ARROW KEYS",
        "TAB      SWITCH DISPLAY FOCUS",
    };
    const int rowH = h >= 200 ? 16 : 10;
    const int maxRows = std::max(1, (boxH - 30) / rowH);
    for (int i = 0; i < maxRows && i < 10; ++i) {
        drawTruncated1x(d, m + 7, m + 18 + i * rowH, kLines[i], boxW - 14,
                        i < 7 ? pal.main : pal.mid, pal.off);
    }
    d.drawFastHLine(m + 1, m + boxH - 13, boxW - 2, pal.mid);
    drawTruncated1x(d, m + 5, m + boxH - 10, "ENTER / ESC: CLOSE", boxW - 10,
                    pal.mid, pal.off);
}

void drawActiveOverlay(LovyanGFX& d,
                       const EditorSession& s,
                       int w,
                       int h,
                       const PhosphorPalette& pal) {
    switch (s.overlay) {
        case UiOverlay::Menu:
            drawMenuOverlay(d, s, w, h, pal);
            break;
        case UiOverlay::FileBrowser:
            drawFileBrowserOverlay(d, s, w, h, pal);
            break;
        case UiOverlay::FilenameInput:
            drawFilenameOverlay(d, s, w, h, pal);
            break;
        case UiOverlay::ConfirmDiscard:
        case UiOverlay::ConfirmOverwrite:
            drawConfirmOverlay(d, s, w, h, pal);
            break;
        case UiOverlay::HelpShortcuts:
            drawHelpOverlay(d, w, h, pal);
            break;
        case UiOverlay::None:
            break;
    }
}

void applyOptionalExternalChromeScanlines(LovyanGFX& d,
                                          int w,
                                          int h,
                                          const PhosphorPalette& pal) {
    // Subtle static CRT scanlines strictly on decorative header/footer divider
    // chrome only — never over body text or cursor cells so legibility is preserved.
    for (int y = 2; y < 15; y += 3) {
        d.drawPixel(2, y, pal.dim);
        d.drawPixel(w - 3, y, pal.dim);
    }
    for (int x = 4; x < w - 4; x += 6) {
        d.drawPixel(x, 16, pal.grid);
        d.drawPixel(x, h - 17, pal.grid);
    }
}

void drawInternalOverlay25x(LovyanGFX& d,
                            const EditorSession& s,
                            int w,
                            int h,
                            const PhosphorPalette& pal) {
    d.fillScreen(pal.off);
    d.drawRect(0, 0, w, h, pal.peak);
    d.fillRect(1, 1, w - 2, 23, pal.main);

    if (s.overlay == UiOverlay::Menu) {
        drawTruncated25x(d, 6, 3, "MENU", w - 12, pal.black, pal.main);
        char modeLabel[20];
        char fontLabel[20];
        char crtLabel[20];
        std::snprintf(modeLabel, sizeof(modeLabel), "MODE:%s", viewModeShortLabel(s.viewMode));
        std::snprintf(fontLabel, sizeof(fontLabel), "FONT:%s", fontScaleLabel(s.fontScale));
        std::snprintf(crtLabel, sizeof(crtLabel), "CRT:%s", s.crtScanlines ? "ON" : "OFF");

        const char* items[static_cast<size_t>(MenuItemId::Count)] = {
            "NEW (^N)",
            "OPEN (^O)",
            "SAVE (^S)",
            "SAVE AS",
            modeLabel,
            fontLabel,
            crtLabel,
            "KEYS HELP",
            s.btConnected ? "BT [ON]" : "BT PAIR",
            s.wifiCastRunning ? "CAST [ON]" : "WIFI CAST",
            "CONSOLE",
        };
        const size_t total = static_cast<size_t>(MenuItemId::Count);
        constexpr int kRowH = 26;
        constexpr int kMaxRows = 4;
        size_t scroll = 0;
        if (s.menuCursor >= kMaxRows) scroll = s.menuCursor - kMaxRows + 1;
        for (int i = 0; i < kMaxRows && scroll + static_cast<size_t>(i) < total; ++i) {
            const size_t idx = scroll + static_cast<size_t>(i);
            const bool sel = (idx == s.menuCursor);
            const int ry = 27 + i * kRowH;
            const uint16_t bg = sel ? pal.main : pal.off;
            const uint16_t fg = sel ? pal.black : pal.main;
            d.fillRect(3, ry, w - 6, kRowH - 2, bg);
            drawTruncated25x(d, 8, ry + 2, items[idx], w - 16, fg, bg);
        }
    } else if (s.overlay == UiOverlay::FileBrowser) {
        drawTruncated25x(d, 6, 3, "OPEN SD", w - 12, pal.black, pal.main);
        if (s.browserError != FsError::Ok) {
            drawTruncated25x(d, 6, 34, fsErrorMessage(s.browserError), w - 12, pal.peak, pal.off);
            drawTruncated25x(d, 6, 66, "R:RETRY ESC", w - 12, pal.mid, pal.off);
        } else if (s.browserCount == 0) {
            drawTruncated25x(d, 6, 34, "NO FILES", w - 12, pal.mid, pal.off);
            drawTruncated25x(d, 6, 66, "^S TO SAVE", w - 12, pal.mid, pal.off);
        } else {
            constexpr int kRowH = 26;
            constexpr int kMaxRows = 4;
            size_t scroll = 0;
            if (s.browserCursor >= kMaxRows) scroll = s.browserCursor - kMaxRows + 1;
            for (int i = 0; i < kMaxRows && scroll + static_cast<size_t>(i) < s.browserCount; ++i) {
                const size_t idx = scroll + static_cast<size_t>(i);
                const BrowserEntry& e = s.browserEntries[idx];
                const bool sel = (idx == s.browserCursor);
                const int ry = 27 + i * kRowH;
                const uint16_t bg = sel ? pal.main : pal.off;
                const uint16_t fg = sel ? pal.black : (e.isDir ? pal.peak : pal.main);
                d.fillRect(3, ry, w - 6, kRowH - 2, bg);
                char label[32];
                if (e.isDir) std::snprintf(label, sizeof(label), "/%s", e.name);
                else std::snprintf(label, sizeof(label), "%s", e.name);
                drawTruncated25x(d, 8, ry + 2, label, w - 16, fg, bg);
            }
        }
    } else if (s.overlay == UiOverlay::FilenameInput) {
        drawTruncated25x(d, 6, 3, s.filenameIsSaveAs ? "SAVE AS" : "SAVE FILE",
                         w - 12, pal.black, pal.main);
        d.drawRect(6, 36, w - 12, 30, pal.peak);
        const size_t maxVis = static_cast<size_t>(std::max(1, (w - 30) / 15));
        const char* disp = s.filenameInput;
        if (s.filenameLen > maxVis) disp = s.filenameInput + (s.filenameLen - maxVis);
        drawTruncated25x(d, 10, 41, disp, w - 24, pal.peak, pal.off);
        drawTruncated25x(d, 8, 76, "ENT:SAVE", w - 16, pal.main, pal.off);
        drawTruncated25x(d, 8, 104, "ESC:CANCEL", w - 16, pal.mid, pal.off);
    } else if (s.overlay == UiOverlay::ConfirmDiscard ||
               s.overlay == UiOverlay::ConfirmOverwrite) {
        const bool isOverwrite = (s.overlay == UiOverlay::ConfirmOverwrite);
        drawTruncated25x(d, 6, 3, isOverwrite ? "OVERWRITE?" : "DISCARD?",
                         w - 12, pal.black, pal.main);
        drawTruncated25x(d, 8, 36, isOverwrite ? "REPLACE FILE?" : "UNSAVED EDITS",
                         w - 16, pal.peak, pal.off);
        const bool cancelFocused = !s.confirmYesFocused;
        d.fillRect(8, 76, 104, 34, cancelFocused ? pal.main : pal.off);
        d.drawRect(8, 76, 104, 34, cancelFocused ? pal.peak : pal.mid);
        drawTruncated25x(d, 16, 83, "CANCEL", 92,
                         cancelFocused ? pal.black : pal.main,
                         cancelFocused ? pal.main : pal.off);
        const bool yesFocused = s.confirmYesFocused;
        d.fillRect(128, 76, 104, 34, yesFocused ? pal.main : pal.off);
        d.drawRect(128, 76, 104, 34, yesFocused ? pal.peak : pal.mid);
        drawTruncated25x(d, 146, 83, "YES", 80,
                         yesFocused ? pal.black : pal.main,
                         yesFocused ? pal.main : pal.off);
    } else if (s.overlay == UiOverlay::HelpShortcuts) {
        drawTruncated25x(d, 6, 3, "SHORTCUTS", w - 12, pal.black, pal.main);
        drawTruncated25x(d, 6, 30, "^P:VIEW ^D:DUAL", w - 12, pal.peak, pal.off);
        drawTruncated25x(d, 6, 56, "^O:OPEN ^S:SAVE", w - 12, pal.main, pal.off);
        drawTruncated25x(d, 6, 82, "^-/+:FONT ^M:MN", w - 12, pal.main, pal.off);
        drawTruncated25x(d, 6, 108, "ENT/ESC:CLOSE", w - 12, pal.mid, pal.off);
    }
}

void drawInternalStatusPanel(LovyanGFX& d,
                             const EditorSession& s,
                             bool sdMounted,
                             const PhosphorPalette& pal) {
    (void)sdMounted;
    const int w = d.width();
    const int h = d.height();
    const bool intFocus = (s.focus == DisplayFocus::Internal);

    d.fillScreen(pal.off);
    d.drawRect(0, 0, w, h, intFocus ? pal.peak : pal.grid);

    // Row 1 (y=4..24): Active view mode + font scale at 2.5x (same as Console launcher)
    char hdrLine[20];
    std::snprintf(hdrLine, sizeof(hdrLine), "%-7s %s",
                  viewModeLabel(s.viewMode), fontScaleLabel(s.fontScale));
    drawTruncated25x(d, 8, 4, hdrLine, w - 16, pal.peak, pal.off);
    d.drawFastHLine(1, 28, w - 2, pal.mid);

    // Row 2 (y=33..53): Active status banner or current document name at 2.5x
    if (s.statusMsg[0] != '\0') {
        drawTruncated25x(d, 8, 33, s.statusMsg, w - 16,
                         s.statusIsError ? pal.peak : pal.main, pal.off);
    } else {
        char nameBuf[kMaxFilenameLen + 1];
        s.currentDisplayName(nameBuf, sizeof(nameBuf));
        char titleLine[kMaxFilenameLen + 4];
        std::snprintf(titleLine, sizeof(titleLine), "%s%s", nameBuf, s.doc.modified() ? "*" : "");
        drawTruncated25x(d, 8, 33, titleLine, w - 16,
                         s.doc.modified() ? pal.peak : pal.main, pal.off);
    }
    d.drawFastHLine(1, 57, w - 2, pal.grid);

    // Row 3 (y=63..97): Scrollable quick-action carousel matching ADV Console launcher
    const uint16_t arrowCol = intFocus ? pal.peak : pal.mid;
    d.drawLine(18, 72, 10, 80, arrowCol);
    d.drawLine(10, 80, 18, 88, arrowCol);
    d.drawLine(222, 72, 230, 80, arrowCol);
    d.drawLine(230, 80, 222, 88, arrowCol);

    char actionLabel[20] = {0};
    switch (static_cast<InternalQuickAction>(s.internalQuickCursor)) {
        case InternalQuickAction::Mode:
            if (s.viewMode == ViewMode::Edit) std::strcpy(actionLabel, "TO PREVIEW");
            else if (s.viewMode == ViewMode::Preview && s.externalReady) std::strcpy(actionLabel, "TO DUAL");
            else std::strcpy(actionLabel, "TO EDIT");
            break;
        case InternalQuickAction::Save:
            std::strcpy(actionLabel, "SAVE (^S)");
            break;
        case InternalQuickAction::Open:
            std::strcpy(actionLabel, "OPEN (^O)");
            break;
        case InternalQuickAction::Font:
            std::snprintf(actionLabel, sizeof(actionLabel), "FONT %s", fontScaleLabel(s.fontScale));
            break;
        case InternalQuickAction::Bluetooth:
            std::strcpy(actionLabel, s.btConnected ? "BT [ON]" : "BT PAIR");
            break;
        case InternalQuickAction::Cast:
            std::strcpy(actionLabel, s.wifiCastRunning ? "CAST [ON]" : "START CAST");
            break;
        case InternalQuickAction::Menu:
            std::strcpy(actionLabel, "MENU (^M)");
            break;
        case InternalQuickAction::Exit:
        default:
            std::strcpy(actionLabel, "CONSOLE");
            break;
    }

    const int boxX = 26;
    const int boxY = 63;
    const int boxW = w - 52;
    const int boxH = 34;
    const uint16_t boxBg = intFocus ? pal.main : pal.off;
    const uint16_t boxFg = intFocus ? pal.black : pal.main;
    d.fillRect(boxX, boxY, boxW, boxH, boxBg);
    d.drawRect(boxX, boxY, boxW, boxH, intFocus ? pal.peak : pal.mid);
    const int textPx = static_cast<int>(std::strlen(actionLabel)) * 15;
    const int tx = boxX + std::max(4, (boxW - textPx) / 2);
    drawTruncated25x(d, tx, boxY + 7, actionLabel, boxW - 8, boxFg, boxBg);

    d.drawFastHLine(1, 103, w - 2, pal.mid);

    // Row 4 (y=109..129): Clear 2.5x key hint so view toggle & open are always obvious
    const char* hint = intFocus
                           ? "</>:SEL ENT:GO"
                           : (s.viewMode == ViewMode::Preview ? "^P:EDIT ^D:DUAL"
                                                              : "^P:VIEW ^O:OPEN");
    drawTruncated25x(d, 8, 109, hint, w - 16, pal.mid, pal.off);
}

}  // namespace

void renderInternalScreen(LovyanGFX& d, const RenderContext& ctx) {
    if (!ctx.session) return;
    const EditorSession& s = *ctx.session;
    const PhosphorPalette& pal = kInternalPalette;
    const int w = d.width();
    const int h = d.height();

    // Case 1: External display is ready and we are in Edit or Preview mode ->
    // Internal displays bold 2.5x status & Console-style quick-action carousel.
    if (s.externalReady && s.viewMode != ViewMode::Dual) {
        drawInternalStatusPanel(d, s, ctx.sdMounted, pal);
        return;
    }

    // Case 2: Dual Mode (Internal = editable source) OR Internal-Only fallback.
    // All internal text is rendered at >= 2.5x (Console scrollable launcher size).
    if (!s.externalReady && s.overlay != UiOverlay::None) {
        drawInternalOverlay25x(d, s, w, h, pal);
        return;
    }

    const bool intFocus = (s.focus == DisplayFocus::Internal);
    d.fillScreen(pal.off);
    d.drawRect(0, 0, w, h, intFocus ? pal.peak : pal.grid);

    // Compact 2.5x header (y=3..23)
    if (s.statusMsg[0] != '\0') {
        drawTruncated25x(d, 6, 3, s.statusMsg, w - 12,
                         s.statusIsError ? pal.peak : pal.main, pal.off);
    } else {
        char nameBuf[kMaxFilenameLen + 1];
        s.currentDisplayName(nameBuf, sizeof(nameBuf));
        char hdr[kMaxFilenameLen + 12];
        if (s.externalReady) {
            std::snprintf(hdr, sizeof(hdr), "DUAL %s%s", nameBuf, s.doc.modified() ? "*" : "");
        } else {
            std::snprintf(hdr, sizeof(hdr), "%s %s%s",
                          s.viewMode == ViewMode::Preview ? "PRV" : "MD",
                          nameBuf, s.doc.modified() ? "*" : "");
        }
        drawTruncated25x(d, 6, 3, hdr, w - 12, pal.peak, pal.off);
    }
    d.drawFastHLine(1, 25, w - 2, pal.mid);

    // Body (x=4, y=27, w=230, h=104) rendered at >= 2.5x
    if (!s.externalReady && s.viewMode == ViewMode::Preview) {
        drawPreviewViewport(d, s, 4, 27, w - 8, h - 31, false, pal);
    } else {
        drawSourceViewport(d, s, 4, 27, w - 8, h - 31, false, s.intEditScrollRow,
                           intFocus && s.overlay == UiOverlay::None, pal);
    }
}

void renderExternalScreenCallback(LovyanGFX& d, void* rawCtx) {
    const RenderContext* ctx = static_cast<const RenderContext*>(rawCtx);
    if (!ctx || !ctx->session) return;
    const EditorSession& s = *ctx->session;
    const PhosphorPalette& pal = kExternalPalette;
    const int w = d.width();
    const int h = d.height();
    const bool extFocus = (s.focus == DisplayFocus::External);

    d.fillScreen(pal.off);
    d.drawRect(0, 0, w, h, extFocus ? pal.peak : pal.grid);

    // Header (16 px)
    char nameBuf[kMaxFilenameLen + 1];
    s.currentDisplayName(nameBuf, sizeof(nameBuf));
    char leftHdr[kMaxFilenameLen + 16];
    std::snprintf(leftHdr, sizeof(leftHdr), "MD: %s%s", nameBuf,
                  s.doc.modified() ? " [MOD]" : "");

    char rightHdr[32];
    std::snprintf(rightHdr, sizeof(rightHdr), "%s[%s] %s SD:%s",
                  s.btConnected ? "BT " : "",
                  viewModeShortLabel(s.viewMode), fontScaleLabel(s.fontScale),
                  ctx->sdMounted ? "OK" : "--");

    drawTruncated1x(d, 6, 5, leftHdr, 186, pal.peak, pal.off);
    drawTruncated1x(d, 196, 5, rightHdr, 118, pal.main, pal.off);
    d.drawFastHLine(1, 16, w - 2, pal.mid);

    // Body (x=5, y=18, w=310, h=204)
    if (s.viewMode == ViewMode::Edit) {
        drawSourceViewport(d, s, 5, 18, w - 10, h - 36, true, s.extEditScrollRow,
                           extFocus && s.overlay == UiOverlay::None, pal);
    } else {
        // Preview Mode and Dual Mode both render formatted Markdown on External.
        drawPreviewViewport(d, s, 5, 18, w - 10, h - 36, true, pal);
    }

    // Footer (16 px)
    d.drawFastHLine(1, h - 17, w - 2, pal.mid);
    if (s.statusMsg[0] != '\0') {
        char st[76];
        std::snprintf(st, sizeof(st), "%s %s", s.statusIsError ? "[!]" : "[OK]", s.statusMsg);
        drawTruncated1x(d, 6, h - 12, st, w - 12,
                        s.statusIsError ? pal.peak : pal.main, pal.off);
    } else {
        const char* leftHint =
            (s.viewMode == ViewMode::Edit)
                ? "^P:VIEW ^D:DUAL ^O:OPEN ^S:SAVE Fn+ENT:MN"
                : (s.viewMode == ViewMode::Dual
                       ? "DUAL: ^P:PREV ^D:EDIT TAB:FOC Fn+ENT:MN"
                       : ";/.:SCROLL ^P:EDIT ^D:DUAL Fn+ENT:MENU");
        char rightPos[28];
        std::snprintf(rightPos, sizeof(rightPos), "L%u:C%u",
                      static_cast<unsigned>(s.doc.cursorLogicalLine() + 1),
                      static_cast<unsigned>(s.doc.cursorLogicalCol() + 1));
        drawTruncated1x(d, 6, h - 12, leftHint, 250, pal.mid, pal.off);
        drawTruncated1x(d, 260, h - 12, rightPos, 54, pal.main, pal.off);
    }

    if (s.crtScanlines) {
        applyOptionalExternalChromeScanlines(d, w, h, pal);
    }

    if (s.overlay != UiOverlay::None) {
        drawActiveOverlay(d, s, w, h, pal);
    }
}

}  // namespace markdown_editor
}  // namespace cardputer_os
