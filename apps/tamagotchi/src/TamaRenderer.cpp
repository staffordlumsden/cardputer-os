#include "TamaRenderer.h"

#include "Tama3D.h"
#include "TamaEngine.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace cardputer_os {
namespace tamagotchi_app {

namespace {

enum SpritePalIdx : uint8_t {
    kPalBlack = 0,
    kPalDim = 1,
    kPalMid = 2,
    kPalMain = 3,
    kPalPeak = 4,
};

// External 320x240 layout constants
constexpr int kExtViewX = 166;
constexpr int kExtViewY = 22;
constexpr int kExtViewW = 148;
constexpr int kExtViewH = 196;
constexpr int kExtSpW = kExtViewW - 2;  // 146 px
constexpr int kExtSpH = kExtViewH - 2;  // 194 px

// Internal 240x135 layout constants
constexpr int kIntViewX = 4;
constexpr int kIntViewY = 16;
constexpr int kIntViewW = 122;
constexpr int kIntViewH = 102;
constexpr int kIntSpW = kIntViewW - 2;  // 120 px
constexpr int kIntSpH = kIntViewH - 2;  // 100 px

void setupSpritePalette(LGFX_Sprite& sp) {
    sp.setPaletteColor(kPalBlack, phosphor::Black);
    sp.setPaletteColor(kPalDim, phosphor::Dim);
    sp.setPaletteColor(kPalMid, phosphor::Mid);
    sp.setPaletteColor(kPalMain, phosphor::Main);
    sp.setPaletteColor(kPalPeak, phosphor::Peak);
}

uint8_t toneToIdx(WireTone tone) {
    switch (tone) {
        case WireTone::Dim: return kPalDim;
        case WireTone::Mid: return kPalMid;
        case WireTone::Main: return kPalMain;
        case WireTone::Peak: return kPalPeak;
        default: return kPalMain;
    }
}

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
    char buf[56];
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
                        uint16_t fg,
                        uint16_t bg,
                        bool force) {
    if (!force && std::strcmp(cacheBuf, nextText) == 0) return;
    d.fillRect(x, y, w, h, bg);
    drawTextBounded(d, x, y, nextText, w, 1, fg, bg);
    std::strncpy(cacheBuf, nextText, cacheCap - 1);
    cacheBuf[cacheCap - 1] = '\0';
}

int clampPct(float v) {
    const int iv = static_cast<int>(std::lround(v));
    if (iv < 0) return 0;
    if (iv > 100) return 100;
    return iv;
}

}  // namespace

TamaRenderer::~TamaRenderer() {
    if (extSpriteReady_) {
        extSprite_.deleteSprite();
        extSpriteReady_ = false;
    }
    if (intSpriteReady_) {
        intSprite_.deleteSprite();
        intSpriteReady_ = false;
    }
    if (fullSpriteReady_) {
        fullSprite_.deleteSprite();
        fullSpriteReady_ = false;
    }
}

void TamaRenderer::begin() {
    if (!extSpriteReady_) {
        extSprite_.setColorDepth(4);
        if (extSprite_.createSprite(kExtSpW, kExtSpH) != nullptr) {
            setupSpritePalette(extSprite_);
            extSpriteReady_ = true;
        }
    }
    if (!intSpriteReady_) {
        intSprite_.setColorDepth(4);
        if (intSprite_.createSprite(kIntSpW, kIntSpH) != nullptr) {
            setupSpritePalette(intSprite_);
            intSpriteReady_ = true;
        }
    }
    if (!fullSpriteReady_) {
        fullSprite_.setColorDepth(4);
        if (fullSprite_.createSprite(308, 196) != nullptr) {
            setupSpritePalette(fullSprite_);
            fullSpriteReady_ = true;
        }
    }
    invalidateAll();
}

void TamaRenderer::invalidateAll() {
    extSurfaces_[0] = nullptr;
    extSurfaces_[1] = nullptr;
    extCaches_[0] = ExtCache{};
    extCaches_[1] = ExtCache{};
    intInit_ = false;
    prevIntMode_ = TamaViewMode::Normal;

    prevIntHeader_[0] = '\0';
    prevIntStatus_[0] = '\0';
    for (int i = 0; i < 6; ++i) prevIntBars_[i] = -1;
    prevIntAction_ = -1;
}

