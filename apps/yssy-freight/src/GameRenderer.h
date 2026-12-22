#pragma once

#include <M5GFX.h>
#include <cmath>
#include <cstdio>

#include "GameTypes.h"
#include "Palette.h"
#include "PlaneSprite.h"
#include "TitleBanner.h"

namespace yssy {

// Full-colour 16-bit RGB565 dual-display renderer:
// - Title Screen: True 320x240 pixel-art UPS Boeing 747-8F over Sydney Harbour
//   stored in PROGMEM (0 bytes RAM!), dirty-band blink on PUSH SPACE TO START only.
// - Gameplay External (320x240 ILI9341): 2 DMA-synced 320x120 16-bit RGB565 bands
//   with d.waitDMA() after every pushSprite so SPI3 DMA NEVER reads clobbered RAM!
// - Internal (240x135 ST7789): Full-frame 240x135 16-bit RGB565 off-screen sprite
//   pushed atomically with waitDisplay() -> ZERO flicker!
class GameRenderer {
public:
    static constexpr int kBandH = 120; // 240 / 120 = 2 exact bands: 0, 120

    void begin() {
        band_.setColorDepth(16);
        bandReady_ = (band_.createSprite(kExtW, kBandH) != nullptr);

        intBuf_.setColorDepth(16);
        intReady_ = (intBuf_.createSprite(kIntW, kIntH) != nullptr);

        titlePainted_ = false;
        lastBlinkOn_ = false;
        lastMode_ = GameMode::GameOver; // force clean initial paint
    }

    void renderExternal(LovyanGFX& d, const GameState& s) {
        // TITLE SCREEN: Push full PROGMEM artwork once, then only update the prompt bar!
        if (s.mode == GameMode::Title) {
            const bool blinkOn = (fmodf(s.animTime, 1.25f) < 0.88f);
            if (!titlePainted_ || lastMode_ != GameMode::Title) {
                d.setSwapBytes(true);
                d.pushImage(0, 0, kBannerW, kBannerH, kTitleBanner);
                d.waitDMA();
                d.setSwapBytes(false);
                drawTitleBadge(d);
                drawTitlePrompt(d, blinkOn);
                d.waitDMA();
                titlePainted_ = true;
                lastBlinkOn_ = blinkOn;
                lastMode_ = GameMode::Title;
            } else if (blinkOn != lastBlinkOn_) {
                drawTitlePrompt(d, blinkOn);
                d.waitDMA();
                lastBlinkOn_ = blinkOn;
            }
            return;
        }

        // Entering gameplay: mark title dirty so returning to Title repaints cleanly
        titlePainted_ = false;
        lastMode_ = s.mode;

        const TimeTheme& th = kThemes[s.themeIdx & 3];
        int sx = 0, sy = 0;
        if (s.shakeTimer > 0.0f) {
            const float m = s.shakeMag * (s.shakeTimer * 3.0f > 1.0f ? 1.0f : s.shakeTimer * 3.0f);
            sx = static_cast<int>(sinf(s.animTime * 90.0f) * m);
            sy = static_cast<int>(cosf(s.animTime * 77.0f) * m);
        }

        if (!bandReady_) {
            renderScene(d, s, th, 0, kExtH, sx, sy);
            return;
        }

        // CRITICAL: waitDMA() after EVERY pushSprite before reusing band_!
        // Prevents ESP32-S3 SPI3 DMA from reading overwritten/blacked-out RAM.
        for (int by = 0; by < kExtH; by += kBandH) {
            renderScene(band_, s, th, by, kBandH, sx, sy);
            band_.pushSprite(&d, 0, by);
            d.waitDMA();
        }
    }

    void renderInternal(LovyanGFX& d, const GameState& s) {
        LovyanGFX& dst = intReady_ ? static_cast<LovyanGFX&>(intBuf_) : d;
        if (!intReady_) d.startWrite();
        drawCockpitPanel(dst, s);
        if (intReady_) {
            intBuf_.pushSprite(&d, 0, 0);
            d.waitDMA();
        } else {
            d.endWrite();
        }
    }

private:
    LGFX_Sprite band_{};
    bool bandReady_ = false;
    LGFX_Sprite intBuf_{};
    bool intReady_ = false;
    bool titlePainted_ = false;
    bool lastBlinkOn_ = false;
    GameMode lastMode_ = GameMode::GameOver;

    // Compact arcade marquee badge tucked cleanly in open top-left sky
    static void drawTitleBadge(LovyanGFX& d) {
        d.fillRoundRect(8, 8, 122, 24, 4, col::PanelBg);
        d.drawRoundRect(8, 8, 122, 24, 4, col::GoldBright);
        d.setFont(&fonts::Font0);
        d.setTextSize(2);
        d.setTextColor(col::Outline);
        d.setCursor(16, 14);
        d.print("YSSY:748");
        d.setTextColor(col::GoldBright);
        d.setCursor(15, 13);
        d.print("YSSY:748");
    }

