#pragma once

#include <M5GFX.h>
#include <cstdint>

#include "BatteryTypes.h"

namespace cardputer_os {
namespace battery_app {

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

// Physically calibrated warmer Orange PHOSPHOR/83 external ILI9341 palette.
constexpr PhosphorPalette kExternalPalette = {
    0xFC00,  // PEAK
    0xFB20,  // MAIN
    0xCA60,  // MID
    0x7980,  // DIM
    0x38C0,  // GRID
    0x0800,  // OFF
    0x0000,  // BLACK
};

class BatteryRenderer {
public:
    BatteryRenderer() = default;
    ~BatteryRenderer();

    // Allocates one bounded 4-bit palette sprite (~13.5 KiB) for the 3D battery pane.
    void begin();
    void invalidateAll();

    void renderExternal(LovyanGFX& d, const BatteryModel& model);
    void renderInternal(LovyanGFX& d, const BatteryModel& model);

private:
    void drawExternalStaticChrome(LovyanGFX& d, bool imuAvailable);
    void drawInternalStaticChrome(LovyanGFX& d);
    void renderExternal3DBattery(LovyanGFX& d, const BatteryModel& model);
    void drawSegmentedBar(LovyanGFX& d,
                          int x,
                          int y,
                          int w,
                          int h,
                          int filledSegments,
                          const PhosphorPalette& pal);

    LGFX_Sprite batterySprite_{};
    bool spriteReady_ = false;

    struct ExtCache {
        bool initialized = false;
        bool prevImuAvail = false;
        char prevBigVolt[12] = {0};
        char prevBigPct[10] = {0};
        char prevLines[9][28] = {{0}};
        int prevBarSegs = -1;
    };

    const void* extSurfaces_[2] = {nullptr, nullptr};
    ExtCache extCaches_[2]{};
    ExtCache& extCacheFor(const LovyanGFX& d);

    bool intInitialized_ = false;

    // Internal dirty-field caches.
    char prevIntPct_[10] = {0};
    char prevIntVolt_[22] = {0};
    char prevIntDiag0_[36] = {0};
    char prevIntDiag1_[36] = {0};
    int prevIntBarSegs_ = -1;
};

}  // namespace battery_app
}  // namespace cardputer_os
