#pragma once

#include <cstddef>
#include <cstdint>

namespace cardputer_os {
namespace markdown_editor {

// Explicitly bounded memory limits suitable for ESP32-S3 without dynamic
// reallocation during typing, wrapping, or rendering.
constexpr size_t kMaxDocBytes = 32768;
constexpr size_t kMaxFilenameLen = 64;
constexpr size_t kMaxPathLen = 192;
constexpr size_t kMaxBrowserEntries = 96;
constexpr size_t kMaxStatusLen = 64;
constexpr const char* kDocumentsRoot = "/documents";
constexpr uint32_t kDualPreviewDebounceMs = 150;

enum class ViewMode : uint8_t {
    Edit = 0,
    Preview = 1,
    Dual = 2,
};

enum class FontScale : uint8_t {
    Compact2x = 0,    // 2.0x (12x16 cell)
    Standard25x = 1,  // 2.5x (15x20 cell) - default
    Large3x = 2,      // 3.0x (18x24 cell)
};

enum class DisplayFocus : uint8_t {
    Internal = 0,
    External = 1,
};

enum class UiOverlay : uint8_t {
    None = 0,
    Menu,
    FileBrowser,
    FilenameInput,
    ConfirmDiscard,
    ConfirmOverwrite,
    HelpShortcuts,
};

enum class PendingAction : uint8_t {
    None = 0,
    NewDoc,
    OpenBrowser,
    ReturnLauncher,
};

struct FontMetrics {
    float scale;
    uint16_t charW;
    uint16_t charH;
    uint16_t lineH;
};

inline FontMetrics getFontMetrics(FontScale scale) {
    switch (scale) {
        case FontScale::Compact2x:
            return FontMetrics{2.0f, 12, 16, 16};
        case FontScale::Standard25x:
            return FontMetrics{2.5f, 15, 20, 20};
        case FontScale::Large3x:
            return FontMetrics{3.0f, 18, 24, 24};
    }
    return FontMetrics{2.5f, 15, 20, 20};
}

inline FontScale decreaseFontScale(FontScale scale) {
    if (scale == FontScale::Large3x) return FontScale::Standard25x;
    return FontScale::Compact2x;
}

inline FontScale increaseFontScale(FontScale scale) {
    if (scale == FontScale::Compact2x) return FontScale::Standard25x;
    return FontScale::Large3x;
}

inline const char* fontScaleLabel(FontScale scale) {
    switch (scale) {
        case FontScale::Compact2x: return "2x";
        case FontScale::Standard25x: return "2.5x";
        case FontScale::Large3x: return "3x";
    }
    return "2.5x";
}

inline const char* fontScaleLongLabel(FontScale scale) {
    switch (scale) {
        case FontScale::Compact2x: return "2x COMPACT";
        case FontScale::Standard25x: return "2.5x STANDARD";
        case FontScale::Large3x: return "3x LARGE";
    }
    return "2.5x STANDARD";
}

inline const char* viewModeLabel(ViewMode mode) {
    switch (mode) {
        case ViewMode::Edit: return "EDIT";
        case ViewMode::Preview: return "PREVIEW";
        case ViewMode::Dual: return "DUAL";
    }
    return "EDIT";
}

inline const char* viewModeShortLabel(ViewMode mode) {
    switch (mode) {
        case ViewMode::Edit: return "EDIT";
        case ViewMode::Preview: return "PREV";
        case ViewMode::Dual: return "DUAL";
    }
    return "EDIT";
}

// Hardware-independent key event mirror of cardputer_os::KeyEvent so pure
// editor logic and shortcut decoding run identically on host and ESP32-S3.
enum class EditorKeyAction : uint8_t {
    None = 0,
    Char,
    Up,
    Down,
    Left,
    Right,
    Enter,
    Back,
    Esc,
    Tab,
};

struct EditorKeyEvent {
    EditorKeyAction action = EditorKeyAction::None;
    char ch = '\0';
    bool fn = false;
    bool ctrl = false;
    bool shift = false;
    bool isRepeat = false;
};

struct ViewportGeometry {
    uint16_t bodyWidthPx;
    uint16_t bodyHeightPx;
    size_t cols;
    size_t rows;
};

// Minimum text scale on the internal 240x135 screen matches the ADV Console
// scrollable launcher label size (2.5x = 15x20 px).
inline FontScale internalMinFontScale(FontScale scale) {
    return (scale == FontScale::Compact2x) ? FontScale::Standard25x : scale;
}

// External 320x240 body: x=5..314 (w=310, minus 4px scrollbar = 306), y=18..221 (h=204)
// Internal 240x135 body: x=4..234 (w=230, minus 4px scrollbar = 226), y=27..130 (h=104),
//                        always rendered at >= 2.5x (Standard25x or Large3x).
inline ViewportGeometry computeViewportGeometry(bool isExternal, FontScale scale) {
    const FontScale effective = isExternal ? scale : internalMinFontScale(scale);
    const FontMetrics fm = getFontMetrics(effective);
    const uint16_t w = isExternal ? 306 : 226;
    const uint16_t h = isExternal ? 204 : 104;
    const size_t cols = (fm.charW > 0 && w >= fm.charW) ? (w / fm.charW) : 1;
    const size_t rows = (fm.lineH > 0 && h >= fm.lineH) ? (h / fm.lineH) : 1;
    return ViewportGeometry{w, h, cols, rows};
}

}  // namespace markdown_editor
}  // namespace cardputer_os
