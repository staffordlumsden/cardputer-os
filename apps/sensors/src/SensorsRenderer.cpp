#include "SensorsRenderer.h"

#include "SensorMath.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace cardputer_os {
namespace sensors_app {

namespace {

// 4-bit palette indices for region sprites.
enum SpritePalIdx : uint8_t {
    kPalOff = 0,
    kPalGrid = 1,
    kPalDim = 2,
    kPalMid = 3,
    kPalMain = 4,
    kPalPeak = 5,
    kPalBlack = 6,
};

constexpr int kImuBoxX = 8;
constexpr int kImuBoxY = 24;
constexpr int kImuBoxW = 148;
constexpr int kImuBoxH = 148;

constexpr int kTempChartX = 78;
constexpr int kTempChartY = 108;
constexpr int kTempChartW = 232;
constexpr int kTempChartH = 104;

void drawTextScaled(LovyanGFX& d,
                    int x,
                    int y,
                    const char* text,
                    int maxWidthPx,
                    float scale,
                    uint16_t fg,
                    uint16_t bg) {
    if (!text) return;
    const int charW = std::max(1, static_cast<int>(std::lround(6.0f * scale)));
    if (maxWidthPx < charW) return;
    const size_t maxChars = static_cast<size_t>(maxWidthPx / charW);
    char buf[64];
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
    d.setTextSize(scale);
    d.setTextColor(fg, bg);
    d.setCursor(x, y);
    d.print(buf);
}

void drawFieldIfChanged(LovyanGFX& d,
                        int x,
                        int y,
                        int w,
                        int h,
                        const char* nextText,
                        char* cacheBuf,
                        size_t cacheCap,
                        float scale,
                        uint16_t fg,
                        uint16_t bg,
                        bool force) {
    if (!force && std::strcmp(cacheBuf, nextText) == 0) {
        return;
    }
    d.fillRect(x, y, w, h, bg);
    drawTextScaled(d, x, y, nextText, w, scale, fg, bg);
    std::strncpy(cacheBuf, nextText, cacheCap - 1);
    cacheBuf[cacheCap - 1] = '\0';
}

void drawSingleKeycap(LovyanGFX& d,
                      int row,
                      int col,
                      bool isPressed,
                      bool upperLayer,
                      bool fnLayer,
                      const PhosphorPalette& pal) {
    constexpr int kOriginX = 6;
    constexpr int kOriginY = 50;
    constexpr int kKeyW = 21;
    constexpr int kKeyH = 38;
    constexpr int kStepX = 22;
    constexpr int kStepY = 40;

    const int x = kOriginX + col * kStepX;
    const int y = kOriginY + row * kStepY;

    const KeyCapDef& def = keyCapAt(row, col);
    const char* legend = keyDisplayLegend(row, col, upperLayer, fnLayer);
    const bool shiftKeyLit = (row == 2 && col == 1 && upperLayer);
    const bool fnKeyLit = (row == 2 && col == 0 && fnLayer);
    const bool highlight = isPressed || shiftKeyLit || fnKeyLit;

    const uint16_t bg = highlight ? pal.main : pal.off;
    const uint16_t fg = highlight ? pal.black : (def.isModifier ? pal.mid : pal.main);
    const uint16_t border = highlight ? pal.peak : (def.isModifier ? pal.dim : pal.mid);

    d.fillRect(x, y, kKeyW, kKeyH, bg);
    d.drawRect(x, y, kKeyW, kKeyH, border);
    if (isPressed) {
        // Double inner highlight ring when physically held down.
        d.drawRect(x + 1, y + 1, kKeyW - 2, kKeyH - 2, pal.peak);
    }

    const size_t len = std::strlen(legend);
    if (len == 1) {
        // Crisp 2x centered glyph for single-char keys so lowercase/UPPERCASE shift is unmistakable!
        d.setFont(&fonts::Font0);
        d.setTextWrap(false);
        d.setTextSize(2.0f);
        d.setTextColor(fg, bg);
        d.setCursor(x + 5, y + 11);
        d.print(legend);
    } else {
        // Crisp 1x centered label for 2-3 char functional keys (Fn, Aa, CT, EN, SP, UP, ESC).
        const int textW = static_cast<int>(len) * 6;
        const int tx = x + std::max(1, (kKeyW - textW) / 2);
        d.setFont(&fonts::Font0);
        d.setTextWrap(false);
        d.setTextSize(1.0f);
        d.setTextColor(fg, bg);
        d.setCursor(tx, y + 15);
        d.print(legend);
    }
    d.setTextSize(1.0f);
}

}  // namespace

SensorsRenderer::~SensorsRenderer() {
    if (imuSpriteReady_) {
        imuSprite_.deleteSprite();
        imuSpriteReady_ = false;
    }
    if (tempSpriteReady_) {
        tempSprite_.deleteSprite();
        tempSpriteReady_ = false;
    }
}

void SensorsRenderer::initSpritePalette(LGFX_Sprite& sp, const PhosphorPalette& pal) {
    sp.setPaletteColor(kPalOff, pal.off);
    sp.setPaletteColor(kPalGrid, pal.grid);
    sp.setPaletteColor(kPalDim, pal.dim);
    sp.setPaletteColor(kPalMid, pal.mid);
    sp.setPaletteColor(kPalMain, pal.main);
    sp.setPaletteColor(kPalPeak, pal.peak);
    sp.setPaletteColor(kPalBlack, pal.black);
}

void SensorsRenderer::begin() {
    if (!imuSpriteReady_) {
        imuSprite_.setColorDepth(4);
        if (imuSprite_.createSprite(kImuBoxW, kImuBoxH) != nullptr) {
            initSpritePalette(imuSprite_, kExternalPalette);
            imuSpriteReady_ = true;
        }
    }
    if (!tempSpriteReady_) {
        tempSprite_.setColorDepth(4);
        if (tempSprite_.createSprite(kTempChartW, kTempChartH) != nullptr) {
            initSpritePalette(tempSprite_, kExternalPalette);
            tempSpriteReady_ = true;
        }
    }
    invalidateAll();
}

void SensorsRenderer::invalidateAll() {
    extSurfaces_[0] = nullptr;
    extSurfaces_[1] = nullptr;
    extCaches_[0] = ExtCache{};
    extCaches_[1] = ExtCache{};
    intInitialized_ = false;
    intLastTab_ = SensorTab::Count;
}

SensorsRenderer::ExtCache& SensorsRenderer::extCacheFor(const LovyanGFX& d) {
    const void* key = &d;
    for (int i = 0; i < 2; ++i) {
        if (extSurfaces_[i] == key) return extCaches_[i];
    }
    for (int i = 0; i < 2; ++i) {
        if (extSurfaces_[i] == nullptr) {
            extSurfaces_[i] = key;
            extCaches_[i] = ExtCache{};
            return extCaches_[i];
        }
    }
    extSurfaces_[1] = key;
    extCaches_[1] = ExtCache{};
    return extCaches_[1];
}

void SensorsRenderer::drawExternalStaticChrome(LovyanGFX& d, SensorTab tab) {
    const PhosphorPalette& pal = kExternalPalette;
    const int w = d.width();
    const int h = d.height();

    d.fillScreen(pal.off);
    d.drawRect(0, 0, w, h, pal.mid);

    // Top 5-tab bar (y=1..17)
    d.fillRect(1, 1, w - 2, 17, pal.off);
    const int tabCount = static_cast<int>(SensorTab::Count);
    const int tabW = (w - 4) / tabCount;
    for (int i = 0; i < tabCount; ++i) {
        const SensorTab t = static_cast<SensorTab>(i);
        const bool active = (t == tab);
        const int tx = 2 + i * tabW;
        const int tw = (i == tabCount - 1) ? (w - 2 - tx) : (tabW - 1);
        const uint16_t bg = active ? pal.main : pal.off;
        const uint16_t fg = active ? pal.black : pal.mid;
        d.fillRect(tx, 2, tw, 15, bg);
        d.drawRect(tx, 2, tw, 15, active ? pal.peak : pal.grid);

        const char* lbl = tabShortLabel(t);
        const int lw = static_cast<int>(std::strlen(lbl)) * 6;
        drawTextScaled(d, tx + std::max(2, (tw - lw) / 2), 6, lbl, tw - 4, 1.0f, fg, bg);
    }
    d.drawFastHLine(1, 18, w - 2, pal.mid);

    // Bottom footer (y=223..238)
    d.drawFastHLine(1, h - 17, w - 2, pal.mid);
    d.fillRect(1, h - 16, w - 2, 15, pal.off);
    const char* hint = "";
    switch (tab) {
        case SensorTab::Imu:
            hint = ",/.:TAB  1-5:JUMP  R:ZERO YAW  Q:CONSOLE";
            break;
        case SensorTab::Mic:
            hint = ",/.:TAB  1-5:JUMP  LIVE 16-BAND FFT  Q:EXIT";
            break;
        case SensorTab::Temp:
            hint = ",/.:TAB  1-5:JUMP  ESP32-S3 THERMAL  Q:EXIT";
            break;
        case SensorTab::Radio:
            hint = ";/.:SEL  ENT:TOGGLE  W:WIFI B:BLE  Q:EXIT";
            break;
        case SensorTab::Keyboard:
            hint = "ALL 56 KEYS LIVE  Fn+TAB or G0:NEXT TAB";
            break;
        default:
            break;
    }
    drawTextScaled(d, 6, h - 12, hint, w - 12, 1.0f, pal.mid, pal.off);
}

void SensorsRenderer::renderImuExternal(LovyanGFX& d, const ImuState& imu, bool firstDraw, ExtCache& cache) {
    const PhosphorPalette& pal = kExternalPalette;

    if (firstDraw) {
        // Static wireframe border, telemetry labels, and tilt gauge tracks.
        d.drawRect(kImuBoxX - 1, kImuBoxY - 1, kImuBoxW + 2, kImuBoxH + 2, pal.mid);
        drawTextScaled(d, 166, 24, "BMI270 6-AXIS IMU", 148, 1.0f, pal.peak, pal.off);
        d.drawFastHLine(166, 35, 146, pal.grid);
        drawTextScaled(d, 166, 102, "RAW SENSORS", 148, 1.0f, pal.mid, pal.off);
        d.drawFastHLine(166, 113, 146, pal.grid);

        // Roll & Pitch tilt level bars at bottom (y=180..216)
        drawTextScaled(d, 8, 182, "ROLL", 30, 1.0f, pal.mid, pal.off);
        d.drawRect(44, 180, 268, 13, pal.mid);
        d.drawFastVLine(44 + 134, 181, 11, pal.grid);

        drawTextScaled(d, 8, 200, "PITCH", 34, 1.0f, pal.mid, pal.off);
        d.drawRect(44, 198, 268, 13, pal.mid);
        d.drawFastVLine(44 + 134, 199, 11, pal.grid);

        for (int i = 0; i < 8; ++i) cache.prevImuLines[i][0] = '\0';
        cache.prevTiltTickX = -1;
        cache.prevPitchTickX = -1;
    }

    // 1. Isometric 3D Cardputer wireframe rendered into 10.7 KiB 4-bit sprite (0 flicker!).
    ProjectedIsoBox box{};
    projectIsometricCardputer(imu.pitchDeg, imu.rollDeg, imu.yawDeg,
                              kImuBoxW / 2, kImuBoxH / 2 + 4, 42.0f, box);

    if (imuSpriteReady_) {
        imuSprite_.fillScreen(kPalOff);

        // Subtle isometric ground crosshairs.
        imuSprite_.drawLine(14, kImuBoxH - 22, kImuBoxW - 14, 42, kPalGrid);
        imuSprite_.drawLine(14, 42, kImuBoxW - 14, kImuBoxH - 22, kPalGrid);
        imuSprite_.drawFastVLine(kImuBoxW / 2, 12, kImuBoxH - 24, kPalGrid);

        // Local X / Y / Z axes from center.
        imuSprite_.drawLine(box.origin.x, box.origin.y, box.axisX.x, box.axisX.y, kPalMid);
        imuSprite_.drawLine(box.origin.x, box.origin.y, box.axisY.x, box.axisY.y, kPalMid);
        imuSprite_.drawLine(box.origin.x, box.origin.y, box.axisZ.x, box.axisZ.y, kPalPeak);

        // Wireframe edges painted back-to-front with depth brightness.
        for (int i = 0; i < 12; ++i) {
            const ProjectedEdge& e = box.edges[i];
            const Point2i& p0 = box.verts[e.a];
            const Point2i& p1 = box.verts[e.b];
            uint8_t col = kPalDim;
            if (e.isTopFace) col = (i >= 6) ? kPalPeak : kPalMain;
            else if (i >= 6) col = kPalMain;
            else if (i >= 3) col = kPalMid;
            imuSprite_.drawLine(p0.x, p0.y, p1.x, p1.y, col);
        }

        // Top bezel divider line to show front/screen orientation clearly.
        imuSprite_.drawLine(box.frontMarkerA.x, box.frontMarkerA.y,
                            box.frontMarkerB.x, box.frontMarkerB.y, kPalMid);

        // Vertex dots on top corners.
        for (int v = 4; v < 8; ++v) {
            imuSprite_.fillRect(box.verts[v].x - 1, box.verts[v].y - 1, 3, 3, kPalPeak);
        }

        imuSprite_.setFont(&fonts::Font0);
        imuSprite_.setTextSize(1.0f);
        imuSprite_.setTextColor(kPalPeak, kPalOff);
        imuSprite_.setCursor(4, 4);
        imuSprite_.print(imu.available ? "ISO 3D" : "NO IMU");

        imuSprite_.pushSprite(&d, kImuBoxX, kImuBoxY);
    }

    // 2. Partial numeric telemetry lines (only redraw rows whose string changed).
    char lines[8][26];
    std::snprintf(lines[0], sizeof(lines[0]), "PITCH %+6.1f deg", imu.pitchDeg);
    std::snprintf(lines[1], sizeof(lines[1]), "ROLL  %+6.1f deg", imu.rollDeg);
    std::snprintf(lines[2], sizeof(lines[2]), "YAW   %+6.1f deg", imu.yawDeg);
    std::snprintf(lines[3], sizeof(lines[3]), "ACC X:%+5.2f Y:%+5.2f", imu.ax, imu.ay);
    std::snprintf(lines[4], sizeof(lines[4]), "ACC Z:%+5.2f g", imu.az);
    std::snprintf(lines[5], sizeof(lines[5]), "GYR X:%+5.0f Y:%+5.0f", imu.gx, imu.gy);
    std::snprintf(lines[6], sizeof(lines[6]), "GYR Z:%+5.0f dps", imu.gz);
    if (imu.imuTempValid) {
        std::snprintf(lines[7], sizeof(lines[7]), "DIE  :%5.1f C", imu.imuTempC);
    } else {
        std::snprintf(lines[7], sizeof(lines[7]), "DIE  :  --.- C");
    }

    static constexpr int kRowY[8] = {42, 58, 74, 119, 131, 144, 156, 168};
    for (int i = 0; i < 8; ++i) {
        const uint16_t fg = (i < 3) ? pal.peak : pal.main;
        drawFieldIfChanged(d, 166, kRowY[i], 146, 10, lines[i], cache.prevImuLines[i],
                           sizeof(cache.prevImuLines[i]), 1.0f, fg, pal.off, firstDraw);
    }

    // 3. Delta-only Roll & Pitch horizon markers.
    const int rollClamped = static_cast<int>(std::max(-90.0f, std::min(90.0f, imu.rollDeg)));
    const int rollTickX = 48 + ((rollClamped + 90) * 256) / 180;
    if (rollTickX != cache.prevTiltTickX) {
        if (cache.prevTiltTickX >= 0) {
            d.fillRect(cache.prevTiltTickX - 2, 182, 5, 9, pal.off);
            if (std::abs(cache.prevTiltTickX - (44 + 134)) <= 3) {
                d.drawFastVLine(44 + 134, 181, 11, pal.grid);
            }
        }
        d.fillRect(rollTickX - 2, 182, 5, 9, pal.peak);
        cache.prevTiltTickX = rollTickX;
    }

    const int pitchClamped = static_cast<int>(std::max(-90.0f, std::min(90.0f, imu.pitchDeg)));
    const int pitchTickX = 48 + ((pitchClamped + 90) * 256) / 180;
    if (pitchTickX != cache.prevPitchTickX) {
        if (cache.prevPitchTickX >= 0) {
            d.fillRect(cache.prevPitchTickX - 2, 200, 5, 9, pal.off);
            if (std::abs(cache.prevPitchTickX - (44 + 134)) <= 3) {
                d.drawFastVLine(44 + 134, 199, 11, pal.grid);
            }
        }
        d.fillRect(pitchTickX - 2, 200, 5, 9, pal.main);
        cache.prevPitchTickX = pitchTickX;
    }
}

void SensorsRenderer::renderMicExternal(LovyanGFX& d, const MicState& mic, bool firstDraw, ExtCache& cache) {
    const PhosphorPalette& pal = kExternalPalette;

    constexpr int kEqX0 = 10;
    constexpr int kEqTop = 54;
    constexpr int kEqBot = 186;
    constexpr int kEqH = kEqBot - kEqTop;  // 132 px -> 33 segments of 4px
    constexpr int kMaxSegs = kEqH / 4;
    constexpr int kBarW = 15;
    constexpr int kBarStep = 19;

    if (firstDraw) {
        // Static readout labels, EQ frame, frequency ticks, and dB VU scale.
        drawTextScaled(d, 10, 23, "LEVEL", 40, 1.0f, pal.mid, pal.off);
        drawTextScaled(d, 134, 23, "PEAK", 36, 1.0f, pal.mid, pal.off);
        drawTextScaled(d, 224, 23, "DOM FREQ", 64, 1.0f, pal.mid, pal.off);
        d.drawFastHLine(8, 49, 304, pal.grid);

        d.drawRect(6, kEqTop - 2, 308, kEqH + 4, pal.mid);
        // Subtle horizontal dB reference ticks on right margin.
        for (int g = 1; g <= 3; ++g) {
            const int gy = kEqTop + (kEqH * g) / 4;
            d.drawFastHLine(7, gy, 3, pal.grid);
            d.drawFastHLine(310, gy, 3, pal.grid);
        }

        // Frequency axis labels under EQ bars.
        drawTextScaled(d, 10, 190, "125", 24, 1.0f, pal.mid, pal.off);
        drawTextScaled(d, 67, 190, "312", 24, 1.0f, pal.mid, pal.off);
        drawTextScaled(d, 124, 190, "750", 24, 1.0f, pal.mid, pal.off);
        drawTextScaled(d, 181, 190, "1.8K", 28, 1.0f, pal.mid, pal.off);
        drawTextScaled(d, 238, 190, "4.0K", 28, 1.0f, pal.mid, pal.off);
        drawTextScaled(d, 290, 190, "7.8K", 28, 1.0f, pal.mid, pal.off);

        // Horizontal -dBFS VU bar frame.
        drawTextScaled(d, 8, 206, "-dB", 24, 1.0f, pal.mid, pal.off);
        d.drawRect(36, 204, 276, 12, pal.mid);

        cache.prevMicDb[0] = '\0';
        cache.prevMicPeak[0] = '\0';
        cache.prevMicHz[0] = '\0';
        for (size_t i = 0; i < kEqBands; ++i) {
            cache.prevBarSegs[i] = 0;
            cache.prevPeakY[i] = -1;
        }
        cache.prevVuPx = 0;
    }

    // 1. Partial numeric readouts (-dB, Peak -dB, Dominant Hz).
    char dbBuf[16];
    char pkBuf[16];
    char hzBuf[16];
    std::snprintf(dbBuf, sizeof(dbBuf), "%5.1f dB", mic.dbFs);
    std::snprintf(pkBuf, sizeof(pkBuf), "%5.1f", mic.peakDbFs);
    if (mic.dominantHz > 0) {
        std::snprintf(hzBuf, sizeof(hzBuf), "%4u Hz", static_cast<unsigned>(mic.dominantHz));
    } else {
        std::snprintf(hzBuf, sizeof(hzBuf), "  -- Hz");
    }

    drawFieldIfChanged(d, 10, 32, 116, 16, dbBuf, cache.prevMicDb, sizeof(cache.prevMicDb),
                       2.0f, pal.peak, pal.off, firstDraw);
    drawFieldIfChanged(d, 134, 34, 80, 14, pkBuf, cache.prevMicPeak, sizeof(cache.prevMicPeak),
                       1.5f, pal.main, pal.off, firstDraw);
    drawFieldIfChanged(d, 224, 32, 90, 16, hzBuf, cache.prevMicHz, sizeof(cache.prevMicHz),
                       2.0f, pal.peak, pal.off, firstDraw);

    // 2. Delta-only segmented EQ bars (16 bands) + peak-hold ticks.
    for (size_t i = 0; i < kEqBands; ++i) {
        const int bx = kEqX0 + static_cast<int>(i) * kBarStep;
        const int newSegs = (static_cast<int>(mic.bands[i]) * kMaxSegs) / 100;
        const int oldSegs = cache.prevBarSegs[i];

        if (newSegs > oldSegs) {
            for (int s = oldSegs; s < newSegs; ++s) {
                const int sy = kEqBot - (s + 1) * 4;
                uint16_t col = pal.mid;
                if (s >= (kMaxSegs * 80) / 100) col = pal.peak;
                else if (s >= (kMaxSegs * 45) / 100) col = pal.main;
                d.fillRect(bx, sy, kBarW, 3, col);
            }
        } else if (newSegs < oldSegs) {
            const int eraseTop = kEqBot - oldSegs * 4;
            const int eraseH = (oldSegs - newSegs) * 4;
            d.fillRect(bx, eraseTop, kBarW, eraseH, pal.off);
        }
        cache.prevBarSegs[i] = newSegs;

        // Peak-hold tick: erase old position only if outside active bar, draw new.
        const int peakSegs = (static_cast<int>(mic.peakHold[i]) * kMaxSegs) / 100;
        const int newPeakY = (peakSegs > 0) ? (kEqBot - peakSegs * 4) : -1;
        const int oldPeakY = cache.prevPeakY[i];
        if (oldPeakY != newPeakY) {
            if (oldPeakY >= kEqTop) {
                const int activeTop = kEqBot - newSegs * 4;
                if (oldPeakY < activeTop) {
                    d.fillRect(bx, oldPeakY, kBarW, 2, pal.off);
                }
            }
            if (newPeakY >= kEqTop) {
                d.fillRect(bx, newPeakY, kBarW, 2, pal.peak);
            }
            cache.prevPeakY[i] = newPeakY;
        }
    }

    // 3. Delta-only horizontal -dB VU bar.
    const int vuPx = std::max(0, std::min(272, static_cast<int>(((mic.dbFs + 60.0f) / 60.0f) * 272.0f)));
    if (vuPx > cache.prevVuPx) {
        d.fillRect(38 + cache.prevVuPx, 206, vuPx - cache.prevVuPx, 8, pal.main);
    } else if (vuPx < cache.prevVuPx) {
        d.fillRect(38 + vuPx, 206, cache.prevVuPx - vuPx, 8, pal.off);
    }
    cache.prevVuPx = vuPx;
}

void SensorsRenderer::renderTempExternal(LovyanGFX& d, const TempState& temp, bool firstDraw, ExtCache& cache) {
    const PhosphorPalette& pal = kExternalPalette;

    constexpr int kTubeX = 24;
    constexpr int kTubeTop = 32;
    constexpr int kTubeW = 20;
    constexpr int kTubeH = 152;

    if (firstDraw) {
        // Static thermometer tube outline + scale ticks (20C..85C).
        d.drawRect(kTubeX, kTubeTop, kTubeW, kTubeH, pal.mid);
        d.fillCircle(kTubeX + kTubeW / 2, kTubeTop + kTubeH + 10, 14, pal.main);
        d.drawCircle(kTubeX + kTubeW / 2, kTubeTop + kTubeH + 10, 14, pal.peak);

        static constexpr int kTicksC[4] = {80, 60, 40, 20};
        for (int i = 0; i < 4; ++i) {
            const int ty = kTubeTop + kTubeH - ((kTicksC[i] - 20) * kTubeH) / 65;
            d.drawFastHLine(kTubeX + kTubeW + 1, ty, 4, pal.mid);
            char lbl[8];
            std::snprintf(lbl, sizeof(lbl), "%d", kTicksC[i]);
            drawTextScaled(d, kTubeX + kTubeW + 7, ty - 3, lbl, 16, 1.0f, pal.mid, pal.off);
        }

        drawTextScaled(d, 78, 24, "ESP32-S3 SOC TEMPERATURE", 220, 1.0f, pal.mid, pal.off);
        d.drawRect(kTempChartX - 1, kTempChartY - 1, kTempChartW + 2, kTempChartH + 2, pal.mid);
        drawTextScaled(d, 78, 97, "HISTORY (C)", 90, 1.0f, pal.mid, pal.off);

        cache.prevTempMain[0] = '\0';
        for (int i = 0; i < 3; ++i) cache.prevTempSub[i][0] = '\0';
        cache.prevThermFill = -1;
        cache.prevTempHead = 9999;
        cache.prevTempCount = 9999;
    }

    // 1. Giant 3x SoC temp in Celsius + secondary telemetry (partial redraw only on change).
    char mainBuf[16];
    if (temp.socValid) {
        std::snprintf(mainBuf, sizeof(mainBuf), "%5.1f C", temp.socTempC);
    } else {
        std::snprintf(mainBuf, sizeof(mainBuf), " --.- C");
    }
    drawFieldIfChanged(d, 78, 36, 224, 26, mainBuf, cache.prevTempMain, sizeof(cache.prevTempMain),
                       3.0f, pal.peak, pal.off, firstDraw);

    char sub[3][28];
    if (temp.socValid) {
        std::snprintf(sub[0], sizeof(sub[0]), "MIN:%4.1fC  MAX:%4.1fC", temp.minSocC, temp.maxSocC);
    } else {
        std::snprintf(sub[0], sizeof(sub[0]), "MIN: --.-C  MAX: --.-C");
    }
    if (temp.imuValid) {
        std::snprintf(sub[1], sizeof(sub[1]), "BMI270 DIE: %4.1f C", temp.imuTempC);
    } else {
        std::snprintf(sub[1], sizeof(sub[1]), "BMI270 DIE: --.- C");
    }
    if (temp.batteryPct >= 0) {
        std::snprintf(sub[2], sizeof(sub[2]), "BATT: %4ldmV (%ld%%)",
                      static_cast<long>(temp.batteryMv), static_cast<long>(temp.batteryPct));
    } else {
        std::snprintf(sub[2], sizeof(sub[2]), "BATT: %4ldmV",
                      static_cast<long>(temp.batteryMv));
    }
    drawFieldIfChanged(d, 78, 66, 232, 10, sub[0], cache.prevTempSub[0], sizeof(cache.prevTempSub[0]),
                       1.0f, pal.main, pal.off, firstDraw);
    drawFieldIfChanged(d, 78, 77, 232, 10, sub[1], cache.prevTempSub[1], sizeof(cache.prevTempSub[1]),
                       1.0f, pal.mid, pal.off, firstDraw);
    drawFieldIfChanged(d, 78, 87, 232, 10, sub[2], cache.prevTempSub[2], sizeof(cache.prevTempSub[2]),
                       1.0f, pal.mid, pal.off, firstDraw);

    // 2. Delta-only thermometer mercury column fill (20C..85C).
    const float clampedC = std::max(20.0f, std::min(85.0f, temp.socTempC));
    const int fillH = static_cast<int>(((clampedC - 20.0f) / 65.0f) * static_cast<float>(kTubeH - 4));
    if (fillH != cache.prevThermFill) {
        const int innerX = kTubeX + 2;
        const int innerW = kTubeW - 4;
        const int innerBot = kTubeTop + kTubeH - 2;
        if (cache.prevThermFill < 0) {
            d.fillRect(innerX, kTubeTop + 2, innerW, kTubeH - 4, pal.off);
            if (fillH > 0) d.fillRect(innerX, innerBot - fillH, innerW, fillH, pal.main);
        } else if (fillH > cache.prevThermFill) {
            d.fillRect(innerX, innerBot - fillH, innerW, fillH - cache.prevThermFill, pal.main);
        } else {
            d.fillRect(innerX, innerBot - cache.prevThermFill, innerW, cache.prevThermFill - fillH, pal.off);
        }
        cache.prevThermFill = fillH;
    }

    // 3. Strip chart in 12.2 KiB 4-bit sprite (only pushed when a new sample arrives!).
    if (tempSpriteReady_ &&
        (firstDraw || temp.historyHead != cache.prevTempHead || temp.historyCount != cache.prevTempCount)) {
        tempSprite_.fillScreen(kPalOff);

        // Compute auto-ranged vertical bounds (minimum 10 C span for calm graph).
        float lo = temp.socValid ? std::floor(temp.minSocC - 2.0f) : 25.0f;
        float hi = temp.socValid ? std::ceil(temp.maxSocC + 2.0f) : 65.0f;
        if (hi - lo < 10.0f) {
            const float mid = 0.5f * (lo + hi);
            lo = mid - 5.0f;
            hi = mid + 5.0f;
        }

        // Faint horizontal gridlines.
        for (int g = 1; g <= 3; ++g) {
            const int gy = (kTempChartH * g) / 4;
            for (int gx = 0; gx < kTempChartW; gx += 4) {
                tempSprite_.drawPixel(gx, gy, kPalGrid);
            }
        }

        // Plot chronological history curve.
        if (temp.historyCount > 0) {
            int prevX = -1;
            int prevY = -1;
            const int stepX = 3;
            const int startX = kTempChartW - 4 - static_cast<int>(temp.historyCount - 1) * stepX;
            for (size_t i = 0; i < temp.historyCount; ++i) {
                const float val = tempHistoryAt(temp, i);
                const float norm = (val - lo) / (hi - lo);
                const int px = startX + static_cast<int>(i) * stepX;
                const int py = kTempChartH - 6 -
                               static_cast<int>(std::max(0.0f, std::min(1.0f, norm)) *
                                                static_cast<float>(kTempChartH - 12));
                if (prevX >= 0) {
                    tempSprite_.drawLine(prevX, prevY, px, py, kPalMain);
                }
                prevX = px;
                prevY = py;
            }
            if (prevX >= 0) {
                tempSprite_.fillRect(prevX - 1, prevY - 1, 3, 3, kPalPeak);
            }
        }

        // Corner scale labels.
        char hiLbl[10];
        char loLbl[10];
        std::snprintf(hiLbl, sizeof(hiLbl), "%.0fC", hi);
        std::snprintf(loLbl, sizeof(loLbl), "%.0fC", lo);
        tempSprite_.setFont(&fonts::Font0);
        tempSprite_.setTextSize(1.0f);
        tempSprite_.setTextColor(kPalMid, kPalOff);
        tempSprite_.setCursor(3, 3);
        tempSprite_.print(hiLbl);
        tempSprite_.setCursor(3, kTempChartH - 10);
        tempSprite_.print(loLbl);

        tempSprite_.pushSprite(&d, kTempChartX, kTempChartY);
        cache.prevTempHead = temp.historyHead;
        cache.prevTempCount = temp.historyCount;
    }
}

void SensorsRenderer::renderRadioExternal(LovyanGFX& d, const RadioState& radio, bool firstDraw, ExtCache& cache) {
    const PhosphorPalette& pal = kExternalPalette;

    if (firstDraw) {
        // Wi-Fi card frame (y=24..116)
        d.drawRect(8, 24, 304, 92, pal.mid);
        drawTextScaled(d, 14, 30, "WI-FI 2.4GHZ", 120, 1.0f, pal.peak, pal.off);
        d.drawFastHLine(10, 44, 300, pal.grid);

        // BLE card frame (y=122..216)
        d.drawRect(8, 122, 304, 94, pal.mid);
        drawTextScaled(d, 14, 128, "BLUETOOTH LE", 120, 1.0f, pal.peak, pal.off);
        d.drawFastHLine(10, 142, 300, pal.grid);

        cache.prevRadioSel = 255;
        cache.prevWifiBars = -1;
        for (int i = 0; i < 3; ++i) cache.prevWifiLines[i][0] = '\0';
        for (int i = 0; i < 4; ++i) cache.prevBleLines[i][0] = '\0';
    }

    // 1. Toggle pills (redraw only when state or selection changes).
    if (firstDraw || cache.prevWifiOn != radio.wifiEnabled || cache.prevRadioSel != radio.selectedControl) {
        const bool sel = (radio.selectedControl == 0);
        const uint16_t bg = sel ? pal.main : pal.off;
        const uint16_t fg = sel ? pal.black : (radio.wifiEnabled ? pal.peak : pal.mid);
        d.fillRect(228, 27, 78, 14, bg);
        d.drawRect(228, 27, 78, 14, sel ? pal.peak : pal.mid);
        drawTextScaled(d, 236, 30, radio.wifiEnabled ? "[ ON  ]" : "[ OFF ]",
                       64, 1.0f, fg, bg);
        d.drawRect(8, 24, 304, 92, sel ? pal.peak : pal.mid);
    }
    if (firstDraw || cache.prevBleOn != radio.bleEnabled || cache.prevRadioSel != radio.selectedControl) {
        const bool sel = (radio.selectedControl == 1);
        const uint16_t bg = sel ? pal.main : pal.off;
        const uint16_t fg = sel ? pal.black : (radio.bleEnabled ? pal.peak : pal.mid);
        d.fillRect(228, 125, 78, 14, bg);
        d.drawRect(228, 125, 78, 14, sel ? pal.peak : pal.mid);
        drawTextScaled(d, 236, 128, radio.bleEnabled ? "[ ON  ]" : "[ OFF ]",
                       64, 1.0f, fg, bg);
        d.drawRect(8, 122, 304, 94, sel ? pal.peak : pal.mid);
    }
    cache.prevWifiOn = radio.wifiEnabled;
    cache.prevBleOn = radio.bleEnabled;
    cache.prevRadioSel = radio.selectedControl;

    // 2. Wi-Fi telemetry lines (partial redraw on change).
    char wfLines[3][38];
    if (!radio.wifiEnabled) {
        std::snprintf(wfLines[0], sizeof(wfLines[0]), "SSID:   (RADIO OFF)");
        std::snprintf(wfLines[1], sizeof(wfLines[1]), "CH: --   RSSI: --- dBm");
        std::snprintf(wfLines[2], sizeof(wfLines[2]), "STATE:  DISABLED");
    } else if (radio.wifiConnected) {
        std::snprintf(wfLines[0], sizeof(wfLines[0]), "SSID:   %.28s", radio.wifiSsid);
        std::snprintf(wfLines[1], sizeof(wfLines[1]), "CH: %-2ld   RSSI: %4ld dBm",
                      static_cast<long>(radio.wifiChannel), static_cast<long>(radio.wifiRssi));
        std::snprintf(wfLines[2], sizeof(wfLines[2]), "IP:     %.24s", radio.wifiIp);
    } else {
        std::snprintf(wfLines[0], sizeof(wfLines[0]), "SSID:   (NOT CONNECTED)");
        std::snprintf(wfLines[1], sizeof(wfLines[1]), "CH: --   RSSI: --- dBm");
        std::snprintf(wfLines[2], sizeof(wfLines[2]), "STATE:  %.24s", radio.wifiStatus);
    }
    drawFieldIfChanged(d, 14, 50, 290, 11, wfLines[0], cache.prevWifiLines[0], sizeof(cache.prevWifiLines[0]),
                       1.0f, radio.wifiConnected ? pal.peak : pal.main, pal.off, firstDraw);
    drawFieldIfChanged(d, 14, 66, 194, 11, wfLines[1], cache.prevWifiLines[1], sizeof(cache.prevWifiLines[1]),
                       1.0f, pal.main, pal.off, firstDraw);
    drawFieldIfChanged(d, 14, 82, 290, 11, wfLines[2], cache.prevWifiLines[2], sizeof(cache.prevWifiLines[2]),
                       1.0f, pal.mid, pal.off, firstDraw);

    // 10-segment Wi-Fi signal bar meter (delta redraw only when segment count changes).
    const int bars = rssiToSegments(radio.wifiRssi, radio.wifiEnabled && radio.wifiConnected);
    if (firstDraw || bars != cache.prevWifiBars) {
        const int bx0 = 216;
        const int byBot = 78;
        for (int s = 0; s < 10; ++s) {
            const int sx = bx0 + s * 9;
            const int sh = 4 + s * 2;
            const bool lit = (s < bars);
            d.fillRect(sx, byBot - 24, 6, 24, pal.off);
            d.fillRect(sx, byBot - sh, 6, sh,
                       lit ? (s >= 7 ? pal.peak : pal.main) : pal.grid);
        }
        cache.prevWifiBars = bars;
    }

    // 3. BLE telemetry lines (MAC + connected devices list, partial redraw on change).
    char bleLines[4][38];
    std::snprintf(bleLines[0], sizeof(bleLines[0]), "MAC:    %s", radio.bleMac);
    if (!radio.bleEnabled) {
        std::snprintf(bleLines[1], sizeof(bleLines[1]), "STATUS: RADIO OFF");
        std::snprintf(bleLines[2], sizeof(bleLines[2]), "DEVICES: 0 CONNECTED");
        bleLines[3][0] = '\0';
    } else {
        std::snprintf(bleLines[1], sizeof(bleLines[1]), "DEVICES: %u CONNECTED (ADV-Sensors)",
                      static_cast<unsigned>(radio.bleConnectedCount));
        if (radio.bleConnectedCount == 0) {
            std::snprintf(bleLines[2], sizeof(bleLines[2]), "  (WAITING FOR BLE PEER)");
            bleLines[3][0] = '\0';
        } else {
            std::snprintf(bleLines[2], sizeof(bleLines[2]), "  #1 %s", radio.blePeers[0]);
            if (radio.bleConnectedCount >= 2) {
                std::snprintf(bleLines[3], sizeof(bleLines[3]), "  #2 %s%s",
                              radio.blePeers[1],
                              radio.bleConnectedCount > 2 ? " (+)" : "");
            } else {
                bleLines[3][0] = '\0';
            }
        }
    }
    drawFieldIfChanged(d, 14, 148, 290, 11, bleLines[0], cache.prevBleLines[0], sizeof(cache.prevBleLines[0]),
                       1.0f, pal.peak, pal.off, firstDraw);
    drawFieldIfChanged(d, 14, 164, 290, 11, bleLines[1], cache.prevBleLines[1], sizeof(cache.prevBleLines[1]),
                       1.0f, pal.main, pal.off, firstDraw);
    drawFieldIfChanged(d, 14, 180, 290, 11, bleLines[2], cache.prevBleLines[2], sizeof(cache.prevBleLines[2]),
                       1.0f, pal.mid, pal.off, firstDraw);
    drawFieldIfChanged(d, 14, 194, 290, 11, bleLines[3], cache.prevBleLines[3], sizeof(cache.prevBleLines[3]),
                       1.0f, pal.mid, pal.off, firstDraw);
}

void SensorsRenderer::renderKeyboardExternal(LovyanGFX& d,
                                             const KeyboardMatrixState& kb,
                                             bool firstDraw,
                                             ExtCache& cache) {
    const PhosphorPalette& pal = kExternalPalette;
    const bool upper = isKeyboardUpperLayer(kb);
    const bool fn = kb.fnActive;

    if (firstDraw) {
        d.drawRect(6, 22, 308, 22, pal.mid);
        cache.prevComboText[0] = '\0';
        cache.prevLayerTag[0] = '\0';
        for (int r = 0; r < kKbRows; ++r) {
            for (int c = 0; c < kKbCols; ++c) {
                cache.prevKeyPressed[r][c] = false;
            }
        }
        cache.prevKeyUpper = !upper;  // Force initial paint of all 56 keys
        cache.prevKeyFn = !fn;
    }

    // 1. Combo & active layer strip (partial redraw only on change).
    const char* layerTag = fn ? "[FN ]" : (upper ? "[ABC]" : "[abc]");
    drawFieldIfChanged(d, 10, 27, 42, 12, layerTag, cache.prevLayerTag, sizeof(cache.prevLayerTag),
                       1.0f, (upper || fn) ? pal.peak : pal.mid, pal.off, firstDraw);
    drawFieldIfChanged(d, 56, 27, 252, 12, kb.comboText, cache.prevComboText, sizeof(cache.prevComboText),
                       1.0f, kb.pressedCount > 0 ? pal.peak : pal.main, pal.off, firstDraw);

    // 2. Per-key dirty redraw: ONLY redraw keys whose pressed state OR displayed legend changed!
    const bool upperChanged = (upper != cache.prevKeyUpper);
    const bool fnChanged = (fn != cache.prevKeyFn);

    for (int r = 0; r < kKbRows; ++r) {
        for (int c = 0; c < kKbCols; ++c) {
            const bool curP = kb.pressed[r][c];
            bool dirty = firstDraw || (curP != cache.prevKeyPressed[r][c]);
            if (!dirty && (upperChanged || fnChanged)) {
                const char* prevLeg = keyDisplayLegend(r, c, cache.prevKeyUpper, cache.prevKeyFn);
                const char* curLeg = keyDisplayLegend(r, c, upper, fn);
                if (std::strcmp(prevLeg, curLeg) != 0) {
                    dirty = true;
                }
                // Always update Aa (Shift) and Fn indicator keys when their layer flips.
                if ((r == 2 && c == 1 && upperChanged) || (r == 2 && c == 0 && fnChanged)) {
                    dirty = true;
                }
            }
            if (dirty) {
                drawSingleKeycap(d, r, c, curP, upper, fn, pal);
                cache.prevKeyPressed[r][c] = curP;
            }
        }
    }
    cache.prevKeyUpper = upper;
    cache.prevKeyFn = fn;
}

void SensorsRenderer::renderExternal(LovyanGFX& d, const SensorsModel& model) {
    ExtCache& cache = extCacheFor(d);
    const bool tabChanged = (!cache.initialized) || (cache.lastTab != model.activeTab);
    if (tabChanged) {
        drawExternalStaticChrome(d, model.activeTab);
        cache.initialized = true;
        cache.lastTab = model.activeTab;
    }

    switch (model.activeTab) {
        case SensorTab::Imu:
            renderImuExternal(d, model.imu, tabChanged, cache);
            break;
        case SensorTab::Mic:
            renderMicExternal(d, model.mic, tabChanged, cache);
            break;
        case SensorTab::Temp:
            renderTempExternal(d, model.temp, tabChanged, cache);
            break;
        case SensorTab::Radio:
            renderRadioExternal(d, model.radio, tabChanged, cache);
            break;
        case SensorTab::Keyboard:
            renderKeyboardExternal(d, model.kb, tabChanged, cache);
            break;
        default:
            break;
    }
}

void SensorsRenderer::renderInternal(LovyanGFX& d, const SensorsModel& model) {
    const PhosphorPalette& pal = kInternalPalette;
    const int w = d.width();
    const int h = d.height();
    const bool tabChanged = (!intInitialized_) || (intLastTab_ != model.activeTab);

    if (tabChanged) {
        d.fillScreen(pal.off);
        d.drawRect(0, 0, w, h, pal.mid);

        // Row 1 (y=4..24): Console-launcher-style 2.5x scrollable tab header
        d.drawLine(16, 6, 8, 14, pal.peak);
        d.drawLine(8, 14, 16, 22, pal.peak);
        d.drawLine(w - 17, 6, w - 9, 14, pal.peak);
        d.drawLine(w - 9, 14, w - 17, 22, pal.peak);

        const char* title = tabLongLabel(model.activeTab);
        const int tw = static_cast<int>(std::strlen(title)) * 15;
        drawTextScaled(d, std::max(22, (w - tw) / 2), 4, title, w - 44, 2.5f, pal.peak, pal.off);

        d.drawFastHLine(1, 28, w - 2, pal.mid);
        d.drawFastHLine(1, 102, w - 2, pal.mid);

        prevIntLine1_[0] = '\0';
        prevIntLine2_[0] = '\0';
        prevIntHint_[0] = '\0';
        intInitialized_ = true;
        intLastTab_ = model.activeTab;
    }

    // Build crisp 2.5x primary & secondary lines (max 15 chars at 2.5x on 240px width).
    char line1[24] = {0};
    char line2[24] = {0};
    const char* hint = "</>:TAB Q:EXIT";

    switch (model.activeTab) {
        case SensorTab::Imu:
            if (model.imu.available) {
                std::snprintf(line1, sizeof(line1), "P%+3.0f R%+3.0f",
                              model.imu.pitchDeg, model.imu.rollDeg);
                std::snprintf(line2, sizeof(line2), "Y%+4.0f deg", model.imu.yawDeg);
            } else {
                std::snprintf(line1, sizeof(line1), "NO BMI270");
                std::snprintf(line2, sizeof(line2), "CHECK I2C");
            }
            break;
        case SensorTab::Mic:
            std::snprintf(line1, sizeof(line1), "%5.1f dB", model.mic.dbFs);
            if (model.mic.dominantHz > 0) {
                std::snprintf(line2, sizeof(line2), "%4u Hz",
                              static_cast<unsigned>(model.mic.dominantHz));
            } else {
                std::snprintf(line2, sizeof(line2), "  -- Hz");
            }
            break;
        case SensorTab::Temp:
            if (model.temp.socValid) {
                std::snprintf(line1, sizeof(line1), "%5.1f C", model.temp.socTempC);
            } else {
                std::snprintf(line1, sizeof(line1), "--.- C");
            }
            if (model.temp.batteryPct >= 0) {
                std::snprintf(line2, sizeof(line2), "BAT %ld%%",
                              static_cast<long>(model.temp.batteryPct));
            } else {
                std::snprintf(line2, sizeof(line2), "SOC TEMP");
            }
            break;
        case SensorTab::Radio:
            std::snprintf(line1, sizeof(line1), "%cWF:%s %ld",
                          model.radio.selectedControl == 0 ? '>' : ' ',
                          model.radio.wifiEnabled ? (model.radio.wifiConnected ? "OK" : "ON") : "--",
                          model.radio.wifiConnected ? static_cast<long>(model.radio.wifiRssi) : 0L);
            std::snprintf(line2, sizeof(line2), "%cBT:%s %u",
                          model.radio.selectedControl == 1 ? '>' : ' ',
                          model.radio.bleEnabled ? "ON" : "--",
                          static_cast<unsigned>(model.radio.bleConnectedCount));
            hint = "ENT:TOG Q:EXIT";
            break;
        case SensorTab::Keyboard:
            std::snprintf(line1, sizeof(line1), "%.14s", model.kb.comboText);
            std::snprintf(line2, sizeof(line2), "CASE: %s",
                          isKeyboardUpperLayer(model.kb) ? "UPPER" : "lower");
            hint = "G0/Fn+TB:NEXT";
            break;
        default:
            break;
    }

    // Only redraw the individual 2.5x text bands whose contents changed!
    drawFieldIfChanged(d, 8, 38, w - 16, 22, line1, prevIntLine1_, sizeof(prevIntLine1_),
                       2.5f, pal.peak, pal.off, tabChanged);
    drawFieldIfChanged(d, 8, 69, w - 16, 22, line2, prevIntLine2_, sizeof(prevIntLine2_),
                       2.5f, pal.main, pal.off, tabChanged);
    drawFieldIfChanged(d, 8, 108, w - 16, 22, hint, prevIntHint_, sizeof(prevIntHint_),
                       2.5f, pal.mid, pal.off, tabChanged);
}

}  // namespace sensors_app
}  // namespace cardputer_os
