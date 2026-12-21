#pragma once

#include <cstddef>
#include <cstdint>
#include "TerminalTypes.h"

namespace terminal_app {

enum class KeyInputAction : uint8_t {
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

struct TerminalKeyInput {
    KeyInputAction action = KeyInputAction::None;
    char ch = '\0';
    bool fn = false;
    bool ctrl = false;
    bool shift = false;
    bool isRepeat = false;
};

enum class LocalKeyAction : uint8_t {
    None = 0,
    OpenLocalMenu,
    ToggleFocus,
    ScrollUp,
    ScrollDown,
    PanLeft,
    PanRight,
    TextSmaller,
    TextLarger,
};

struct EncodedKeyOutput {
    uint8_t bytes[8] = {};
    size_t length = 0;
    LocalKeyAction localAction = LocalKeyAction::None;
    bool suppressedRepeat = false;
};

class KeyEncoder {
public:
    static EncodedKeyOutput encodeTerminalKey(const TerminalKeyInput& ev,
                                              const TerminalSettings& settings,
                                              bool appCursorKeys,
                                              bool altScreenActive = false);
};

}  // namespace terminal_app