TamaRenderer::ExtCache& TamaRenderer::extCacheFor(const LovyanGFX& d) {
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

void TamaRenderer::drawVitalBar(LovyanGFX& d,
                                int x,
                                int y,
                                int w,
                                int h,
                                int pct,
                                bool alertLow) {
    d.drawRect(x, y, w, h, alertLow ? phosphor::Peak : phosphor::Mid);
    constexpr int kSegs = 10;
    constexpr int kGap = 1;
    const int innerW = w - 4;
    const int segW = std::max(2, (innerW - (kSegs - 1) * kGap) / kSegs);
    const int litSegs = (pct <= 0) ? 0 : std::min(kSegs, (pct + 9) / 10);
    for (int i = 0; i < kSegs; ++i) {
        const int sx = x + 2 + i * (segW + kGap);
        const bool lit = i < litSegs;
        uint16_t col = phosphor::Dim;
        if (lit) {
            col = (i >= 8 || alertLow) ? phosphor::Peak : phosphor::Main;
        }
        d.fillRect(sx, y + 2, segW, h - 4, col);
    }
}

void TamaRenderer::render3DIntoSprite(LGFX_Sprite& sp,
                                      const TamaState& state,
                                      float scale,
                                      bool showMiniGameHud,
                                      bool showAnatomyLabels) {
    const int w = sp.width();
    const int h = sp.height();
    sp.fillScreen(kPalBlack);

    // Corner reticle marks
    sp.drawFastHLine(3, 3, 6, kPalDim);
    sp.drawFastVLine(3, 3, 6, kPalDim);
    sp.drawFastHLine(w - 9, 3, 6, kPalDim);
    sp.drawFastVLine(w - 4, 3, 6, kPalDim);
    sp.drawFastHLine(3, h - 4, 6, kPalDim);
    sp.drawFastVLine(3, h - 9, 6, kPalDim);
    sp.drawFastHLine(w - 9, h - 4, 6, kPalDim);
    sp.drawFastVLine(w - 4, h - 9, 6, kPalDim);

    ProjectedScene3D scene{};
    projectTamaScene3D(state, w / 2, h / 2 + 6, scale, scene);

    for (size_t i = 0; i < scene.edgeCount; ++i) {
        const WireEdge& e = scene.edges[i];
        sp.drawLine(e.a.x, e.a.y, e.b.x, e.b.y, toneToIdx(e.tone));
    }

    sp.setFont(&fonts::Font0);
    sp.setTextWrap(false);
    sp.setTextSize(1);

    if (showAnatomyLabels) {
        auto drawCallout = [&](int tx, int ty, int lx, int ly, const char* lbl, bool alignRight) {
            sp.drawLine(tx, ty, lx, ly, kPalDim);
            sp.fillCircle(tx, ty, 2, kPalPeak);
            const int textW = static_cast<int>(std::strlen(lbl)) * 6;
            const int labelX = alignRight ? (lx - textW - 2) : (lx + 2);
            sp.drawFastHLine(alignRight ? (lx - textW - 3) : lx, ly + 8, textW + 4, kPalDim);
            sp.setTextColor(kPalMain, kPalBlack);
            sp.setCursor(std::max(6, std::min(w - textW - 6, labelX)), std::max(16, ly - 1));
            sp.print(lbl);
        };

        const int cx = w / 2;
        const int cy = h / 2 + 6;
        if (state.stage == TamaStage::Egg) {
            drawCallout(cx - 18, cy - 22, 74, 28, "SHELL MATRIX", true);
            drawCallout(cx + 12, cy, w - 74, 92, "CORE PULSE", false);
            drawCallout(cx - 24, cy + 28, 78, h - 32, "ORBIT RING", true);
        } else if (state.stage == TamaStage::Sprout) {
            drawCallout(cx - 12, cy - 18, 78, 30, "OPTIC NODE", true);
            drawCallout(cx + 22, cy - 24, w - 76, 36, "LEAF FIN", false);
            drawCallout(cx - 14, cy + 24, 78, h - 30, "ROOT BASE", true);
        } else if (state.stage == TamaStage::Dead) {
            drawCallout(cx - 16, cy - 16, 80, 34, "STATIC TOMB", true);
            drawCallout(cx + 14, cy + 16, w - 82, h - 34, "SIGNAL LOST", false);
        } else {
            drawCallout(cx - 12, cy - 16, 82, 26, "OPTIC SENSOR", true);
            const char* topRightLbl = (state.stage == TamaStage::Elder) ? "CROWN HALO" : "CREST ANTENNA";
            drawCallout(cx + 12, cy - 30, w - 86, 26, topRightLbl, false);
            drawCallout(cx - 20, cy + 8, 80, cy + 12, "CHASSIS CORE", true);
            const char* botRightLbl = "DRIVE LIMB";
            if (state.stage == TamaStage::Adult || state.stage == TamaStage::Elder) {
                if (state.branch == TamaBranch::Spark) botRightLbl = "SPARK WING";
                else if (state.branch == TamaBranch::Byte) botRightLbl = "BYTE POD";
                else if (state.branch == TamaBranch::Glitch) botRightLbl = "GLITCH FIN";
            }
            drawCallout(cx + 22, cy + 20, w - 80, h - 32, botRightLbl, false);
        }

        if (state.stats.messCount > 0) {
            drawCallout(cx + 34, cy + 32, w - 76, h - 52, "BIO-WASTE", false);
        }
        if (state.stats.isSick) {
            sp.setTextColor(kPalPeak, kPalBlack);
            sp.setCursor(w - 92, 18);
            sp.print("! VIRAL ANOMALY");
        }
    }

    if (showMiniGameHud && state.miniGame.active) {
        sp.setTextColor(kPalPeak, kPalBlack);
        sp.setCursor(6, 6);
        sp.printf("ORBIT CATCH  S:%u", static_cast<unsigned>(state.miniGame.score));
        sp.setTextColor(kPalMain, kPalBlack);
        sp.setCursor(6, h - 12);
        sp.printf("HP:%u  %2ds", static_cast<unsigned>(state.miniGame.lives),
                  static_cast<int>(std::ceil(state.miniGame.timeRemaining)));
    } else {
        sp.setTextColor(kPalPeak, kPalBlack);
        sp.setCursor(6, 6);
        if (state.stage == TamaStage::Juvenile || state.stage == TamaStage::Adult ||
            state.stage == TamaStage::Elder) {
            sp.printf("%s-%s", stageLabel(state.stage), branchLabel(state.branch));
        } else {
            sp.print(stageLabel(state.stage));
        }

        if (showAnatomyLabels) {
            sp.setTextColor(kPalMid, kPalBlack);
            sp.setCursor(w - 94, h - 12);
            if (state.imu.available) {
                sp.printf("P:%+3d R:%+3d",
                          static_cast<int>(std::lround(state.imu.pitchDeg)),
                          static_cast<int>(std::lround(state.imu.rollDeg)));
            } else {
                sp.print("FIXED CAM");
            }
        }

        if (state.needsAttention || state.stats.isSick) {
            sp.setTextColor(kPalPeak, kPalBlack);
            sp.setCursor(w - 24, 6);
            sp.print("[!]");
        }

        sp.setTextColor(kPalMid, kPalBlack);
        sp.setCursor(6, h - 12);
        sp.printf("GEN%u LV%u", static_cast<unsigned>(state.stats.generation),
                  static_cast<unsigned>(state.stats.level));
    }
}

void TamaRenderer::drawExternalStaticChrome(LovyanGFX& d, const TamaState&) {
    const int w = d.width();
    const int h = d.height();
    d.fillScreen(phosphor::Black);
    d.drawRect(0, 0, w, h, phosphor::Mid);
    d.drawFastHLine(1, 17, w - 2, phosphor::Mid);
    d.drawFastHLine(1, h - 18, w - 2, phosphor::Mid);
    d.drawRect(kExtViewX, kExtViewY, kExtViewW, kExtViewH, phosphor::Mid);

    drawTextBounded(d, 6, 22, "VITALS", 154, 1, phosphor::Peak, phosphor::Black);
    d.drawFastHLine(6, 31, 154, phosphor::Dim);

    static constexpr const char* kVitalLabels[6] = {
        "HNG", "HAP", "ENG", "HYG", "HLT", "DSC"
    };
    for (int i = 0; i < 6; ++i) {
        const int y = 36 + i * 14;
        drawTextBounded(d, 6, y + 1, kVitalLabels[i], 24, 1, phosphor::Main, phosphor::Black);
    }

    drawTextBounded(d, 6, 124, "TELEMETRY", 154, 1, phosphor::Peak, phosphor::Black);
    d.drawFastHLine(6, 133, 154, phosphor::Dim);

    drawTextBounded(d, 6, 154, "COMMANDS", 154, 1, phosphor::Peak, phosphor::Black);
    d.drawFastHLine(6, 163, 154, phosphor::Dim);
}

void TamaRenderer::renderFullScreenExternal(LovyanGFX& d, const TamaState& state, ExtCache& cache) {
    const int w = d.width();
    const int h = d.height();
    const bool firstDraw = !cache.initialized;
    if (firstDraw) {
        d.fillScreen(phosphor::Black);
        d.drawRect(0, 0, w, h, phosphor::Mid);
        d.drawFastHLine(1, 17, w - 2, phosphor::Mid);
        d.drawFastHLine(1, h - 18, w - 2, phosphor::Mid);
        d.drawRect(5, 19, 310, 198, phosphor::Mid);
        drawTextBounded(d, 6, h - 14, "F/ESC:NORMAL  H:HELP  R:ZERO IMU  M:MUTE  Q:EXIT",
                        w - 12, 1, phosphor::Mid, phosphor::Black);
        cache.initialized = true;
    }

    char hdr[48];
    std::snprintf(hdr, sizeof(hdr), "3D SCHEMATIC  %s %s %s",
                  state.sdMounted ? "[SD]" : "[--]",
                  state.imu.available ? "[IMU]" : "[FIX]",
                  state.stats.isSleeping ? "[ZZZ]" : "[ACT]");
    drawFieldIfChanged(d, 6, 5, 308, 10, hdr, cache.prevHeader, sizeof(cache.prevHeader),
                       phosphor::Peak, phosphor::Black, firstDraw);

    if (fullSpriteReady_) {
        render3DIntoSprite(fullSprite_, state, 68.0f, false, true);
        fullSprite_.pushSprite(&d, 6, 20);
    }
}

void TamaRenderer::renderHelpExternal(LovyanGFX& d, const TamaState& state, ExtCache& cache) {
    const int w = d.width();
    const int h = d.height();
    const uint8_t page = state.helpPage % 3;
    if (cache.initialized && cache.prevHelpPage == page) {
        return;
    }
    cache.initialized = true;
    cache.prevHelpPage = page;

    d.fillScreen(phosphor::Black);
    d.drawRect(0, 0, w, h, phosphor::Mid);
    d.drawFastHLine(1, 17, w - 2, phosphor::Mid);
    d.drawFastHLine(1, h - 18, w - 2, phosphor::Mid);

    char hdr[48];
    std::snprintf(hdr, sizeof(hdr), "PHOSPHOR-PET FIELD MANUAL       PAGE %u/3",
                  static_cast<unsigned>(page + 1));
    drawTextBounded(d, 8, 5, hdr, w - 16, 1, phosphor::Peak, phosphor::Black);

    struct HelpRow {
        const char* tag;
        const char* desc;
        bool highlight;
    };

    const HelpRow* rows = nullptr;
    const char* subtitle = "";
    static constexpr HelpRow kPage0[6] = {
        {"HNG", "Fuel reserves. Drops over time; <25% hurts HLT.", true},
        {"HAP", "Morale & spark. Boost via PLAY & Orbit Catch.", false},
        {"ENG", "Stamina for PLAY/TRAIN. SLEEP recharges fast.", false},
        {"HYG", "Shell purity. Bio-waste piles up & breeds bugs.", true},
        {"HLT", "Core integrity. Neglect/waste triggers anomaly.", true},
        {"DSC", "Focus & form. TRAIN shapes evolution branch!", false},
    };
    static constexpr HelpRow kPage1[6] = {
        {"1:FEED", "+28 HNG, +4 HAP. Fuels growth (+waste risk).", true},
        {"2:PLAY", "3D ORBIT CATCH mini-game! +HAP/XP, -ENG.", true},
        {"3:CLEAN", "Sweeps bio-waste, +35 HYG, +5 HAP.", false},
        {"4:HEAL", "Purges viral anomaly & restores +32 HLT.", false},
        {"5:SLEEP", "Toggles stasis rest (+ENG/sec, dims aura).", false},
        {"6:TRAIN", "+22 DSC, +15 XP. Shapes SPARK/BYTE/GLITCH!", true},
    };
    static constexpr HelpRow kPage2[6] = {
        {"F / X", "Full-screen 3D labelled wireframe schematic.", true},
        {"H / ?", "Open/close this Field Manual (, / / flips).", false},
        {"IMU", "Tilt Cardputer to orbit pet; A/R zeroes yaw.", false},
        {"SD", "Auto-saves every 30s & exit; offline ages pet.", true},
        {"S / M", "Manual SD save / Toggle piezo audio.", false},
        {"R", "Rebirth new generation when Signal Lost.", false},
    };

    if (page == 0) {
        subtitle = "1. VITALS & TELEMETRY DECAY";
        rows = kPage0;
    } else if (page == 1) {
        subtitle = "2. CARE ACTIONS & EVOLUTION BRANCHES";
        rows = kPage1;
    } else {
        subtitle = "3. 3D SCHEMATIC, IMU & SD PERSISTENCE";
        rows = kPage2;
    }

    drawTextBounded(d, 8, 24, subtitle, w - 16, 1, phosphor::Peak, phosphor::Black);
    d.drawFastHLine(8, 34, w - 16, phosphor::Dim);

    for (int i = 0; i < 6; ++i) {
        const int ry = 42 + i * 26;
        d.drawRect(8, ry, 54, 18, rows[i].highlight ? phosphor::Peak : phosphor::Mid);
        drawTextBounded(d, 12, ry + 5, rows[i].tag, 46, 1,
                        rows[i].highlight ? phosphor::Peak : phosphor::Main, phosphor::Black);
        drawTextBounded(d, 68, ry + 5, rows[i].desc, w - 76, 1, phosphor::Main, phosphor::Black);
    }

    drawTextBounded(d, 8, h - 13, ",/:PAGE  ENT/SPACE:NEXT  F:3D  H/ESC:CLOSE",
                    w - 16, 1, phosphor::Mid, phosphor::Black);
}

void TamaRenderer::renderExternal(LovyanGFX& d, const TamaState& state) {
    ExtCache& cache = extCacheFor(d);
    if (state.viewMode != cache.prevMode) {
        cache.initialized = false;
        cache.prevMode = state.viewMode;
        cache.prevHelpPage = 255;
    }

    if (state.viewMode == TamaViewMode::Help) {
        renderHelpExternal(d, state, cache);
        return;
    }
    if (state.viewMode == TamaViewMode::FullScreen3D) {
        renderFullScreenExternal(d, state, cache);
        return;
    }

    const bool firstDraw = !cache.initialized;
    if (firstDraw) {
        drawExternalStaticChrome(d, state);
        cache.initialized = true;
    }

    char hdr[48];
    std::snprintf(hdr, sizeof(hdr), "PHOSPHOR-PET  %s %s %s",
                  state.sdMounted ? "[SD]" : "[--]",
                  state.imu.available ? "[IMU]" : "[FIX]",
                  state.stats.muted ? "[MUTE]" : "[SND]");
    drawFieldIfChanged(d, 6, 5, 308, 10, hdr, cache.prevHeader, sizeof(cache.prevHeader),
                       phosphor::Peak, phosphor::Black, firstDraw);

    const int vals[6] = {
        clampPct(state.stats.hunger),
        clampPct(state.stats.happy),
        clampPct(state.stats.energy),
        clampPct(state.stats.hygiene),
        clampPct(state.stats.health),
        clampPct(state.stats.discipline),
    };
    for (int i = 0; i < 6; ++i) {
        if (firstDraw || vals[i] != cache.prevBars[i]) {
            const int y = 36 + i * 14;
            const bool alertLow = (i < 5 && vals[i] < 25);
            drawVitalBar(d, 30, y, 96, 10, vals[i], alertLow);
            char numBuf[8];
            std::snprintf(numBuf, sizeof(numBuf), "%3d%%", vals[i]);
            d.fillRect(130, y + 1, 30, 9, phosphor::Black);
            drawTextBounded(d, 130, y + 1, numBuf, 30, 1,
                            alertLow ? phosphor::Peak : phosphor::Main, phosphor::Black);
            cache.prevBars[i] = vals[i];
        }
    }

    char meta[48];
    const uint32_t mins = state.stats.ageSeconds / 60u;
    const uint32_t secs = state.stats.ageSeconds % 60u;
    std::snprintf(meta, sizeof(meta), "AGE:%02lu:%02lu XP:%lu HI:%u",
                  static_cast<unsigned long>(mins),
                  static_cast<unsigned long>(secs),
                  static_cast<unsigned long>(state.stats.xp),
                  static_cast<unsigned>(state.stats.highScore));
    drawFieldIfChanged(d, 6, 137, 154, 10, meta, cache.prevMeta, sizeof(cache.prevMeta),
                       phosphor::Mid, phosphor::Black, firstDraw);

    const int selIdx = static_cast<int>(state.selectedAction);
    if (firstDraw || selIdx != cache.prevAction) {
        for (int i = 0; i < static_cast<int>(TamaAction::Count); ++i) {
            const int col = i % 2;
            const int row = i / 2;
            const int bx = 6 + col * 78;
            const int by = 167 + row * 12;
            const bool sel = (i == selIdx);
            const uint16_t bg = sel ? phosphor::Main : phosphor::Black;
            const uint16_t fg = sel ? phosphor::Black : phosphor::Main;
            d.fillRect(bx, by, 74, 10, bg);
            if (!sel) {
                d.drawRect(bx, by, 74, 10, phosphor::Dim);
            }
            char btn[14];
            std::snprintf(btn, sizeof(btn), "%d:%s", i + 1,
                          actionLabel(static_cast<TamaAction>(i)));
            drawTextBounded(d, bx + 4, by + 1, btn, 68, 1, fg, bg);
        }
        cache.prevAction = selIdx;
    }

    drawFieldIfChanged(d, 6, 206, 154, 10, state.statusMsg, cache.prevStatus, sizeof(cache.prevStatus),
                       phosphor::Peak, phosphor::Black, firstDraw);

    const char* footer = state.miniGame.active
                             ? ",//:STEER  ESC:END GAME"
                             : ",/:SEL ENT:DO 1-6:ACT F:3D H:HELP S:SAVE Q:EXIT";
    drawFieldIfChanged(d, 6, 226, 308, 10, footer, cache.prevFooter, sizeof(cache.prevFooter),
                       phosphor::Mid, phosphor::Black, firstDraw);

    if (extSpriteReady_) {
        render3DIntoSprite(extSprite_, state, 46.0f, true);
        extSprite_.pushSprite(&d, kExtViewX + 1, kExtViewY + 1);
    }
}

void TamaRenderer::drawInternalStaticChrome(LovyanGFX& d) {
    const int w = d.width();
    const int h = d.height();
    d.fillScreen(phosphor::Black);
    d.drawRect(0, 0, w, h, phosphor::Mid);
    d.drawFastHLine(1, 13, w - 2, phosphor::Mid);
    d.drawFastHLine(1, h - 15, w - 2, phosphor::Mid);
    d.drawRect(kIntViewX, kIntViewY, kIntViewW, kIntViewH, phosphor::Mid);

    static constexpr const char* kShortLbl[6] = {"HN", "HP", "EN", "HY", "HL", "DS"};
    for (int i = 0; i < 6; ++i) {
        const int y = 18 + i * 11;
        drawTextBounded(d, 130, y + 1, kShortLbl[i], 14, 1, phosphor::Main, phosphor::Black);
    }
    drawTextBounded(d, 6, h - 11, "1-6:ACT ,/:SEL ENT:DO Q:EXIT",
                    w - 12, 1, phosphor::Mid, phosphor::Black);
}

void TamaRenderer::renderInternal(LovyanGFX& d, const TamaState& state) {
    if (state.viewMode != prevIntMode_) {
        intInit_ = false;
        prevIntMode_ = state.viewMode;
    }

    if (state.viewMode == TamaViewMode::Help) {
        if (!intInit_) {
            d.fillScreen(phosphor::Black);
            d.drawRect(0, 0, d.width(), d.height(), phosphor::Mid);
            d.drawFastHLine(1, 15, d.width() - 2, phosphor::Mid);
            d.drawFastHLine(1, d.height() - 15, d.width() - 2, phosphor::Mid);
            drawTextBounded(d, 6, 4, "FIELD MANUAL ACTIVE", d.width() - 12, 1, phosphor::Peak, phosphor::Black);
            drawTextBounded(d, 6, 24, "SEE EXT DISPLAY FOR", d.width() - 12, 1, phosphor::Main, phosphor::Black);
            drawTextBounded(d, 6, 36, "VITALS, ACTIONS & 3D", d.width() - 12, 1, phosphor::Main, phosphor::Black);
            drawTextBounded(d, 6, 54, ", / / : TURN PAGE", d.width() - 12, 1, phosphor::Mid, phosphor::Black);
            drawTextBounded(d, 6, 66, "F : 3D SCHEMATIC", d.width() - 12, 1, phosphor::Mid, phosphor::Black);
            drawTextBounded(d, 6, d.height() - 11, "H/ESC:CLOSE  ,/:PAGE", d.width() - 12, 1, phosphor::Mid, phosphor::Black);
            intInit_ = true;
        }
        char pg[24];
        std::snprintf(pg, sizeof(pg), "PAGE %u OF 3", static_cast<unsigned>((state.helpPage % 3) + 1));
        drawFieldIfChanged(d, 6, 86, 120, 10, pg, prevIntStatus_, sizeof(prevIntStatus_),
                           phosphor::Peak, phosphor::Black, false);
        return;
    }

    const bool firstDraw = !intInit_;
    if (firstDraw) {
        drawInternalStaticChrome(d);
        intInit_ = true;
    }

    char hdr[42];
    std::snprintf(hdr, sizeof(hdr), "PET G%u %s %s",
                  static_cast<unsigned>(state.stats.generation),
                  stageLabel(state.stage),
                  state.sdMounted ? "SD" : "--");
    drawFieldIfChanged(d, 6, 3, 228, 9, hdr, prevIntHeader_, sizeof(prevIntHeader_),
                       phosphor::Peak, phosphor::Black, firstDraw);

    const int vals[6] = {
        clampPct(state.stats.hunger),
        clampPct(state.stats.happy),
        clampPct(state.stats.energy),
        clampPct(state.stats.hygiene),
        clampPct(state.stats.health),
        clampPct(state.stats.discipline),
    };
    for (int i = 0; i < 6; ++i) {
        if (firstDraw || vals[i] != prevIntBars_[i]) {
            const int y = 18 + i * 11;
            const bool alertLow = (i < 5 && vals[i] < 25);
            drawVitalBar(d, 146, y, 88, 9, vals[i], alertLow);
            prevIntBars_[i] = vals[i];
        }
    }

    const int selIdx = static_cast<int>(state.selectedAction);
    if (firstDraw || selIdx != prevIntAction_) {
        char actLine[24];
        std::snprintf(actLine, sizeof(actLine), "> [%d] %s",
                      selIdx + 1, actionLabel(state.selectedAction));
        d.fillRect(130, 88, 104, 11, phosphor::Main);
        drawTextBounded(d, 134, 90, actLine, 96, 1, phosphor::Black, phosphor::Main);
        prevIntAction_ = selIdx;
    }

    drawFieldIfChanged(d, 130, 104, 104, 10, state.statusMsg, prevIntStatus_, sizeof(prevIntStatus_),
                       phosphor::Mid, phosphor::Black, firstDraw);

    if (intSpriteReady_) {
        render3DIntoSprite(intSprite_, state, 29.0f, true);
        intSprite_.pushSprite(&d, kIntViewX + 1, kIntViewY + 1);
    }
}

}  // namespace tamagotchi_app
}  // namespace cardputer_os
