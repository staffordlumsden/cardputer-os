#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace terminal_app {

// Maximum bounded terminal geometry chosen for 320x240 external display
// (50x24 @ 6x8 px) and 240x135 internal fallback viewport (38x12 @ 6x8 px).
static constexpr int kTermCols = 50;
static constexpr int kTermRows = 24;
static constexpr size_t kScrollbackLines = 120;

static constexpr int kExternalBodyWidthPx = 304;
static constexpr int kExternalBodyHeightPx = 196;
static constexpr int kInternalBodyWidthPx = 228;
static constexpr int kInternalBodyHeightPx = 100;

static constexpr int kInternalViewCols = 38;
static constexpr int kInternalViewRows = 12;

// Seven text zoom steps spanning 1.0x..3.0x with two intermediate steps
// between 1.0x and 2.0x and two intermediate steps between 2.0x and 3.0x.
static constexpr uint8_t kMinTextScale = 1;
static constexpr uint8_t kMaxTextScale = 7;

struct TextScaleMetrics {
    uint8_t level;
    int cellW;
    int cellH;
    float scaleX;
    float scaleY;
    const char* label;
};

inline uint8_t clampTextScale(uint8_t scale) {
    if (scale < kMinTextScale) return kMinTextScale;
    if (scale > kMaxTextScale) return kMaxTextScale;
    return scale;
}

inline TextScaleMetrics textScaleMetrics(uint8_t scale) {
    // scaleX/scaleY are chosen so LovyanGFX GLCDfont fixed-point advances
    // ((6 * int32_t(65536 * scaleX)) >> 16) and ((8 * int32_t(65536 * scaleY)) >> 16)
    // match cellW and cellH exactly without rounding drift.
    switch (clampTextScale(scale)) {
        case 1: return TextScaleMetrics{1, 6, 8, 1.0f, 1.0f, "1.0x"};
        case 2: return TextScaleMetrics{2, 8, 11, 1.3334f, 1.375f, "1.3x"};
        case 3: return TextScaleMetrics{3, 10, 13, 1.6667f, 1.625f, "1.7x"};
        case 4: return TextScaleMetrics{4, 12, 16, 2.0f, 2.0f, "2.0x"};
        case 5: return TextScaleMetrics{5, 14, 19, 2.3334f, 2.375f, "2.3x"};
        case 6: return TextScaleMetrics{6, 16, 21, 2.6667f, 2.625f, "2.7x"};
        case 7: return TextScaleMetrics{7, 18, 24, 3.0f, 3.0f, "3.0x"};
        default: return TextScaleMetrics{1, 6, 8, 1.0f, 1.0f, "1.0x"};
    }
}

inline int externalVisibleCols(uint8_t scale) {
    const TextScaleMetrics m = textScaleMetrics(scale);
    const int cols = kExternalBodyWidthPx / m.cellW;
    return (cols > kTermCols) ? kTermCols : ((cols < 1) ? 1 : cols);
}

inline int externalVisibleRows(uint8_t scale) {
    const TextScaleMetrics m = textScaleMetrics(scale);
    const int rows = kExternalBodyHeightPx / m.cellH;
    return (rows > kTermRows) ? kTermRows : ((rows < 1) ? 1 : rows);
}

inline int internalVisibleCols(uint8_t scale) {
    const TextScaleMetrics m = textScaleMetrics(scale);
    const int cols = kInternalBodyWidthPx / m.cellW;
    return (cols > kInternalViewCols) ? kInternalViewCols : ((cols < 1) ? 1 : cols);
}

inline int internalVisibleRows(uint8_t scale) {
    const TextScaleMetrics m = textScaleMetrics(scale);
    const int rows = kInternalBodyHeightPx / m.cellH;
    return (rows > kInternalViewRows) ? kInternalViewRows : ((rows < 1) ? 1 : rows);
}

static constexpr size_t kMaxTitleLen = 64;
static constexpr size_t kMaxProfiles = 8;
static constexpr size_t kMaxNameLen = 24;
static constexpr size_t kMaxHostLen = 64;
static constexpr size_t kMaxUserLen = 32;
static constexpr size_t kMaxPasswordLen = 64;
static constexpr size_t kFingerprintHexLen = 64;  // 32-byte SHA-256 -> 64 hex chars
static constexpr size_t kKeyTypeLen = 24;
static constexpr size_t kErrorTextLen = 80;

static constexpr size_t kRxRingCapacity = 4096;
static constexpr size_t kTxRingCapacity = 512;

enum class AnsiIntensity : uint8_t {
    Dim = 0,
    Mid = 1,
    Main = 2,
    Peak = 3,
};

// Bit layout for TerminalCell::attr (1 byte):
//   bits 0..1 : foreground intensity (AnsiIntensity)
//   bit 2     : bold
//   bit 3     : dim
//   bit 4     : underline
//   bit 5     : inverse
//   bit 6     : fgExplicit (set when ANSI color overrides default intensity)
//   bit 7     : reserved
static constexpr uint8_t kAttrIntensityMask = 0x03u;
static constexpr uint8_t kAttrBold = 0x04u;
static constexpr uint8_t kAttrDim = 0x08u;
static constexpr uint8_t kAttrUnderline = 0x10u;
static constexpr uint8_t kAttrInverse = 0x20u;
static constexpr uint8_t kAttrFgExplicit = 0x40u;

static constexpr uint8_t kDefaultCellAttr = static_cast<uint8_t>(AnsiIntensity::Main);

struct TerminalCell {
    char ch;
    uint8_t attr;

    TerminalCell(char c = ' ', uint8_t a = kDefaultCellAttr) : ch(c), attr(a) {}

    AnsiIntensity intensity() const {
        return static_cast<AnsiIntensity>(attr & kAttrIntensityMask);
    }
    bool bold() const { return (attr & kAttrBold) != 0; }
    bool dim() const { return (attr & kAttrDim) != 0; }
    bool underline() const { return (attr & kAttrUnderline) != 0; }
    bool inverse() const { return (attr & kAttrInverse) != 0; }

    bool operator==(const TerminalCell& other) const {
        return ch == other.ch && attr == other.attr;
    }
    bool operator!=(const TerminalCell& other) const {
        return !(*this == other);
    }
};

enum class BackspaceMode : uint8_t {
    Del = 0,  // 0x7F (xterm/Linux default)
    Bs = 1,   // 0x08 (Ctrl-H)
};

enum class EnterMode : uint8_t {
    Cr = 0,    // \r (standard PTY Enter)
    CrLf = 1,  // \r\n
};

struct TerminalSettings {
    BackspaceMode backspaceMode = BackspaceMode::Del;
    EnterMode enterMode = EnterMode::Cr;
    bool localEcho = false;
    uint8_t textScale = 1;
    uint32_t connectTimeoutMs = 15000;
};

inline void copyBounded(char* dest, size_t capacity, const char* src) {
    if (!dest || capacity == 0) return;
    if (!src) {
        dest[0] = '\0';
        return;
    }
    std::strncpy(dest, src, capacity - 1);
    dest[capacity - 1] = '\0';
}

inline void secureZeroMemory(void* ptr, size_t len) {
    if (!ptr || len == 0) return;
    volatile uint8_t* p = static_cast<volatile uint8_t*>(ptr);
    while (len--) {
        *p++ = 0;
    }
}

}  // namespace terminal_app