    // Dirty-region update for the single gently-pulsing arcade prompt
    static void drawTitlePrompt(LovyanGFX& d, bool visible) {
        constexpr int px = 68, py = 206, pw = 184, ph = 24;
        if (visible) {
            d.fillRoundRect(px, py, pw, ph, 5, col::PanelBg);
            d.drawRoundRect(px, py, pw, ph, 5, col::GoldBright);
            d.setFont(&fonts::Font0);
            d.setTextSize(1);
            d.setTextColor(col::Outline);
            d.setCursor(px + 31, py + 9);
            d.print("PUSH SPACE TO START");
            d.setTextColor(col::GoldBright);
            d.setCursor(px + 30, py + 8);
            d.print("PUSH SPACE TO START");
        } else {
            // Restore exact underlying banner pixels cleanly!
            d.setSwapBytes(true);
            for (int row = 0; row < ph; ++row) {
                d.pushImage(px, py + row, pw, 1, &kTitleBanner[(py + row) * kBannerW + px]);
            }
            d.setSwapBytes(false);
        }
    }

    static void drawCockpitPanel(LovyanGFX& d, const GameState& s) {
        const TimeTheme& th = kThemes[s.themeIdx & 3];

        // Header bar
        d.fillRect(0, 0, kIntW, 18, col::PanelBg);
        d.drawFastHLine(0, 18, kIntW, col::PanelHi);
        d.setFont(&fonts::Font0);
        d.setTextSize(1);
        d.setTextWrap(false);
        d.setTextColor(col::GoldBright, col::PanelBg);
        d.setCursor(6, 5);
        d.print("SYD-748 // YSSY");

        d.setTextColor(th.sunHalo, col::PanelBg);
        d.setCursor(136, 5);
        d.printf("S%lu %s", static_cast<unsigned long>(s.sector), th.shortCode);
        d.setTextColor(s.muted ? col::NavRed : col::NavGreen, col::PanelBg);
        d.setCursor(208, 5);
        d.print(s.muted ? "MUTE" : "SFX ");

        d.fillRect(0, 19, kIntW, 100, col::PanelBg);

        // Live Botany Bay tactical radar
        const int rx = 48, ry = 67, rr = 40;
        d.fillCircle(rx, ry, rr + 3, col::PanelBezel);
        d.fillCircle(rx, ry, rr, col::RadarBg);
        d.drawCircle(rx, ry, rr, col::RadarGrid);
        d.drawCircle(rx, ry, rr / 2, col::RadarGrid);
        d.drawFastHLine(rx - rr, ry, rr * 2, col::RadarGrid);
        d.drawFastVLine(rx, ry - rr, rr * 2, col::RadarGrid);

        const float sw = s.animTime * 2.1f;
        const int swx = rx + static_cast<int>(cosf(sw) * (rr - 2));
        const int swy = ry + static_cast<int>(sinf(sw) * (rr - 2));
        d.drawLine(rx, ry, swx, swy, col::RadarSweep);

        const int px = rx - 14 + static_cast<int>((s.planeX / 320.0f) * 28.0f);
        const int py = ry - 26 + static_cast<int>((s.planeY / 180.0f) * 52.0f);
        d.fillRect(px - 2, py - 2, 4, 4, col::GoldBright);

        for (int i = 0; i < kMaxEntities; ++i) {
            const Entity& e = s.entities[i];
            if (!e.active) continue;
            const int ex = rx - 30 + static_cast<int>((e.x / 350.0f) * 64.0f);
            const int ey = ry - 28 + static_cast<int>((e.y / 180.0f) * 56.0f);
            if ((ex - rx) * (ex - rx) + (ey - ry) * (ey - ry) <= (rr - 4) * (rr - 4)) {
                uint16_t bc = col::NavRed;
                if (e.kind == EntityKind::CargoPod)   bc = col::GoldBright;
                else if (e.kind == EntityKind::FuelCell)   bc = col::FuelCyan;
                else if (e.kind == EntityKind::ChronoRing) bc = col::White;
                d.fillRect(ex - 1, ey - 1, 3, 3, bc);
            }
        }

        const int ax = 98;
        d.setTextColor(col::Cream, col::PanelBg);
        d.setCursor(ax, 24);
        d.printf("SCORE %06lu", static_cast<unsigned long>(s.score));
        d.setTextColor(col::AmberDim, col::PanelBg);
        d.setCursor(ax, 34);
        d.printf("BEST  %06lu", static_cast<unsigned long>(s.highScore));

        d.setTextColor(col::Cream, col::PanelBg);
        d.setCursor(ax, 48);
        d.print("HULL");
        for (int h = 0; h < s.maxHull; ++h) {
            const uint16_t c = (h < s.hull) ? col::NavGreen : col::PanelBezel;
            d.fillRoundRect(ax + 34 + h * 18, 46, 14, 9, 2, c);
        }

        d.setTextColor(col::Cream, col::PanelBg);
        d.setCursor(ax, 62);
        d.print("FUEL");
        d.drawRect(ax + 34, 61, 96, 8, col::PanelHi);
        const int fw = static_cast<int>((s.fuel / 100.0f) * 94.0f);
        if (fw > 0) d.fillRect(ax + 35, 62, fw, 6, (s.fuel < 28.0f) ? col::NavRed : col::FuelCyan);

        d.setTextColor(col::Cream, col::PanelBg);
        d.setCursor(ax, 76);
        d.print("FLAR");
        d.drawRect(ax + 34, 75, 96, 8, col::PanelHi);
        const int flw = static_cast<int>((s.flareCharge / 100.0f) * 94.0f);
        if (flw > 0) d.fillRect(ax + 35, 76, flw, 6, (s.flareCharge >= 100.0f) ? col::GoldBright : col::FlareOrange);

        d.setTextColor(col::Cream, col::PanelBg);
        d.setCursor(ax, 91);
        d.print("PAPI");
        const int reds = s.papiRedCount();
        for (int p = 0; p < 4; ++p) {
            d.fillCircle(ax + 40 + p * 12, 94, 4, (p < reds) ? col::NavRed : col::White);
        }
        d.setTextColor(col::GoldBright, col::PanelBg);
        d.setCursor(ax + 92, 91);
        d.printf("x%u", s.combo);

        const float prog = (s.mode == GameMode::Landing || s.mode == GameMode::SectorClear)
                               ? 1.0f
                               : (s.sectorDist / (s.sectorLength > 1.0f ? s.sectorLength : 1.0f));
        d.setTextColor(col::AmberHud, col::PanelBg);
        d.setCursor(ax, 105);
        d.printf(s.mode == GameMode::Landing ? "FINAL RWY 34L" : "DIST %3d%%",
                 static_cast<int>(prog * 100.0f));

        d.drawFastHLine(0, 119, kIntW, col::PanelBezel);
        d.fillRect(0, 120, kIntW, 15, col::Black);
        d.setTextColor(col::AmberDim, col::Black);
        d.setCursor(4, 124);
        d.print("ARW/WASD FLY  SPC FLARE  M MUTE  ESC EXIT");
    }

