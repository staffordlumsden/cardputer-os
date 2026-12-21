#include "MatrixLockModel.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace cardputer_os {
namespace matrix_rain_app {

namespace {

// Classic CYD / Tab 5 Matrix Rain ASCII glyph pool.
constexpr char kGlyphPool[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
    "abcdefghijklmnopqrstuvwxyz"
    "0123456789"
    "!@#$%&*+=<>?/\\|()[]{}:;~^";
constexpr int kGlyphPoolCount = static_cast<int>(sizeof(kGlyphPool) - 1);

}  // namespace

uint32_t MatrixRainState::nextRandom() {
    uint32_t x = rng ? rng : 0xCAFEBABEu;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng = x;
    return x;
}

int MatrixRainState::randInt(int lo, int hi) {
    if (hi <= lo) return lo;
    return lo + static_cast<int>(nextRandom() % static_cast<uint32_t>(hi - lo));
}

char MatrixRainState::randomGlyph() {
    return kGlyphPool[randInt(0, kGlyphPoolCount)];
}

void MatrixRainState::seedColumn(int colIdx, int rows, bool initial) {
    RainColumn& col = columns[colIdx];
    col.length = static_cast<int8_t>(randInt(6, 20));
    col.speed = static_cast<int8_t>(randInt(1, 4));  // 1..3 rows/frame
    col.headY = static_cast<int16_t>(
        initial ? randInt(-col.length, std::max(1, rows)) : -col.length);
    col.changeCounter = static_cast<int16_t>(randInt(20, 80));
    const int boundedRows = std::min(kMaxRows, std::max(1, rows));
    for (int r = 0; r < boundedRows; ++r) {
        col.glyphs[r] = randomGlyph();
    }
}

void MatrixRainState::reset(int cols, int rows, uint32_t seed) {
    rng = seed ? seed : 0xCAFEBABEu;
    frame = 0;
    respawnCount = 0;
    const int boundedCols = std::min(kMaxCols, std::max(1, cols));
    for (int c = 0; c < boundedCols; ++c) {
        seedColumn(c, rows, true);
    }
}

void MatrixRainState::tick(int cols, int rows) {
    const int boundedCols = std::min(kMaxCols, std::max(1, cols));
    const int boundedRows = std::min(kMaxRows, std::max(1, rows));
    ++frame;

    for (int c = 0; c < boundedCols; ++c) {
        RainColumn& col = columns[c];
        col.headY = static_cast<int16_t>(col.headY + col.speed);
        if (col.headY - col.length > boundedRows) {
            seedColumn(c, boundedRows, false);
            ++respawnCount;
            continue;
        }
        if (--col.changeCounter <= 0) {
            col.changeCounter = static_cast<int16_t>(randInt(40, 140));
            if (randInt(0, 4) == 0) col.speed = static_cast<int8_t>(randInt(1, 4));
            if (randInt(0, 4) == 0) col.length = static_cast<int8_t>(randInt(6, 20));
        }
        // Mutate the active head glyph and occasional trail glyphs so streams shimmer.
        if (col.headY >= 0 && col.headY < boundedRows) {
            col.glyphs[col.headY] = randomGlyph();
        }
        for (int r = 0; r < boundedRows; ++r) {
            if ((nextRandom() & 0x1Fu) == 0u) {
                col.glyphs[r] = randomGlyph();
            }
        }
    }
}

uint8_t MatrixRainState::intensityAt(int col, int row) const {
    if (col < 0 || col >= kMaxCols || row < 0 || row >= kMaxRows) return 0;
    const RainColumn& c = columns[col];
    const int d = static_cast<int>(c.headY) - row;
    if (d < 0 || d >= c.length) return 0;
    if (d == 0) return 3;               // bright head
    if (d < c.length / 3) return 2;     // mid green
    return 1;                           // dim tail
}

char MatrixRainState::glyphAt(int col, int row) const {
    if (col < 0 || col >= kMaxCols || row < 0 || row >= kMaxRows) return ' ';
    const char ch = columns[col].glyphs[row];
    return (ch >= 33 && ch <= 126) ? ch : '?';
}

void PinLockState::reset() {
    std::memset(digits, 0, sizeof(digits));
    count = 0;
    unlocked = false;
    wrongActive = false;
    wrongUntilMs = 0;
    lastInputMs = 0;
}

PinEventResult PinLockState::handleKey(const KeyEvent& ev, uint32_t nowMs) {
    if (unlocked || ev.isRepeat || ev.action == KeyAction::None) {
        return PinEventResult::Ignored;
    }

    if (wrongActive) {
        if (static_cast<int32_t>(nowMs - wrongUntilMs) < 0) {
            return PinEventResult::Ignored;
        }
        wrongActive = false;
        wrongUntilMs = 0;
    }

    if (ev.action == KeyAction::Esc) {
        if (count > 0) {
            std::memset(digits, 0, sizeof(digits));
            count = 0;
            return PinEventResult::Updated;
        }
        return PinEventResult::Ignored;
    }

    if (ev.action == KeyAction::Back) {
        if (count > 0) {
            digits[--count] = '\0';
            lastInputMs = nowMs;
            return PinEventResult::Updated;
        }
        return PinEventResult::Ignored;
    }

    if (ev.action == KeyAction::Char && !ev.ctrl && ev.ch >= '0' && ev.ch <= '9') {
        if (count < kPinLength) {
            digits[count++] = ev.ch;
            digits[count] = '\0';
            lastInputMs = nowMs;
        }
        if (count == kPinLength) {
            if (std::strcmp(digits, kUnlockPin) == 0) {
                std::memset(digits, 0, sizeof(digits));
                count = 0;
                unlocked = true;
                return PinEventResult::Unlocked;
            }
            std::memset(digits, 0, sizeof(digits));
            count = 0;
            wrongActive = true;
            wrongUntilMs = nowMs + kWrongPinFlashMs;
            return PinEventResult::WrongPin;
        }
        return PinEventResult::Updated;
    }

    return PinEventResult::Ignored;
}

bool PinLockState::update(uint32_t nowMs) {
    bool changed = false;
    if (wrongActive && static_cast<int32_t>(nowMs - wrongUntilMs) >= 0) {
        wrongActive = false;
        wrongUntilMs = 0;
        changed = true;
    }
    if (count > 0 && (nowMs - lastInputMs) >= kPinIdleTimeoutMs) {
        std::memset(digits, 0, sizeof(digits));
        count = 0;
        changed = true;
    }
    return changed;
}

void PinLockState::formatMasked(char* out, size_t cap) const {
    if (!out || cap == 0) return;
    const size_t lit = unlocked ? kPinLength : count;
    char slots[kPinLength];
    for (size_t i = 0; i < kPinLength; ++i) {
        slots[i] = (i < lit) ? '*' : '_';
    }
    std::snprintf(out, cap, "[%c%c%c%c]", slots[0], slots[1], slots[2], slots[3]);
}

}  // namespace matrix_rain_app
}  // namespace cardputer_os
