#pragma once

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <cstdint>

#include "KeyEvent.h"

namespace cardputer_os {

class KeyboardManager {
public:
    void begin();
    void end();
    bool poll(KeyEvent& outEvent);
    bool pollInjected(KeyEvent& outEvent);
    bool injectEvent(const KeyEvent& event);

    void setRepeatTimings(uint32_t delayMs, uint32_t rateMs);

private:
    KeyEvent translateCurrentState() const;

    uint32_t repeatDelayMs_ = 380;
    uint32_t repeatRateMs_ = 85;
    uint32_t lastKeyTimeMs_ = 0;
    uint32_t lastRepeatTimeMs_ = 0;
    bool hadKey_ = false;
    KeyEvent lastEvent_{};
    QueueHandle_t injectedQueue_ = nullptr;
};

}  // namespace cardputer_os