    static void drawSkyAndStars(LovyanGFX& d, const TimeTheme& th, const GameState& s, int by, int bh) {
        const int skyEnd = kHorizonY;
        const int y0 = by;
        const int y1 = (by + bh < skyEnd) ? (by + bh) : skyEnd;

        const bool flash = (s.lightningFlash > 0.05f);
        const uint8_t flashAmt = flash ? static_cast<uint8_t>(s.lightningFlash * 150.0f) : 0;
        for (int y = y0; y < y1; ++y) {
            const int ly = y - by;
            uint16_t c0 = sampleSkyDithered(th, 0, y, skyEnd);
            uint16_t c1 = sampleSkyDithered(th, 2, y, skyEnd);
            if (flash) {
                c0 = blend565(c0, col::Lightning, flashAmt);
                c1 = blend565(c1, col::Lightning, flashAmt);
            }
            // Fill full row with base colour, then stamp alternating dither pairs only if different
            d.drawFastHLine(0, ly, kExtW, c0);
            if (c1 != c0) {
                for (int x = 2; x < kExtW; x += 4) {
                    d.drawPixel(x, ly, c1);
                    d.drawPixel(x + 1, ly, c1);
                }
            }
        }

        if (th.starAlpha > 20) {
            static constexpr int16_t kStars[][2] = {
                {18,14},{42,28},{66,12},{95,38},{124,18},{148,44},{176,16},{204,32},
                {232,12},{264,26},{292,18},{308,42},{28,58},{78,66},{134,54},{188,62},
                {252,52},{284,68},{52,84},{112,78},{166,86},{222,74},{276,88},{14,40}
            };
            for (size_t i = 0; i < sizeof(kStars) / sizeof(kStars[0]); ++i) {
                const int sx = kStars[i][0];
                const int sy = kStars[i][1] - by;
                if (sy < 0 || sy >= bh || kStars[i][1] >= kHorizonY) continue;
                const float tw = 0.55f + 0.45f * sinf(s.animTime * 2.5f + i * 1.7f);
                const uint8_t a = static_cast<uint8_t>(th.starAlpha * tw);
                if (a > 75) {
                    const uint16_t sc = blend565(th.sky[0], col::White, a);
                    d.drawPixel(sx, sy, sc);
                    if (a > 190 && (i % 3 == 0)) d.drawPixel(sx + 1, sy, sc);
                }
            }
        }
    }

