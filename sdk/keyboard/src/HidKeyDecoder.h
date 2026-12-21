#pragma once

#include "KeyEvent.h"

#include <cstddef>
#include <cstdint>

namespace cardputer_os {

// Pure C++11 USB HID keyboard report decoder (BLE HOGP Boot & Standard Reports).
// Translates 7-, 8-, or 9-byte HID keyboard input reports into Cardputer OS KeyEvents
// with zero dynamic allocation and zero hardware/RTOS dependencies.
class HidKeyDecoder {
public:
    void reset();

    // Decode a single HID input report, emitting newly pressed keys into outEvents.
    // Returns the number of KeyEvents written (0..maxEvents).
    size_t decodeReport(const uint8_t* data,
                        size_t len,
                        KeyEvent* outEvents,
                        size_t maxEvents);

    // Returns true and populates outEvent if a non-modifier key is currently held
    // (used for auto-repeat by KeyboardManager).
    bool hasHeldKey(KeyEvent& outEvent) const;

    bool capsLock() const { return capsLock_; }

    // Pure helper: translate a single USB HID usage code + modifier bitmask to KeyEvent.
    static KeyEvent translateUsage(uint8_t usage, uint8_t modifiers, bool capsLock);

private:
    uint8_t prevKeys_[6] = {0, 0, 0, 0, 0, 0};
    uint8_t prevModifiers_ = 0;
    uint8_t lastPressedUsage_ = 0;
    bool capsLock_ = false;
};

}  // namespace cardputer_os
