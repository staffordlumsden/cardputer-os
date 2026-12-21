#pragma once

#include <cstddef>
#include <cstdint>

#include "KeyEvent.h"

namespace cardputer_os {
namespace matrix_rain_app {

// Matches CYD Matrix Rain 320x240 grid (6x8 cells -> 53 cols x 30 rows).
static constexpr int kCellW = 6;
static constexpr int kCellH = 8;
static constexpr int kMaxCols = 53;
static constexpr int kMaxRows = 30;
static constexpr size_t kPinLength = 4;
static constexpr const char* kUnlockPin = "0000";
static constexpr uint32_t kWrongPinFlashMs = 800;
static constexpr uint32_t kPinIdleTimeoutMs = 5000;

struct RainColumn {
    int16_t headY = 0;
    int8_t speed = 1;
    int8_t length = 10;
    int16_t changeCounter = 40;
    char glyphs[kMaxRows]{};
};

struct MatrixRainState {
    RainColumn columns[kMaxCols]{};
    uint32_t rng = 0xCAFEBABEu;
    uint32_t frame = 0;
    uint32_t respawnCount = 0;

    void reset(int cols, int rows, uint32_t seed);
    void tick(int cols, int rows);
    uint8_t intensityAt(int col, int row) const;
    char glyphAt(int col, int row) const;

private:
    uint32_t nextRandom();
    int randInt(int lo, int hi);
    char randomGlyph();
    void seedColumn(int col, int rows, bool initial);
};

enum class PinEventResult : uint8_t {
    Ignored = 0,
    Updated,
    WrongPin,
    Unlocked,
};

struct PinLockState {
    char digits[kPinLength + 1] = {0};
    size_t count = 0;
    bool unlocked = false;
    bool wrongActive = false;
    uint32_t wrongUntilMs = 0;
    uint32_t lastInputMs = 0;

    void reset();
    PinEventResult handleKey(const KeyEvent& ev, uint32_t nowMs);
    bool update(uint32_t nowMs);
    void formatMasked(char* out, size_t cap) const;
};

}  // namespace matrix_rain_app
}  // namespace cardputer_os