    static void drawSunOrMoon(LovyanGFX& d, const TimeTheme& th, int by, int bh, int sx, int sy) {
        const int cx = 236 + sx;
        const int cy = (th.isNight ? 62 : 126) + sy - by;
        if (cy < -58 || cy > bh + 58) return;

        d.fillCircle(cx, cy, th.isNight ? 28 : 48, th.sunOuter);
        d.fillCircle(cx, cy, th.isNight ? 20 : 34, th.sunHalo);
        d.fillCircle(cx, cy, th.isNight ? 13 : 22, th.sunCore);

        if (!th.isNight) {
            for (int ry = 2; ry <= 20; ry += 4) {
                const int lineY = cy + ry;
                if (lineY >= 0 && lineY < bh && (lineY + by) < kHorizonY) {
                    d.drawFastHLine(cx - 24, lineY, 48, th.sky[4]);
                }
            }
        } else {
            d.fillCircle(cx - 4, cy - 3, 2, th.sunHalo);
            d.fillCircle(cx + 3, cy + 4, 3, th.sunHalo);
        }
    }

    static void drawClouds(LovyanGFX& d, const TimeTheme& th, float scroll, int by, int bh) {
        if (by > 142 || by + bh < 22) return;
        const int off = static_cast<int>(scroll * 0.16f) % 360;
        const int defs[][3] = {{40, 58, 22}, {158, 46, 26}, {262, 76, 18}, {320, 54, 24}};
        for (int i = 0; i < 4; ++i) {
            int cx = defs[i][0] - off;
            if (cx < -50) cx += 360;
            const int cy = defs[i][1] - by;
            const int r = defs[i][2];
            if (cy < -r - 8 || cy > bh + r) continue;

            d.fillRoundRect(cx - r, cy + 2, r * 2 + 12, r / 2 + 4, 5, th.cloudShade);
            d.fillCircle(cx - r / 2, cy, r / 2 + 2, th.cloudMid);
            d.fillCircle(cx + 2, cy - r / 3, r / 2 + 5, th.cloudMid);
            d.fillCircle(cx + r / 2 + 4, cy + 1, r / 2, th.cloudMid);
            d.fillCircle(cx + 2, cy - r / 3 - 2, r / 2 + 2, th.cloudLit);
            d.fillCircle(cx - r / 2 + 1, cy - 2, r / 2 - 2, th.cloudLit);
        }
    }

    static void drawSydneySkyline(LovyanGFX& d, const TimeTheme& th, const GameState& s, int by, int bh) {
        if (by >= kHorizonY || by + bh < 92) return;
        const int hor = kHorizonY - by;
        const int off = static_cast<int>(s.scrollDist * 0.22f) % 420;

        for (int rep = -1; rep <= 1; ++rep) {
            const int ox = -off + rep * 420;
            if (ox <= -420 || ox >= 320) continue;

            const int bldgs[][2] = {
                {10, 42}, {26, 28}, {46, 54}, {66, 36}, {82, 46},
                {104, 30}, {122, 62}, {140, 38}, {275, 44}, {296, 32},
                {314, 52}, {336, 36}, {360, 48}, {384, 30}
            };
            for (size_t i = 0; i < sizeof(bldgs) / sizeof(bldgs[0]); ++i) {
                const int bx = ox + bldgs[i][0];
                const int bht = bldgs[i][1];
                d.fillRect(bx, hor - bht, 14, bht, th.skylineFar);
                for (int wy = hor - bht + 5; wy < hor - 4; wy += 6) {
                    if (wy >= -2 && wy < bh + 2 && (wy + by) < kHorizonY) {
                        if (((i * 7 + wy) & 3) != 0) d.fillRect(bx + 3, wy, 2, 2, th.windowLit);
                        if (((i * 3 + wy) & 2) == 0) d.fillRect(bx + 8, wy, 2, 2, th.windowLit);
                    }
                }
            }

            // Sydney Tower Eye
            const int tx = ox + 129;
            d.drawFastVLine(tx, hor - 84, 24, th.skylineNear);
            d.fillRoundRect(tx - 5, hor - 66, 11, 7, 2, th.skylineNear);
            d.fillRect(tx - 3, hor - 64, 7, 2, col::GoldBright);
            if (static_cast<int>(s.animTime * 2.0f) & 1) {
                d.fillCircle(tx, hor - 85, 2, col::NavRed);
            }

            // Sydney Harbour Bridge
            const int brX = ox + 162, brW = 86;
            d.fillRect(brX, hor - 30, 8, 30, th.skylineNear);
            d.fillRect(brX + brW - 8, hor - 30, 8, 30, th.skylineNear);
            d.fillRect(brX - 4, hor - 16, brW + 8, 3, th.skylineNear);
            for (int px = 6; px <= brW - 6; px += 2) {
                const float t = (static_cast<float>(px - brW / 2) / (brW / 2 - 4));
                const int archY = hor - 42 + static_cast<int>(t * t * 24.0f);
                d.fillRect(brX + px, archY, 2, 2, th.skylineNear);
                d.fillRect(brX + px, archY + 4, 2, 1, th.skylineNear);
                if (px % 8 == 0 && archY < hor - 16) {
                    d.drawFastVLine(brX + px, archY, (hor - 16) - archY, th.skylineFar);
                }
                if (px % 10 == 0) d.drawPixel(brX + px, hor - 18, col::GoldBright);
            }

            // Sydney Opera House
            const int opX = ox + 248;
            d.fillRect(opX, hor - 5, 36, 5, th.skylineNear);
            const uint16_t sailCol = blend565(th.skylineFar, col::Cream, th.isNight ? 95 : 185);
            d.fillTriangle(opX + 2, hor - 5, opX + 12, hor - 20, opX + 16, hor - 5, sailCol);
            d.fillTriangle(opX + 11, hor - 5, opX + 21, hor - 25, opX + 26, hor - 5, sailCol);
            d.fillTriangle(opX + 21, hor - 5, opX + 29, hor - 17, opX + 34, hor - 5, sailCol);
            d.fillRect(opX + 14, hor - 8, 9, 3, col::GoldBright);
        }
    }

