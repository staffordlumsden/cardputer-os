#pragma once

#include <M5GFX.h>
#include <cstdint>

#include "MatrixLockModel.h"

namespace cardputer_os {
namespace matrix_rain_app {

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

struct MatrixRenderContext {
    const MatrixRainState* rain = nullptr;
    const PinLockState* pin = nullptr;
    const char* timeText = "--:--";
    const char* dateText = "CLOCK NOT SET";
    uint32_t nowMs = 0;
};

class MatrixRenderer {
public:
    MatrixRenderer() = default;
    ~MatrixRenderer();

    // Allocates a single 320x240 4-bit palette sprite (~37.5 KiB) for tear-free
    // Orange PHOSPHOR/83 Matrix rain + clock rendering on the external display.
    void begin();

    void renderExternal(LovyanGFX& d, const MatrixRenderContext& ctx);
    void renderInternalPinPrompt(LovyanGFX& d, const MatrixRenderContext& ctx, bool force);

private:
    void renderExternalInto(LovyanGFX& target,
                            int width,
                            int height,
                            bool paletted,
                            const MatrixRenderContext& ctx);

    LGFX_Sprite frameSprite_{};
    bool spriteReady_ = false;
    bool intInitialized_ = false;
    char prevIntTime_[10] = {0};
    char prevIntMasked_[12] = {0};
    bool prevIntWrong_ = false;
    bool prevIntUnlocked_ = false;
};

}  // namespace matrix_rain_app
}  // namespace cardputer_os
