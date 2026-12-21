#include "HidKeyDecoder.h"

#include <cstring>

namespace cardputer_os {

namespace {

constexpr uint8_t kModLCtrl = 0x01;
constexpr uint8_t kModLShift = 0x02;
constexpr uint8_t kModLAlt = 0x04;
constexpr uint8_t kModRCtrl = 0x10;
constexpr uint8_t kModRShift = 0x20;
constexpr uint8_t kModRAlt = 0x40;

bool arrayContains(const uint8_t keys[6], uint8_t usage) {
    for (int i = 0; i < 6; ++i) {
        if (keys[i] == usage) return true;
    }
    return false;
}

}  // namespace

void HidKeyDecoder::reset() {
    std::memset(prevKeys_, 0, sizeof(prevKeys_));
    prevModifiers_ = 0;
    lastPressedUsage_ = 0;
}

KeyEvent HidKeyDecoder::translateUsage(uint8_t usage, uint8_t modifiers, bool capsLock) {
    KeyEvent ev{};
    if (usage == 0 || usage == 0x01 || usage == 0x02 || usage == 0x03) {
        return ev;
    }

    const bool ctrl = (modifiers & (kModLCtrl | kModRCtrl)) != 0;
    const bool shift = (modifiers & (kModLShift | kModRShift)) != 0;
    const bool alt = (modifiers & (kModLAlt | kModRAlt)) != 0;

    ev.ctrl = ctrl;
    ev.shift = shift;
    // External BLE keyboards do not transmit a hardware Fn key over HID;
    // map Alt to fn so Alt+Enter (menu) and Alt+Up/Down (scrollback) work cleanly.
    ev.fn = alt;

    // Letters A..Z (HID usage 0x04..0x1D).
    if (usage >= 0x04 && usage <= 0x1D) {
        ev.action = KeyAction::Char;
        const bool upper = !ctrl && (shift != capsLock);
        ev.ch = static_cast<char>((upper ? 'A' : 'a') + (usage - 0x04));
        return ev;
    }

    // Number row 1..9, 0 (HID usage 0x1E..0x27).
    if (usage >= 0x1E && usage <= 0x27) {
        static const char kDigits[] = "1234567890";
        static const char kShiftDigits[] = "!@#$%^&*()";
        ev.action = KeyAction::Char;
        ev.ch = shift ? kShiftDigits[usage - 0x1E] : kDigits[usage - 0x1E];
        return ev;
    }

    switch (usage) {
        case 0x28:  // Return / Enter
        case 0x58:  // Keypad Enter
            ev.action = KeyAction::Enter;
            return ev;
        case 0x29:  // Escape
            ev.action = KeyAction::Esc;
            return ev;
        case 0x2A:  // Backspace
            ev.action = KeyAction::Back;
            return ev;
        case 0x2B:  // Tab
            ev.action = KeyAction::Tab;
            return ev;
        case 0x2C:  // Space
            ev.action = KeyAction::Char;
            ev.ch = ' ';
            return ev;

        // Punctuation (US QWERTY).
        case 0x2D: ev.action = KeyAction::Char; ev.ch = shift ? '_' : '-'; return ev;
        case 0x2E: ev.action = KeyAction::Char; ev.ch = shift ? '+' : '='; return ev;
        case 0x2F: ev.action = KeyAction::Char; ev.ch = shift ? '{' : '['; return ev;
        case 0x30: ev.action = KeyAction::Char; ev.ch = shift ? '}' : ']'; return ev;
        case 0x31: ev.action = KeyAction::Char; ev.ch = shift ? '|' : '\\'; return ev;
        case 0x32: ev.action = KeyAction::Char; ev.ch = shift ? '~' : '#'; return ev;
        case 0x33: ev.action = KeyAction::Char; ev.ch = shift ? ':' : ';'; return ev;
        case 0x34: ev.action = KeyAction::Char; ev.ch = shift ? '"' : '\''; return ev;
        case 0x35: ev.action = KeyAction::Char; ev.ch = shift ? '~' : '`'; return ev;
        case 0x36: ev.action = KeyAction::Char; ev.ch = shift ? '<' : ','; return ev;
        case 0x37: ev.action = KeyAction::Char; ev.ch = shift ? '>' : '.'; return ev;
        case 0x38: ev.action = KeyAction::Char; ev.ch = shift ? '?' : '/'; return ev;

        // Navigation & Function shortcuts mapped to Cardputer OS actions.
        case 0x4F: ev.action = KeyAction::Right; return ev;
        case 0x50: ev.action = KeyAction::Left; return ev;
        case 0x51: ev.action = KeyAction::Down; return ev;
        case 0x52: ev.action = KeyAction::Up; return ev;

        case 0x4A:  // Home -> Fn+Left
            ev.action = KeyAction::Left;
            ev.fn = true;
            return ev;
        case 0x4D:  // End -> Fn+Right
            ev.action = KeyAction::Right;
            ev.fn = true;
            return ev;
        case 0x4B:  // Page Up -> Fn+Up (Terminal scrollback up)
            ev.action = KeyAction::Up;
            ev.fn = true;
            return ev;
        case 0x4E:  // Page Down -> Fn+Down (Terminal scrollback down)
            ev.action = KeyAction::Down;
            ev.fn = true;
            return ev;
        case 0x4C:  // Forward Delete -> Backspace
            ev.action = KeyAction::Back;
            return ev;
        case 0x3A:  // F1 -> Fn+Enter (App Menu)
        case 0x65:  // Application / Menu key -> Fn+Enter (App Menu)
            ev.action = KeyAction::Enter;
            ev.fn = true;
            return ev;

        // Keypad arithmetic & digits.
        case 0x54: ev.action = KeyAction::Char; ev.ch = '/'; return ev;
        case 0x55: ev.action = KeyAction::Char; ev.ch = '*'; return ev;
        case 0x56: ev.action = KeyAction::Char; ev.ch = '-'; return ev;
        case 0x57: ev.action = KeyAction::Char; ev.ch = '+'; return ev;
        case 0x59: case 0x5A: case 0x5B: case 0x5C: case 0x5D:
        case 0x5E: case 0x5F: case 0x60: case 0x61:
            ev.action = KeyAction::Char;
            ev.ch = static_cast<char>('1' + (usage - 0x59));
            return ev;
        case 0x62: ev.action = KeyAction::Char; ev.ch = '0'; return ev;
        case 0x63: ev.action = KeyAction::Char; ev.ch = '.'; return ev;
        default:
            return ev;
    }
}

size_t HidKeyDecoder::decodeReport(const uint8_t* data,
                                   size_t len,
                                   KeyEvent* outEvents,
                                   size_t maxEvents) {
    if (!data || len < 3) {
        return 0;
    }

    uint8_t modifiers = 0;
    uint8_t curKeys[6] = {0, 0, 0, 0, 0, 0};

    if (len >= 9 && data[2] == 0) {
        // 9-byte report with leading Report ID byte: [id, mod, reserved, k0..k5].
        modifiers = data[1];
        for (int i = 0; i < 6; ++i) curKeys[i] = data[3 + i];
    } else if (len >= 8) {
        // Standard 8-byte BLE HID Boot/Input report: [mod, reserved, k0..k5].
        modifiers = data[0];
        for (int i = 0; i < 6; ++i) curKeys[i] = data[2 + i];
    } else if (len == 7) {
        // Compact 7-byte report without reserved byte: [mod, k0..k5].
        modifiers = data[0];
        for (int i = 0; i < 6; ++i) curKeys[i] = data[1 + i];
    } else {
        // Short report: [mod, reserved, k0..].
        modifiers = data[0];
        const size_t keyBytes = len - 2;
        for (size_t i = 0; i < keyBytes && i < 6; ++i) {
            curKeys[i] = data[2 + i];
        }
    }

    // Ignore HID Phantom / ErrorRollOver frame (all 0x01).
    if (curKeys[0] == 0x01) {
        return 0;
    }

    size_t emitted = 0;
    for (int i = 0; i < 6; ++i) {
        const uint8_t usage = curKeys[i];
        if (usage == 0 || arrayContains(prevKeys_, usage)) {
            continue;
        }
        if (usage == 0x39) {
            capsLock_ = !capsLock_;
            continue;
        }
        const KeyEvent ev = translateUsage(usage, modifiers, capsLock_);
        if (ev.action != KeyAction::None) {
            lastPressedUsage_ = usage;
            if (outEvents && emitted < maxEvents) {
                outEvents[emitted++] = ev;
            }
        }
    }

    // Clear held repeat tracking if the last pressed key was released.
    if (lastPressedUsage_ != 0 && !arrayContains(curKeys, lastPressedUsage_)) {
        lastPressedUsage_ = 0;
    }

    std::memcpy(prevKeys_, curKeys, sizeof(prevKeys_));
    prevModifiers_ = modifiers;
    return emitted;
}

bool HidKeyDecoder::hasHeldKey(KeyEvent& outEvent) const {
    if (lastPressedUsage_ == 0) {
        return false;
    }
    outEvent = translateUsage(lastPressedUsage_, prevModifiers_, capsLock_);
    return outEvent.action != KeyAction::None;
}

}  // namespace cardputer_os
