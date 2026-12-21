#pragma once

#include <M5GFX.h>
#include <cstdint>

#include "TerminalController.h"

namespace terminal_app {

struct PhosphorPalette {
    uint16_t peak;
    uint16_t main;
    uint16_t mid;
    uint16_t dim;
    uint16_t grid;
    uint16_t off;
    uint16_t black;
};

constexpr PhosphorPalette kInternalPalette = {
    0xFE6C,  // PEAK
    0xFD80,  // MAIN
    0xC3C3,  // MID
    0x7A21,  // DIM
    0x3900,  // GRID
    0x0820,  // OFF
    0x0000,  // BLACK
};

// Physically calibrated warmer orange mapping matching launcher/src/main.cpp.
constexpr PhosphorPalette kExternalPalette = {
    0xFC00,  // PEAK
    0xFB20,  // MAIN
    0xCA60,  // MID
    0x7980,  // DIM
    0x38C0,  // GRID
    0x0800,  // OFF
    0x0000,  // BLACK
};

struct RenderContextInfo {
    const char* timeText = "--:--";
    bool wifiConnected = false;
    bool externalReady = false;
    bool hasFocus = true;
    uint32_t nowMs = 0;
};

struct SurfaceRenderCache {
    bool initialized = false;
    TerminalScreen lastScreen = TerminalScreen::ProfileList;
    int lastCursorRow = -1;
    int lastCursorCol = -1;
    bool lastCursorVisible = true;
    size_t lastScrollOffset = 0;
    int lastViewCol = 0;
    int lastViewRow = 0;
    int lastTermCols = kTermCols;
    int lastTermRows = kTermRows;
    uint8_t lastTextScale = 1;
    bool lastHasFocus = true;
    char lastHeaderRight[24] = {};
    char lastTitle[kMaxTitleLen + 1] = {};

    void invalidate() { initialized = false; }
};

class TerminalRenderer {
public:
    void invalidateAll();

    // Renders the 320x240 external display (must be invoked via DisplayManager::renderExternal).
    void renderExternal(LovyanGFX& d,
                        const TerminalController& ctrl,
                        const RenderContextInfo& info,
                        uint32_t dirtyRowMask,
                        bool fullRedraw);

    // Renders the 240x135 internal display.
    void renderInternal(LovyanGFX& d,
                        const TerminalController& ctrl,
                        const RenderContextInfo& info,
                        uint32_t dirtyRowMask,
                        bool fullRedraw);

private:
    SurfaceRenderCache extCache_{};
    SurfaceRenderCache intCache_{};
};

}  // namespace terminal_app
