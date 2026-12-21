#pragma once

#include <cstdint>

namespace cardputer_os {

enum class KeyAction : uint8_t {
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

struct KeyEvent {
    KeyAction action = KeyAction::None;
    char ch = 0;
    bool fn = false;
    bool ctrl = false;
    bool shift = false;
    bool isRepeat = false;
};

}  // namespace cardputer_os