    static void drawWaterAndAirport(LovyanGFX& d, const TimeTheme& th, const GameState& s, int by, int bh) {
        const int y0 = (by > kHorizonY) ? by : kHorizonY;
        const int y1 = by + bh;
        if (y1 <= kHorizonY) return;

        for (int y = y0; y < y1; ++y) {
            const int ly = y - by;
            const int depth = y - kHorizonY;
            uint16_t wc = blend565(th.waterMid, th.waterDeep, static_cast<uint8_t>((depth * 255) / (kExtH - kHorizonY)));
            if ((y + static_cast<int>(s.animTime * 4.0f)) % 6 == 0) {
                wc = blend565(wc, th.waterReflect, 45);
            }
            d.drawFastHLine(0, ly, kExtW, wc);

            const float sway = sinf(s.animTime * 3.2f + depth * 0.25f) * (3.0f + depth * 0.1f);
            const int rw = 10 + (depth * 3) / 4;
            const int rx = 236 + static_cast<int>(sway) - rw / 2;
            if ((depth % 3) != 1) d.drawFastHLine(rx, ly, rw, th.waterReflect);
            if ((depth % 5) == 0) d.drawFastHLine(rx + rw / 4, ly, rw / 2, th.waterSparkle);
        }

        if (kHorizonY >= by && kHorizonY < by + bh) {
            d.drawFastHLine(0, kHorizonY - by, kExtW, th.seawall);
            d.drawFastHLine(0, kHorizonY - by + 1, kExtW, col::Black);
        }

        const int lightOff = static_cast<int>(s.scrollDist * 0.9f) % 24;
        const int ly = kHorizonY - by + 3;
        if (ly >= 0 && ly < bh) {
            for (int lx = -lightOff; lx < kExtW; lx += 24) {
                d.fillRect(lx, ly, 3, 2, col::GoldBright);
            }
        }

        // Runway 34L + live 4-light PAPI
        if (s.mode == GameMode::Landing || s.mode == GameMode::SectorClear) {
            const int rx = static_cast<int>(s.runwayX);
            const int ry = kRunwayY - by;
            if (ry > -40 && ry < bh + 40) {
                d.fillRect(rx - 10, ry - 4, 320, 42, col::GrassDark);
                d.fillRect(rx - 6, ry - 2, 316, 4, col::GrassEdge);
                d.fillRect(rx, ry + 2, 310, 30, col::Asphalt);
                d.drawFastHLine(rx, ry + 2, 310, col::AsphaltLight);
                d.drawFastHLine(rx, ry + 31, 310, col::White);
                for (int gy = 4; gy <= 28; gy += 6) d.fillRect(rx + 2, ry + gy, 3, 3, col::NavGreen);
                for (int ky = 5; ky <= 25; ky += 5) d.fillRect(rx + 8, ry + ky, 14, 3, col::White);
                for (int cx = 36; cx < 300; cx += 24) d.fillRect(rx + cx, ry + 15, 12, 3, col::White);
                const int reds = s.papiRedCount();
                for (int p = 0; p < 4; ++p) {
                    const uint16_t pc = (p < reds) ? col::NavRed : col::White;
                    d.fillCircle(rx + 22 + p * 11, ry - 8, 3, pc);
                    d.drawPixel(rx + 21 + p * 11, ry - 9, col::White);
                }
                d.setFont(&fonts::Font0);
                d.setTextSize(1);
                d.setTextColor(col::White, col::Asphalt);
                d.setCursor(rx + 26, ry + 13);
                d.print("34L");
            }
        }
    }

