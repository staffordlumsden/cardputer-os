#pragma once

#include <M5GFX.h>
#include <cstdint>

#include "SensorTypes.h"

namespace cardputer_os {
namespace sensors_app {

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

// Physically calibrated warmer amber-orange external ILI9341 palette.
constexpr PhosphorPalette kExternalPalette = {
    0xFC00,  // PEAK
    0xFB20,  // MAIN
    0xCA60,  // MID
    0x7980,  // DIM
    0x38C0,  // GRID
    0x0800,  // OFF
    0x0000,  // BLACK
};

class SensorsRenderer {
public:
    SensorsRenderer() = default;
    ~SensorsRenderer();

    // Allocates bounded 4-bit palette region sprites once (no per-frame heap churn).
    void begin();
    void invalidateAll();

    // Renders the 320x240 external display via DisplayManager::renderExternal().
    // Only draws chrome on tab switch; animates strictly via dirty sub-regions.
    void renderExternal(LovyanGFX& d, const SensorsModel& model);

    // Renders the 240x135 internal display at >= 2.5x text size (matching ADV Console
    // scrollable launcher), updating only changed rows.
    void renderInternal(LovyanGFX& d, const SensorsModel& model);

private:
    struct ExtCache {
        bool initialized = false;
        SensorTab lastTab = SensorTab::Count;

        // IMU partial cache
        char prevImuLines[8][26] = {{0}};
        int prevTiltTickX = -1;
        int prevPitchTickX = -1;

        // MIC partial cache
        char prevMicDb[16] = {0};
        char prevMicPeak[16] = {0};
        char prevMicHz[16] = {0};
        int prevBarSegs[kEqBands] = {0};
        int prevPeakY[kEqBands] = {0};
        int prevVuPx = 0;

        // TEMP partial cache
        char prevTempMain[16] = {0};
        char prevTempSub[3][28] = {{0}};
        int prevThermFill = -1;
        size_t prevTempHead = 0;
        size_t prevTempCount = 0;

        // RADIO partial cache
        bool prevWifiOn = false;
        bool prevBleOn = false;
        uint8_t prevRadioSel = 255;
        int prevWifiBars = -1;
        char prevWifiLines[3][38] = {{0}};
        char prevBleLines[4][38] = {{0}};

        // KEYBOARD partial cache
        bool prevKeyPressed[kKbRows][kKbCols] = {{false}};
        bool prevKeyUpper = false;
        bool prevKeyFn = false;
        char prevComboText[52] = {0};
        char prevLayerTag[10] = {0};
    };

    void drawExternalStaticChrome(LovyanGFX& d, SensorTab tab);
    void renderImuExternal(LovyanGFX& d, const ImuState& imu, bool firstDraw, ExtCache& cache);
    void renderMicExternal(LovyanGFX& d, const MicState& mic, bool firstDraw, ExtCache& cache);
    void renderTempExternal(LovyanGFX& d, const TempState& temp, bool firstDraw, ExtCache& cache);
    void renderRadioExternal(LovyanGFX& d, const RadioState& radio, bool firstDraw, ExtCache& cache);
    void renderKeyboardExternal(LovyanGFX& d, const KeyboardMatrixState& kb, bool firstDraw, ExtCache& cache);

    void initSpritePalette(LGFX_Sprite& sp, const PhosphorPalette& pal);

    // Bounded 4-bit palette sprites (~10.7 KiB IMU + ~12.2 KiB Temp graph = ~23 KiB total).
    LGFX_Sprite imuSprite_{};
    LGFX_Sprite tempSprite_{};
    bool imuSpriteReady_ = false;
    bool tempSpriteReady_ = false;

    const void* extSurfaces_[2] = {nullptr, nullptr};
    ExtCache extCaches_[2]{};
    ExtCache& extCacheFor(const LovyanGFX& d);

    // Internal partial cache
    bool intInitialized_ = false;
    SensorTab intLastTab_ = SensorTab::Count;
    char prevIntLine1_[24] = {0};
    char prevIntLine2_[24] = {0};
    char prevIntHint_[24] = {0};
};

}  // namespace sensors_app
}  // namespace cardputer_os
