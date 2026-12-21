#include "BatteryRenderer.h"

#include "BatteryMath.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace cardputer_os {
namespace battery_app {

namespace {

enum SpritePalIdx : uint8_t {
    kPalOff = 0,
    kPalGrid = 1,
    kPalDim = 2,
    kPalMid = 3,
    kPalMain = 4,
    kPalPeak = 5,
    kPalBlack = 6,
};

constexpr int kViewFrameX = 171;
constexpr int kViewFrameY = 22;
constexpr int kViewFrameW = 144;
constexpr int kViewFrameH = 196;

constexpr int kSpriteX = kViewFrameX + 1;
constexpr int kSpriteY = kViewFrameY + 1;
constexpr int kSpriteW = kViewFrameW - 2;  // 142 px
constexpr int kSpriteH = kViewFrameH - 2;  // 194 px

void drawTextBounded(LovyanGFX& d,
                     int x,
                     int y,
                     const char* text,
                     int maxWidthPx,
                     int scale,
                     uint16_t fg,
                     uint16_t bg) {
    if (!text) return;
    const int s = std::max(1, scale);
    const int charW = 6 * s;
    if (maxWidthPx < charW) return;
    const size_t maxChars = static_cast<size_t>(maxWidthPx / charW);
    char buf[48];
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
    d.setTextSize(s);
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
                        int scale,
                        uint16_t fg,
                        uint16_t bg,
                        bool force) {
    if (!force && std::strcmp(cacheBuf, nextText) == 0) {
        return;
    }
    d.fillRect(x, y, w, h, bg);
    drawTextBounded(d, x, y, nextText, w, scale, fg, bg);
    std::strncpy(cacheBuf, nextText, cacheCap - 1);
    cacheBuf[cacheCap - 1] = '\0';
}

int levelToSegments(int32_t levelPct) {
    if (levelPct <= 0) return 0;
    return std::min(10, static_cast<int>((levelPct + 9) / 10));
}

}  // namespace

BatteryRenderer::~BatteryRenderer() {
    if (spriteReady_) {
        batterySprite_.deleteSprite();
        spriteReady_ = false;
    }
}

void BatteryRenderer::begin() {
    if (!spriteReady_) {
        batterySprite_.setColorDepth(4);
        if (batterySprite_.createSprite(kSpriteW, kSpriteH) != nullptr) {
            batterySprite_.setPaletteColor(kPalOff, kExternalPalette.off);
            batterySprite_.setPaletteColor(kPalGrid, kExternalPalette.grid);
            batterySprite_.setPaletteColor(kPalDim, kExternalPalette.dim);
            batterySprite_.setPaletteColor(kPalMid, kExternalPalette.mid);
            batterySprite_.setPaletteColor(kPalMain, kExternalPalette.main);
            batterySprite_.setPaletteColor(kPalPeak, kExternalPalette.peak);
            batterySprite_.setPaletteColor(kPalBlack, kExternalPalette.black);
            spriteReady_ = true;
        }
    }
    invalidateAll();
}

void BatteryRenderer::invalidateAll() {
    extSurfaces_[0] = nullptr;
    extSurfaces_[1] = nullptr;
    extCaches_[0] = ExtCache{};
    extCaches_[1] = ExtCache{};
    intInitialized_ = false;

    prevIntPct_[0] = '\0';
    prevIntVolt_[0] = '\0';
    prevIntDiag0_[0] = '\0';
    prevIntDiag1_[0] = '\0';
    prevIntBarSegs_ = -1;
}

BatteryRenderer::ExtCache& BatteryRenderer::extCacheFor(const LovyanGFX& d) {
    const void* key = &d;
    for (int i = 0; i < 2; ++i) {
        if (extSurfaces_[i] == key) {
            return extCaches_[i];
        }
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

void BatteryRenderer::drawSegmentedBar(LovyanGFX& d,
                                       int x,
                                       int y,
                                       int w,
                                       int h,
                                       int filledSegments,
                                       const PhosphorPalette& pal) {
    d.drawRect(x, y, w, h, pal.main);
    constexpr int kSegments = 10;
    constexpr int kGap = 2;
    const int innerW = w - 4;
    const int segW = std::max(2, (innerW - (kSegments - 1) * kGap) / kSegments);
    for (int i = 0; i < kSegments; ++i) {
        const int sx = x + 2 + i * (segW + kGap);
        const bool lit = i < filledSegments;
        const uint16_t col = lit ? (i >= 8 ? pal.peak : pal.main) : pal.grid;
        d.fillRect(sx, y + 2, segW, h - 4, col);
    }
}

void BatteryRenderer::drawExternalStaticChrome(LovyanGFX& d, bool imuAvailable) {
    const PhosphorPalette& pal = kExternalPalette;
    const int w = d.width();
    const int h = d.height();

    d.fillScreen(pal.off);
    d.drawRect(0, 0, w, h, pal.mid);

    // Header bar (y=1..17)
    drawTextBounded(d, 6, 5, "BATTERY / TELEMETRY", 180, 1, pal.peak, pal.off);
    drawTextBounded(d, 224, 5, imuAvailable ? "[OK] BMI270" : "[--] NO IMU",
                    90, 1, imuAvailable ? pal.main : pal.mid, pal.off);
    d.drawFastHLine(1, 17, w - 2, pal.mid);

    // Left pane section headers & static metadata (x=6..164)
    drawTextBounded(d, 6, 22, "RAW ADC / GPIO10", 158, 1, pal.peak, pal.off);
    d.drawFastHLine(6, 31, 158, pal.grid);
    drawTextBounded(d, 6, 56, "ADC1 CH9 12b 0-2500mV", 158, 1, pal.mid, pal.off);

    drawTextBounded(d, 6, 70, "VBAT (GPIO10 x2.0)", 158, 1, pal.peak, pal.off);
    d.drawFastHLine(6, 79, 158, pal.grid);

    drawTextBounded(d, 6, 127, "BATTERY LEVEL (%)", 158, 1, pal.peak, pal.off);
    d.drawFastHLine(6, 136, 158, pal.grid);

    drawTextBounded(d, 6, 184, "BMI270 ACCEL", 158, 1, pal.peak, pal.off);
    d.drawFastHLine(6, 193, 158, pal.grid);

    // Right pane 3D wireframe viewport border
    d.drawRect(kViewFrameX, kViewFrameY, kViewFrameW, kViewFrameH, pal.mid);

    // Footer bar (y=222..238)
    d.drawFastHLine(1, h - 18, w - 2, pal.mid);
    d.fillRect(1, h - 17, w - 2, 16, pal.off);
    drawTextBounded(d, 6, h - 13, "R:ZERO YAW  C:CLR MIN/MAX  ESC/Q:HOME",
                    w - 12, 1, pal.mid, pal.off);
}

void BatteryRenderer::renderExternal3DBattery(LovyanGFX& d, const BatteryModel& model) {
    if (!spriteReady_) return;

    const int32_t displayPct =
        model.telemetry.valid ? model.telemetry.apiLevelPct : 0;

    ProjectedBattery3D proj{};
    projectBattery3D(model.imu.pitchDeg,
                     model.imu.rollDeg,
                     model.imu.yawDeg,
                     model.imu.swayX,
                     model.imu.swayY,
                     displayPct,
                     kSpriteW / 2,
                     kSpriteH / 2 + 4,
                     54.0f,
                     proj);

    batterySprite_.fillScreen(kPalOff);

    // Subtle PHOSPHOR/83 corner reticle marks inside viewport.
    batterySprite_.drawFastHLine(4, 4, 8, kPalDim);
    batterySprite_.drawFastVLine(4, 4, 8, kPalDim);
    batterySprite_.drawFastHLine(kSpriteW - 12, 4, 8, kPalDim);
    batterySprite_.drawFastVLine(kSpriteW - 5, 4, 8, kPalDim);
    batterySprite_.drawFastHLine(4, kSpriteH - 5, 8, kPalDim);
    batterySprite_.drawFastVLine(4, kSpriteH - 12, 8, kPalDim);
    batterySprite_.drawFastHLine(kSpriteW - 12, kSpriteH - 5, 8, kPalDim);
    batterySprite_.drawFastVLine(kSpriteW - 5, kSpriteH - 12, 8, kPalDim);

    // Floor reference crosshairs underneath the 3D cell.
    batterySprite_.drawLine(proj.floorCrossA0.x, proj.floorCrossA0.y,
                            proj.floorCrossA1.x, proj.floorCrossA1.y, kPalGrid);
    batterySprite_.drawLine(proj.floorCrossB0.x, proj.floorCrossB0.y,
                            proj.floorCrossB1.x, proj.floorCrossB1.y, kPalGrid);

    // Depth-sorted 3D wireframe edges painted back-to-front.
    const size_t halfCount = proj.edgeCount / 2;
    for (size_t i = 0; i < proj.edgeCount; ++i) {
        const WireEdge& e = proj.edges[i];
        const bool isFront = (i >= halfCount);
        uint8_t col = kPalMid;
        switch (e.kind) {
            case WireEdgeKind::Body:
                col = e.highlight ? (isFront ? kPalPeak : kPalMain)
                                  : (isFront ? kPalMain : kPalDim);
                break;
            case WireEdgeKind::Terminal:
                col = isFront ? kPalPeak : kPalMain;
                break;
            case WireEdgeKind::Charge:
                col = e.highlight ? kPalPeak : (isFront ? kPalMain : kPalMid);
                break;
            case WireEdgeKind::Tick:
                col = kPalMid;
                break;
        }
        batterySprite_.drawLine(e.a.x, e.a.y, e.b.x, e.b.y, col);
    }

    // Crisp '+' marker projected above the positive terminal cap.
    const int px = proj.plusCenter.x;
    const int py = proj.plusCenter.y;
    if (px >= 6 && px < kSpriteW - 6 && py >= 16 && py < kSpriteH - 16) {
        batterySprite_.drawFastHLine(px - 3, py, 7, kPalPeak);
        batterySprite_.drawFastVLine(px, py - 3, 7, kPalPeak);
    }

    // Viewport labels (top-left & bottom corners).
    batterySprite_.setFont(&fonts::Font0);
    batterySprite_.setTextWrap(false);
    batterySprite_.setTextSize(1);
    batterySprite_.setTextColor(kPalPeak, kPalOff);
    batterySprite_.setCursor(8, 7);
    batterySprite_.print("3D CELL");

    batterySprite_.setTextColor(kPalMid, kPalOff);
    batterySprite_.setCursor(kSpriteW - 44, 7);
    batterySprite_.print(model.imu.available ? "ACCEL" : "FIXED");

    char pctBadge[12];
    if (model.telemetry.valid) {
        std::snprintf(pctBadge, sizeof(pctBadge), "CHG %3ld%%",
                      static_cast<long>(displayPct));
    } else {
        std::snprintf(pctBadge, sizeof(pctBadge), "CHG ---%%");
    }
    batterySprite_.setTextColor(kPalMain, kPalOff);
    batterySprite_.setCursor(8, kSpriteH - 14);
    batterySprite_.print(pctBadge);

    batterySprite_.pushSprite(&d, kSpriteX, kSpriteY);
}

void BatteryRenderer::renderExternal(LovyanGFX& d, const BatteryModel& model) {
    const PhosphorPalette& pal = kExternalPalette;
    ExtCache& cache = extCacheFor(d);
    const bool firstDraw = !cache.initialized || (cache.prevImuAvail != model.imu.available);
    if (firstDraw) {
        drawExternalStaticChrome(d, model.imu.available);
        cache.initialized = true;
        cache.prevImuAvail = model.imu.available;
    }

    const BatteryTelemetry& t = model.telemetry;

    // Left pane: RAW ADC / GPIO10
    char l0[28];
    char l1[28];
    if (t.valid) {
        std::snprintf(l0, sizeof(l0), "AVG : %4u mV (16x)",
                      static_cast<unsigned>(t.rawPinAvgMv));
        std::snprintf(l1, sizeof(l1), "INST: %4u mV eFUSE",
                      static_cast<unsigned>(t.rawPinInstMv));
    } else {
        std::snprintf(l0, sizeof(l0), "AVG : ---- mV (16x)");
        std::snprintf(l1, sizeof(l1), "INST: ---- mV eFUSE");
    }
    drawFieldIfChanged(d, 6, 34, 158, 10, l0, cache.prevLines[0], sizeof(cache.prevLines[0]),
                       1, pal.main, pal.off, firstDraw);
    drawFieldIfChanged(d, 6, 45, 158, 10, l1, cache.prevLines[1], sizeof(cache.prevLines[1]),
                       1, pal.main, pal.off, firstDraw);

    // Left pane: VBAT (GPIO10 x2.0)
    char bigVolt[12];
    char l2[28];
    char l3[28];
    char l4[28];
    if (t.valid) {
        const int32_t displayMv = (t.avgVoltageMv > 0) ? t.avgVoltageMv : t.apiVoltageMv;
        const int32_t voltsWhole = displayMv / 1000;
        const int32_t voltsFrac = (std::abs(displayMv) % 1000) / 10;
        std::snprintf(bigVolt, sizeof(bigVolt), "%ld.%02ldV",
                      static_cast<long>(voltsWhole), static_cast<long>(voltsFrac));
        std::snprintf(l2, sizeof(l2), "%4ld mV", static_cast<long>(displayMv));
        std::snprintf(l3, sizeof(l3), "API : %4ld mV (x2.0)",
                      static_cast<long>(t.apiVoltageMv));
        std::snprintf(l4, sizeof(l4), "MIN/MAX:%4ld/%4ldmV",
                      static_cast<long>(t.minVoltageMv),
                      static_cast<long>(t.maxVoltageMv));
    } else {
        std::snprintf(bigVolt, sizeof(bigVolt), "-.--V");
        std::snprintf(l2, sizeof(l2), "---- mV");
        std::snprintf(l3, sizeof(l3), "API : ---- mV (x2.0)");
        std::snprintf(l4, sizeof(l4), "MIN/MAX:----/----mV");
    }
    drawFieldIfChanged(d, 6, 83, 74, 16, bigVolt, cache.prevBigVolt, sizeof(cache.prevBigVolt),
                       2, pal.peak, pal.off, firstDraw);
    drawFieldIfChanged(d, 82, 87, 82, 10, l2, cache.prevLines[2], sizeof(cache.prevLines[2]),
                       1, pal.main, pal.off, firstDraw);
    drawFieldIfChanged(d, 6, 102, 158, 10, l3, cache.prevLines[3], sizeof(cache.prevLines[3]),
                       1, pal.main, pal.off, firstDraw);
    drawFieldIfChanged(d, 6, 113, 158, 10, l4, cache.prevLines[4], sizeof(cache.prevLines[4]),
                       1, pal.mid, pal.off, firstDraw);

    // Left pane: BATTERY LEVEL (%)
    char bigPct[10];
    char l5[28];
    char l6[28];
    if (t.valid) {
        std::snprintf(bigPct, sizeof(bigPct), "%3ld%%", static_cast<long>(t.apiLevelPct));
        std::snprintf(l5, sizeof(l5), "M5  :%3ld%% (mv-3300)/8",
                      static_cast<long>(t.apiLevelPct));
        std::snprintf(l6, sizeof(l6), "EST :%3ld%% LIPO CURVE",
                      static_cast<long>(t.lipoOcvPct));
    } else {
        std::snprintf(bigPct, sizeof(bigPct), "---%%");
        std::snprintf(l5, sizeof(l5), "M5  :---%% (mv-3300)/8");
        std::snprintf(l6, sizeof(l6), "EST :---%% LIPO CURVE");
    }
    drawFieldIfChanged(d, 6, 140, 52, 16, bigPct, cache.prevBigPct, sizeof(cache.prevBigPct),
                       2, pal.peak, pal.off, firstDraw);
    const int segs = t.valid ? levelToSegments(t.apiLevelPct) : 0;
    if (firstDraw || segs != cache.prevBarSegs) {
        drawSegmentedBar(d, 60, 141, 102, 13, segs, pal);
        cache.prevBarSegs = segs;
    }
    drawFieldIfChanged(d, 6, 159, 158, 10, l5, cache.prevLines[5], sizeof(cache.prevLines[5]),
                       1, pal.main, pal.off, firstDraw);
    drawFieldIfChanged(d, 6, 170, 158, 10, l6, cache.prevLines[6], sizeof(cache.prevLines[6]),
                       1, pal.mid, pal.off, firstDraw);

    // Left pane: BMI270 ACCEL
    char l7[28];
    char l8[28];
    if (model.imu.available) {
        std::snprintf(l7, sizeof(l7), "P:%+5.1f R:%+5.1f deg",
                      model.imu.pitchDeg, model.imu.rollDeg);
        std::snprintf(l8, sizeof(l8), "G:%+5.2f %+5.2f %+5.2f",
                      model.imu.ax, model.imu.ay, model.imu.az);
    } else {
        std::snprintf(l7, sizeof(l7), "IMU NOT DETECTED");
        std::snprintf(l8, sizeof(l8), "3D VIEW STATIC");
    }
    drawFieldIfChanged(d, 6, 196, 158, 10, l7, cache.prevLines[7], sizeof(cache.prevLines[7]),
                       1, pal.main, pal.off, firstDraw);
    drawFieldIfChanged(d, 6, 207, 158, 10, l8, cache.prevLines[8], sizeof(cache.prevLines[8]),
                       1, pal.mid, pal.off, firstDraw);

    // Right pane: Live 3D wireframe battery driven by accelerometer.
    renderExternal3DBattery(d, model);
}

void BatteryRenderer::drawInternalStaticChrome(LovyanGFX& d) {
    const PhosphorPalette& pal = kInternalPalette;
    const int w = d.width();
    const int h = d.height();

    d.fillScreen(pal.off);
    drawTextBounded(d, 6, 3, "BATTERY", 140, 2, pal.peak, pal.off);
    drawTextBounded(d, w - 46, 7, "GPIO10", 42, 1, pal.mid, pal.off);
    d.drawFastHLine(0, 21, w, pal.mid);

    d.drawFastHLine(0, h - 18, w, pal.mid);
    drawTextBounded(d, 6, h - 13, "R:ZERO  C:CLR  ESC/Q:HOME", w - 12, 1, pal.mid, pal.off);
}

void BatteryRenderer::renderInternal(LovyanGFX& d, const BatteryModel& model) {
    const PhosphorPalette& pal = kInternalPalette;
    const bool firstDraw = !intInitialized_;
    if (firstDraw) {
        drawInternalStaticChrome(d);
        intInitialized_ = true;
    }

    const BatteryTelemetry& t = model.telemetry;
    char pctText[10];
    char voltText[22];
    char diag0[36];
    char diag1[36];

    if (t.valid) {
        const int32_t mv = t.apiVoltageMv;
        const int32_t vWhole = mv / 1000;
        const int32_t vFrac = (std::abs(mv) % 1000) / 10;
        std::snprintf(pctText, sizeof(pctText), "%3ld%%", static_cast<long>(t.apiLevelPct));
        std::snprintf(voltText, sizeof(voltText), "%ld.%02ldV  %4ldmV",
                      static_cast<long>(vWhole), static_cast<long>(vFrac),
                      static_cast<long>(mv));
        std::snprintf(diag0, sizeof(diag0), "ADC10:%4umV  LIPO:%3ld%%",
                      static_cast<unsigned>(t.rawPinAvgMv),
                      static_cast<long>(t.lipoOcvPct));
    } else {
        std::snprintf(pctText, sizeof(pctText), "---%%");
        std::snprintf(voltText, sizeof(voltText), "-.--V  ----mV");
        std::snprintf(diag0, sizeof(diag0), "ADC10:----mV  LIPO:---%%");
    }

    if (model.imu.available) {
        std::snprintf(diag1, sizeof(diag1), "TILT P:%+5.1f R:%+5.1f",
                      model.imu.pitchDeg, model.imu.rollDeg);
    } else {
        std::snprintf(diag1, sizeof(diag1), "IMU: NOT AVAILABLE");
    }

    drawFieldIfChanged(d, 6, 28, 76, 24, pctText, prevIntPct_, sizeof(prevIntPct_),
                       3, pal.peak, pal.off, firstDraw);

    const int segs = t.valid ? levelToSegments(t.apiLevelPct) : 0;
    if (firstDraw || segs != prevIntBarSegs_) {
        drawSegmentedBar(d, 90, 31, 144, 18, segs, pal);
        prevIntBarSegs_ = segs;
    }

    drawFieldIfChanged(d, 6, 60, 228, 16, voltText, prevIntVolt_, sizeof(prevIntVolt_),
                       2, pal.main, pal.off, firstDraw);
    drawFieldIfChanged(d, 6, 86, 228, 10, diag0, prevIntDiag0_, sizeof(prevIntDiag0_),
                       1, pal.main, pal.off, firstDraw);
    drawFieldIfChanged(d, 6, 99, 228, 10, diag1, prevIntDiag1_, sizeof(prevIntDiag1_),
                       1, pal.mid, pal.off, firstDraw);
}

}  // namespace battery_app
}  // namespace cardputer_os