    static void drawContrail(LovyanGFX& d, const GameState& s, int by, int bh) {
        for (int i = 0; i < kTrailLen; ++i) {
            const int idx = (s.trailHead + i) % kTrailLen;
            const TrailPoint& tp = s.trail[idx];
            if (!tp.valid) continue;
            const int x = static_cast<int>(tp.x) - (kTrailLen - i) * 3;
            const int y = static_cast<int>(tp.y) - by;
            if (y < -4 || y > bh + 4) continue;
            const int r = (i > kTrailLen / 2) ? 2 : 1;
            const uint16_t c = (i > kTrailLen - 4) ? col::White : col::Cream;
            d.fillCircle(x, y, r, c);
        }
    }

    // Crisp 76x24 side-profile pixel-art UPS Boeing 747-8F sprite (PROGMEM, host-endian RGB565)
    static void drawPlayer747(LovyanGFX& d, const GameState& s, int by, int bh, int sx, int sy) {
        if (s.invulnTimer > 0.0f && (static_cast<int>(s.animTime * 16.0f) & 1)) {
            return;
        }
        const int px = static_cast<int>(s.planeX) + sx;
        const int py = static_cast<int>(s.planeY) + sy - by;
        const int pOff = static_cast<int>(s.pitch * 2.0f);
        const int ox = px - kPlaneW / 2;
        const int oy = py - kPlaneH / 2 + pOff;
        if (oy + kPlaneH < 0 || oy >= bh) return;

        const int r0 = (oy < 0) ? -oy : 0;
        const int r1 = (oy + kPlaneH > bh) ? (bh - oy) : kPlaneH;
        for (int r = r0; r < r1; ++r) {
            const int dy = oy + r;
            const int rowOff = r * kPlaneW;
            for (int c = 0; c < kPlaneW; ++c) {
                const uint16_t pix = pgm_read_word(&kPlaneSprite[rowOff + c]);
                if (pix != kPlaneKey) {
                    d.drawPixel(ox + c, dy, pix);
                }
            }
        }

        // Blinking white tail strobe on top of vertical stabilizer
        if (static_cast<int>(s.animTime * 4.0f) % 4 == 0) {
            const int stY = oy + 1;
            if (stY >= 0 && stY < bh) {
                d.fillCircle(ox + 2, stY, 1, col::White);
            }
        }
    }

    static void drawEntities(LovyanGFX& d, const GameState& s, int by, int bh) {
        for (int i = 0; i < kMaxEntities; ++i) {
            const Entity& e = s.entities[i];
            if (!e.active) continue;
            const int ex = static_cast<int>(e.x);
            const int ey = static_cast<int>(e.y) - by;
            if (ey < -30 || ey > bh + 30) continue;

            switch (e.kind) {
                case EntityKind::CargoPod:
                    d.fillCircle(ex, ey - 10, 8, col::Cream);
                    d.fillRect(ex - 8, ey - 10, 17, 4, col::GoldMid);
                    d.drawLine(ex - 6, ey - 6, ex - 3, ey + 1, col::HullBellySh);
                    d.drawLine(ex + 6, ey - 6, ex + 3, ey + 1, col::HullBellySh);
                    d.fillRect(ex - 6, ey, 12, 10, col::Outline);
                    d.fillRect(ex - 5, ey + 1, 10, 8, col::GoldBright);
                    d.fillRect(ex - 5, ey + 4, 10, 2, col::HullMid);
                    d.fillRect(ex - 1, ey + 1, 2, 8, col::HullDark);
                    break;
                case EntityKind::FuelCell: {
                    const int pulse = 11 + static_cast<int>(sinf(e.phase * 1.6f) * 2.0f);
                    d.drawCircle(ex, ey, pulse, col::FuelCyan);
                    d.fillRoundRect(ex - 6, ey - 8, 12, 16, 3, col::Outline);
                    d.fillRoundRect(ex - 5, ey - 7, 10, 14, 2, col::FuelDark);
                    d.fillRect(ex - 3, ey - 5, 6, 10, col::FuelCyan);
                    d.fillRect(ex - 2, ey - 4, 2, 7, col::White);
                    break;
                }
                case EntityKind::ChronoRing: {
                    const uint16_t outer = e.scored ? col::NavGreen : col::GoldBright;
                    d.drawCircle(ex, ey, 16, col::Outline);
                    d.drawCircle(ex, ey, 15, outer);
                    d.drawCircle(ex, ey, 14, col::GoldMid);
                    d.drawCircle(ex, ey, 11, col::Outline);
                    d.fillCircle(ex, ey - 15, 2, col::White);
                    break;
                }
                case EntityKind::StormCloud:
                    d.fillCircle(ex - 9, ey + 2, 11, col::StormDark);
                    d.fillCircle(ex + 9, ey + 2, 10, col::StormDark);
                    d.fillCircle(ex, ey - 5, 13, col::StormDark);
                    d.fillCircle(ex - 8, ey + 1, 9, col::StormMid);
                    d.fillCircle(ex + 8, ey + 1, 8, col::StormMid);
                    d.fillCircle(ex, ey - 6, 10, col::StormRim);
                    d.fillCircle(ex, ey - 3, 9, col::StormMid);
                    if (static_cast<int>(e.phase * 2.5f) % 5 == 0) {
                        d.drawLine(ex, ey + 4, ex - 5, ey + 13, col::Lightning);
                        d.drawLine(ex - 5, ey + 13, ex + 2, ey + 16, col::Lightning);
                        d.drawLine(ex + 2, ey + 16, ex - 3, ey + 24, col::Lightning);
                    }
                    break;
                case EntityKind::BirdFlock: {
                    const int flap = static_cast<int>(sinf(e.phase * 2.4f) * 3.0f);
                    const int offs[][2] = {{0, 0}, {9, -5}, {9, 6}};
                    for (int b = 0; b < 3; ++b) {
                        const int bx = ex + offs[b][0];
                        const int bby = ey + offs[b][1];
                        d.drawLine(bx - 4, bby - flap, bx, bby, col::Outline);
                        d.drawLine(bx, bby, bx + 4, bby - flap, col::Outline);
                        d.drawPixel(bx, bby, col::Cream);
                    }
                    break;
                }
                case EntityKind::RogueDrone: {
                    d.fillRoundRect(ex - 10, ey - 6, 20, 12, 4, col::Outline);
                    d.fillRoundRect(ex - 9, ey - 5, 18, 10, 3, col::DroneMetal);
                    d.fillRect(ex - 6, ey - 3, 12, 3, col::DroneDark);
                    const int eyeX = ex - 3 + static_cast<int>(sinf(e.phase * 2.0f) * 2.0f);
                    d.fillCircle(eyeX, ey, 2, col::DangerRed);
                    d.drawPixel(eyeX, ey, col::White);
                    d.drawFastHLine(ex - 26, ey, 16, col::DangerDark);
                    break;
                }
                default:
                    break;
            }
        }
    }

