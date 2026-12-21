#include "MatrixRenderer.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace cardputer_os {
namespace matrix_rain_app {

namespace {

enum PalIdx : uint8_t {
    kPalOff = 0,
    kPalGrid = 1,
    kPalDim = 2,
    kPalMid = 3,
    kPalMain = 4,
    kPalPeak = 5,
    kPalBlack = 6,
};

uint32_t pickExternalColor(uint8_t idx, bool paletted) {
    if (paletted) return idx;
    switch (idx) {
        case kPalOff:   return kExternalPalette.off;
        case kPalGrid:  return kExternalPalette.grid;
        case kPalDim:   return kExternalPalette.dim;
        case kPalMid:   return kExternalPalette.mid;
        case kPalMain:  return kExternalPalette.main;
        case kPalPeak:  return kExternalPalette.peak;
        case kPalBlack: return kExternalPalette.black;
        default:        return kExternalPalette.off;
    }
}

void drawCenteredText(LovyanGFX& d,
                      int centerX,
                      int y,
                      const char* text,
                      int scale,
                      uint32_t fg,
                      uint32_t bg) {
    if (!text || text[0] == '\0') return;
    const int s = std::max(1, scale);
    const int textW = static_cast<int>(std::strlen(text)) * 6 * s;
    d.setFont(&fonts::Font0);
    d.setTextWrap(false);
    d.setTextSize(s);
    d.setTextColor(fg, bg);
    d.setCursor(centerX - textW / 2, y);
    d.print(text);
}

}  // namespace

MatrixRenderer::~MatrixRenderer() {
    if (spriteReady_) {
        frameSprite_.deleteSprite();
        spriteReady_ = false;
    }
}

void MatrixRenderer::begin() {
    if (!spriteReady_) {
        frameSprite_.setColorDepth(4);
        if (frameSprite_.createSprite(320, 240) != nullptr) {
            frameSprite_.setPaletteColor(kPalOff, kExternalPalette.off);
            frameSprite_.setPaletteColor(kPalGrid, kExternalPalette.grid);
            frameSprite_.setPaletteColor(kPalDim, kExternalPalette.dim);
            frameSprite_.setPaletteColor(kPalMid, kExternalPalette.mid);
            frameSprite_.setPaletteColor(kPalMain, kExternalPalette.main);
            frameSprite_.setPaletteColor(kPalPeak, kExternalPalette.peak);
            frameSprite_.setPaletteColor(kPalBlack, kExternalPalette.black);
            spriteReady_ = true;
        }
    }
    intInitialized_ = false;
    prevIntTime_[0] = '\0';
    prevIntMasked_[0] = '\0';
    prevIntWrong_ = false;
    prevIntUnlocked_ = false;
}

void MatrixRenderer::renderExternalInto(LovyanGFX& d,
                                        int w,
                                        int h,
                                        bool paletted,
                                        const MatrixRenderContext& ctx) {
    const uint32_t cOff   = pickExternalColor(kPalOff, paletted);
    const uint32_t cGrid  = pickExternalColor(kPalGrid, paletted);
    const uint32_t cDim   = pickExternalColor(kPalDim, paletted);
    const uint32_t cMid   = pickExternalColor(kPalMid, paletted);
    const uint32_t cMain  = pickExternalColor(kPalMain, paletted);
    const uint32_t cPeak  = pickExternalColor(kPalPeak, paletted);
    const uint32_t cBlack = pickExternalColor(kPalBlack, paletted);

    d.fillScreen(cOff);

    constexpr int kBoxW = 228;
    constexpr int kBoxH = 104;
    const bool wrong = ctx.pin && ctx.pin->wrongActive;
    const bool unlocked = ctx.pin && ctx.pin->unlocked;
    const int shake = wrong ? (((ctx.nowMs / 40u) & 1u) ? -4 : 4) : 0;
    const int boxX = (w - kBoxW) / 2 + shake;
    const int boxY = (h - kBoxH) / 2;

    if (ctx.rain) {
        const int cols = std::min(kMaxCols, w / kCellW);
        const int rows = std::min(kMaxRows, h / kCellH);
        d.setFont(&fonts::Font0);
        d.setTextWrap(false);
        d.setTextSize(1);
        for (int c = 0; c < cols; ++c) {
            const int px = c * kCellW;
            for (int r = 0; r < rows; ++r) {
                const uint8_t inten = ctx.rain->intensityAt(c, r);
                if (inten == 0) continue;
                const int py = r * kCellH;
                // Skip glyphs fully covered by the centered PHOSPHOR/83 clock window.
                if (px >= boxX && (px + kCellW) <= (boxX + kBoxW) &&
                    py >= boxY && (py + kCellH) <= (boxY + kBoxH)) {
                    continue;
                }
                const uint32_t fg = (inten == 3) ? cPeak : (inten == 2 ? cMain : cDim);
                d.setTextColor(fg, cOff);
                d.setCursor(px, py);
                d.write(static_cast<uint8_t>(ctx.rain->glyphAt(c, r)));
            }
        }
    }

    // Centered PHOSPHOR/83 terminal lock & clock window.
    d.fillRect(boxX, boxY, kBoxW, kBoxH, cOff);
    d.drawRect(boxX, boxY, kBoxW, kBoxH, wrong ? cPeak : cMain);
    d.drawRect(boxX + 1, boxY + 1, kBoxW - 2, kBoxH - 2, wrong ? cPeak : cGrid);

    // Active PHOSPHOR/83 title bar (MAIN fill, BLACK text).
    d.fillRect(boxX + 1, boxY + 1, kBoxW - 2, 15, cMain);
    const char* title = unlocked ? "[OK] UNLOCKED"
                                 : (wrong ? "[!] WRONG PIN" : "[#] ADV CONSOLE LOCKED");
    drawCenteredText(d, boxX + kBoxW / 2, boxY + 5, title, 1, cBlack, cMain);

    const int cx = boxX + kBoxW / 2;
    const char* timeStr = (ctx.timeText && ctx.timeText[0]) ? ctx.timeText : "--:--";
    const char* dateStr = (ctx.dateText && ctx.dateText[0]) ? ctx.dateText : "CLOCK NOT SET";

    drawCenteredText(d, cx, boxY + 26, timeStr, 4, cPeak, cOff);
    drawCenteredText(d, cx, boxY + 64, dateStr, 1, cMain, cOff);

    if (wrong) {
        d.fillRect(boxX + 16, boxY + 80, kBoxW - 32, 15, cMain);
        drawCenteredText(d, cx, boxY + 84, "[!] WRONG PIN - TRY AGAIN", 1, cBlack, cMain);
    } else if (unlocked) {
        drawCenteredText(d, cx, boxY + 84, "ACCESS GRANTED", 1, cPeak, cOff);
    } else if (ctx.pin && ctx.pin->count > 0) {
        char masked[12] = {0};
        ctx.pin->formatMasked(masked, sizeof(masked));
        char line[24] = {0};
        std::snprintf(line, sizeof(line), "PIN %s", masked);
        drawCenteredText(d, cx, boxY + 84, line, 1, cPeak, cOff);
    } else {
        drawCenteredText(d, cx, boxY + 84, "ENTER PIN ON INTERNAL KEYPAD", 1, cMid, cOff);
    }
}

void MatrixRenderer::renderExternal(LovyanGFX& d, const MatrixRenderContext& ctx) {
    if (spriteReady_ && frameSprite_.width() == d.width() &&
        frameSprite_.height() == d.height()) {
        renderExternalInto(frameSprite_, frameSprite_.width(), frameSprite_.height(), true, ctx);
        frameSprite_.pushSprite(&d, 0, 0);
    } else {
        renderExternalInto(d, d.width(), d.height(), false, ctx);
    }
}

void MatrixRenderer::renderInternalPinPrompt(LovyanGFX& d,
                                             const MatrixRenderContext& ctx,
                                             bool force) {
    const PhosphorPalette& pal = kInternalPalette;
    const int w = d.width();
    const int h = d.height();
    const bool firstDraw = !intInitialized_ || force;

    const char* timeStr = (ctx.timeText && ctx.timeText[0]) ? ctx.timeText : "--:--";
    char masked[12] = "[____]";
    if (ctx.pin) {
        ctx.pin->formatMasked(masked, sizeof(masked));
    }
    const bool wrong = ctx.pin && ctx.pin->wrongActive;
    const bool unlocked = ctx.pin && ctx.pin->unlocked;

    if (firstDraw) {
        d.fillScreen(pal.off);
        d.drawRect(0, 0, w, h, pal.mid);
        // Active PHOSPHOR/83 header bar (MAIN fill, BLACK text).
        d.fillRect(1, 1, w - 2, 18, pal.main);
        d.setFont(&fonts::Font0);
        d.setTextWrap(false);
        d.setTextSize(1);
        d.setTextColor(pal.black, pal.main);
        d.setCursor(8, 6);
        d.print("[#] SYSTEM LOCKED");

        // Invitation label above PIN input box.
        drawCenteredText(d, w / 2, 28, "ENTER PIN TO UNLOCK", 1, pal.main, pal.off);

        // Footer hint.
        d.drawFastHLine(1, h - 18, w - 2, pal.mid);
        drawCenteredText(d, w / 2, h - 13, "0-9 TYPE   DEL ERASE   ESC CLR", 1, pal.mid, pal.off);

        intInitialized_ = true;
    }

    if (firstDraw || std::strcmp(prevIntTime_, timeStr) != 0) {
        d.fillRect(w - 50, 2, 46, 16, pal.main);
        d.setFont(&fonts::Font0);
        d.setTextWrap(false);
        d.setTextSize(1);
        d.setTextColor(pal.black, pal.main);
        d.setCursor(w - 42, 6);
        d.print(timeStr);
        std::strncpy(prevIntTime_, timeStr, sizeof(prevIntTime_) - 1);
        prevIntTime_[sizeof(prevIntTime_) - 1] = '\0';
    }

    const bool pinBoxChanged =
        firstDraw ||
        std::strcmp(prevIntMasked_, masked) != 0 ||
        prevIntWrong_ != wrong ||
        prevIntUnlocked_ != unlocked;

    if (pinBoxChanged) {
        // Centered PIN entry box showing [____] .. [****] at 3x scale.
        constexpr int kPinBoxX = 36;
        constexpr int kPinBoxY = 44;
        constexpr int kPinBoxW = 168;
        constexpr int kPinBoxH = 44;

        const uint16_t boxFill = (wrong || unlocked) ? pal.main : pal.off;
        const uint16_t boxBorder = (wrong || unlocked) ? pal.peak : pal.peak;
        const uint16_t boxFg = (wrong || unlocked) ? pal.black : pal.peak;

        d.fillRect(kPinBoxX, kPinBoxY, kPinBoxW, kPinBoxH, boxFill);
        d.drawRect(kPinBoxX, kPinBoxY, kPinBoxW, kPinBoxH, boxBorder);
        drawCenteredText(d, w / 2, kPinBoxY + 11, masked, 3, boxFg, boxFill);

        // Status line below PIN box.
        d.fillRect(4, 96, w - 8, 16, pal.off);
        if (wrong) {
            d.fillRect(28, 96, w - 56, 14, pal.main);
            drawCenteredText(d, w / 2, 99, "[!] WRONG PIN - TRY AGAIN", 1, pal.black, pal.main);
        } else if (unlocked) {
            drawCenteredText(d, w / 2, 99, "[OK] UNLOCKING...", 1, pal.peak, pal.off);
        } else if (ctx.pin && ctx.pin->count > 0) {
            char countText[24];
            std::snprintf(countText, sizeof(countText), "%u / %u DIGITS ENTERED",
                          static_cast<unsigned>(ctx.pin->count),
                          static_cast<unsigned>(kPinLength));
            drawCenteredText(d, w / 2, 99, countText, 1, pal.mid, pal.off);
        } else {
            drawCenteredText(d, w / 2, 99, "AWAITING 4-DIGIT PIN", 1, pal.mid, pal.off);
        }

        std::strncpy(prevIntMasked_, masked, sizeof(prevIntMasked_) - 1);
        prevIntMasked_[sizeof(prevIntMasked_) - 1] = '\0';
        prevIntWrong_ = wrong;
        prevIntUnlocked_ = unlocked;
    }
}

}  // namespace matrix_rain_app
}  // namespace cardputer_os
