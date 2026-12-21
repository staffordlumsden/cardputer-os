#pragma once

#include <M5GFX.h>
#include <cstdint>

#include "VoiceTypes.h"

namespace cardputer_os {
namespace voice_memo_app {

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

class VoiceRenderer {
public:
    VoiceRenderer() = default;
    void begin();
    void invalidateAll();

    void renderExternal(LovyanGFX& d, const VoiceModel& model);
    void renderInternal(LovyanGFX& d, const VoiceModel& model);

private:
    void drawExternalStaticChrome(LovyanGFX& d);
    void drawInternalStaticChrome(LovyanGFX& d);

    bool extInit_ = false;
    bool intInit_ = false;

    char prevExtHeader_[48] = {0};
    char prevMicDb_[16] = {0};
    char prevMicPeak_[16] = {0};
    char prevMicHz_[16] = {0};
    char prevTimer_[16] = {0};
    char prevStatus_[42] = {0};
    int prevBarSegs_[kEqBands]{};
    int prevPeakY_[kEqBands]{};
    int prevVuPx_ = 0;
    int prevVolPx_ = -1;
    int prevIntVolPx_ = -1;

    size_t prevMemoCount_ = 9999;
    size_t prevSelectedMemo_ = 9999;
    size_t prevScrollOffset_ = 9999;
    VoiceMode prevListMode_ = VoiceMode::Idle;

    char prevIntHeader_[36] = {0};
    char prevIntDbHz_[32] = {0};
    char prevIntMemo_[36] = {0};
    int prevIntBars_[kEqBands]{};
};

}  // namespace voice_memo_app
}  // namespace cardputer_os