    static void drawEffects(LovyanGFX& d, const GameState& s, int by, int bh) {
        if (s.flareWaveR > 0.0f) {
            const int fx = static_cast<int>(s.flareWaveX);
            const int fy = static_cast<int>(s.flareWaveY) - by;
            const int r = static_cast<int>(s.flareWaveR);
            d.drawCircle(fx, fy, r, col::FlareWhite);
            if (r > 3) d.drawCircle(fx, fy, r - 2, col::GoldBright);
            if (r > 6) d.drawCircle(fx, fy, r - 5, col::FlareOrange);
        }

        for (int i = 0; i < kMaxParticles; ++i) {
            const Particle& p = s.particles[i];
            if (!p.active) continue;
            const int px = static_cast<int>(p.x);
            const int py = static_cast<int>(p.y) - by;
            if (py < -4 || py > bh + 4) continue;
            d.fillRect(px, py, p.size, p.size, p.color);
        }

        d.setFont(&fonts::Font0);
        d.setTextSize(1);
        for (int i = 0; i < kMaxPopups; ++i) {
            const Popup& pop = s.popups[i];
            if (!pop.active) continue;
            const int px = static_cast<int>(pop.x);
            const int py = static_cast<int>(pop.y) - by;
            if (py < -10 || py > bh + 10) continue;
            d.setTextColor(col::Outline);
            d.setCursor(px + 1, py + 1);
            d.print(pop.text);
            d.setTextColor(pop.color);
            d.setCursor(px, py);
            d.print(pop.text);
        }
    }

