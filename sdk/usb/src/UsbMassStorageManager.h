#pragma once

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "StorageManager.h"

namespace cardputer_os {

enum class UsbStorageState : uint8_t {
    Idle = 0,
    WaitingForHost,
    Connected,
    Ejected,
    Error,
};

class UsbMassStorageManager {
public:
    UsbMassStorageManager();

    void begin(StorageManager& storage);
    bool activate();
    bool deactivate();
    void update();

    UsbStorageState state() const { return state_; }
    bool active() const { return active_; }
    bool connected() const { return state_ == UsbStorageState::Connected; }
    bool canCloseSafely() const { return state_ != UsbStorageState::Connected; }
    uint8_t animationPhase() const { return animationPhase_; }
    uint32_t revision() const { return revision_; }
    const char* statusText() const;
    const char* lastError() const { return lastError_; }

    // TinyUSB's C callbacks forward through these entry points.
    static int32_t handleRead(uint32_t lba,
                              uint32_t offset,
                              void* buffer,
                              uint32_t size);
    static int32_t handleWrite(uint32_t lba,
                               uint32_t offset,
                               uint8_t* buffer,
                               uint32_t size);
    static bool handleStartStop(uint8_t powerCondition,
                                bool start,
                                bool loadEject);
    static bool mediaReady();
    static uint32_t sectorCount();
    static uint16_t sectorSize();

private:
    bool beginUsbDevice();
    void endUsbDevice();
    static void usbTask(void* argument);
    void setState(UsbStorageState state);
    void setError(const char* message);
    void noteHostActivity();

    static UsbMassStorageManager* instance_;

    StorageManager* storage_ = nullptr;
    volatile UsbStorageState state_ = UsbStorageState::Idle;
    volatile bool active_ = false;
    volatile bool ejectPending_ = false;
    volatile bool usbMounted_ = false;
    volatile uint32_t revision_ = 0;
    void* usbPhy_ = nullptr;
    TaskHandle_t usbTaskHandle_ = nullptr;
    uint32_t lastAnimationMs_ = 0;
    uint8_t animationPhase_ = 0;
    char lastError_[64] = {0};
};

}  // namespace cardputer_os