    static void drawExternalHud(LovyanGFX& d, const GameState& s, int by) {
        if (by > 24) return;
        d.fillRoundRect(4, 3 - by, 108, 17, 3, col::PanelBg);
        d.drawRoundRect(4, 3 - by, 108, 17, 3, col::GoldMid);

        d.setFont(&fonts::Font0);
        d.setTextSize(1);
        d.setTextColor(col::GoldBright);
        d.setCursor(10, 8 - by);
        d.printf("%06lu", static_cast<unsigned long>(s.score));
        if (s.combo > 1) {
            d.setTextColor(col::FlareOrange);
            d.setCursor(54, 8 - by);
            d.printf("x%u", s.combo);
        }
        d.setTextColor(col::Cream);
        d.setCursor(78, 8 - by);
        d.printf("S%lu", static_cast<unsigned long>(s.sector));

        d.fillRoundRect(246, 3 - by, 70, 17, 3, col::PanelBg);
        d.drawRoundRect(246, 3 - by, 70, 17, 3, col::PanelHi);
        for (int h = 0; h < s.maxHull; ++h) {
            const uint16_t hc = (h < s.hull) ? col::NavRed : col::PanelBezel;
            d.fillRoundRect(253 + h * 15, 7 - by, 11, 9, 2, hc);
        }

        d.fillRoundRect(118, 3 - by, 122, 17, 3, col::PanelBg);
        d.drawRoundRect(118, 3 - by, 122, 17, 3, col::PanelHi);
        d.setTextColor(col::FuelCyan);
        d.setCursor(124, 8 - by);
        d.print("F");
        d.drawRect(133, 8 - by, 52, 7, col::PanelHi);
        const int fw = static_cast<int>((s.fuel / 100.0f) * 50.0f);
        if (fw > 0) d.fillRect(134, 9 - by, fw, 5, s.fuel < 28.0f ? col::NavRed : col::FuelCyan);
        d.setTextColor(s.flareCharge >= 100.0f ? col::GoldBright : col::AmberDim);
        d.setCursor(191, 8 - by);
        d.print(s.flareCharge >= 100.0f ? "FLARE!" : "CHG...");
    }

    static void drawOverlays(LovyanGFX& d, const GameState& s, int by, int bh) {
        d.setFont(&fonts::Font0);

        if (s.mode == GameMode::Paused && by < 150 && by + bh > 90) {
            d.fillRoundRect(92, 96 - by, 136, 48, 6, col::PanelBg);
            d.drawRoundRect(92, 96 - by, 136, 48, 6, col::GoldBright);
            d.setTextSize(2);
            d.setTextColor(col::GoldBright);
            d.setCursor(124, 108 - by);
            d.print("PAUSED");
            d.setTextSize(1);
            d.setTextColor(col::Cream);
            d.setCursor(108, 128 - by);
            d.print("PRESS P TO RESUME");
            return;
        }

        if (s.mode == GameMode::SectorClear && by < 160 && by + bh > 72) {
            d.fillRoundRect(62, 78 - by, 196, 78, 6, col::PanelBg);
            d.drawRoundRect(62, 78 - by, 196, 78, 6, col::GoldBright);
            d.setTextSize(2);
            d.setTextColor(col::GoldBright);
            d.setCursor(92, 92 - by);
            d.print(s.landingGrade);
            d.setTextSize(1);
            d.setTextColor(col::NavGreen);
            d.setCursor(96, 118 - by);
            d.printf("RWY 34L CLEARED  S%lu", static_cast<unsigned long>(s.sector));
            d.setTextColor(col::Cream);
            d.setCursor(90, 134 - by);
            d.printf("SCORE %06lu  CARGO %lu",
                     static_cast<unsigned long>(s.score),
                     static_cast<unsigned long>(s.cargoDelivered));
            return;
        }

        if (s.mode == GameMode::GameOver && by < 180 && by + bh > 64) {
            d.fillRoundRect(58, 70 - by, 204, 100, 6, col::PanelBg);
            d.drawRoundRect(58, 70 - by, 204, 100, 6, col::DangerRed);
            d.setTextSize(2);
            d.setTextColor(col::NavRed);
            d.setCursor(106, 84 - by);
            d.print("MAYDAY!");
            d.setTextSize(1);
            d.setTextColor(col::GoldBright);
            d.setCursor(98, 110 - by);
            d.printf("SCORE   %06lu", static_cast<unsigned long>(s.score));
            d.setTextColor(col::Cream);
            d.setCursor(98, 122 - by);
            d.printf("HIGH    %06lu", static_cast<unsigned long>(s.highScore));
            d.setCursor(98, 134 - by);
            d.printf("SECTOR  %lu   CARGO %lu",
                     static_cast<unsigned long>(s.sector),
                     static_cast<unsigned long>(s.cargoDelivered));
            d.setTextColor(col::FuelCyan);
            d.setCursor(82, 152 - by);
            d.print("SPACE: RETRY   ESC: EXIT");
            return;
        }
    }

    static void renderScene(LovyanGFX& d, const GameState& s, const TimeTheme& th,
                            int by, int bh, int sx, int sy) {
        drawSkyAndStars(d, th, s, by, bh);
        drawSunOrMoon(d, th, by, bh, sx / 2, sy / 2);
        drawClouds(d, th, s.scrollDist, by, bh);
        drawSydneySkyline(d, th, s, by, bh);
        drawWaterAndAirport(d, th, s, by, bh);
        drawContrail(d, s, by, bh);
        drawEntities(d, s, by, bh);
        drawPlayer747(d, s, by, bh, sx, sy);
        drawEffects(d, s, by, bh);
        drawExternalHud(d, s, by);
        drawOverlays(d, s, by, bh);
        if (s.hitFlash > 0.28f) {
            d.drawRect(0, 0, kExtW, bh, col::White);
        }
    }
};

} // namespace yssy
