#pragma once

#include "HidKeyDecoder.h"
#include "KeyEvent.h"

#include <cstddef>
#include <cstdint>

namespace cardputer_os {

enum class BleKeyboardState : uint8_t {
    Disabled = 0,
    Idle,
    Scanning,
    ScanReady,
    Connecting,
    PairingPin,
    Connected,
    Failed,
};

struct BleScannedDevice {
    char name[33] = {0};
    char address[18] = {0};
    uint8_t addressType = 0;
    int32_t rssi = -127;
    bool isHid = false;
    bool hasName = false;
};

class BleKeyboardManager {
public:
    static constexpr size_t kMaxDevices = 16;
    static constexpr size_t kEventQueueSize = 32;

    static BleKeyboardManager& instance();

    // Load saved pairing from NVS; if enabled and autoReconnect is true,
    // starts non-blocking background reconnection to the saved keyboard.
    void begin(bool autoReconnect = true);
    void update();

    // Cleanly disconnect before rebooting/returning to launcher.
    void shutdown();

    bool startScan(uint32_t durationSec = 6);
    void stopScan();

    bool connectToScanned(size_t index);
    bool reconnectSaved();
    bool restoreSavedDevice(const char* address,
                            uint8_t addressType,
                            const char* name,
                            bool autoReconnectNow = true);
    void disconnect(bool forgetSaved = false);
    void setEnabled(bool enabled);

    // Non-blocking dequeue of translated BLE HID key events (plus auto-repeat).
    bool popKeyEvent(KeyEvent& outEvent,
                     uint32_t nowMs,
                     uint32_t repeatDelayMs,
                     uint32_t repeatRateMs);

    BleKeyboardState state() const;
    bool isEnabled() const;
    bool isConnected() const;
    bool hasSavedDevice() const;

    void copySavedName(char* out, size_t cap) const;
    void copySavedAddress(char* out, size_t cap) const;
    uint8_t savedAddressType() const;
    void copyConnectedName(char* out, size_t cap) const;
    void copyConnectedAddress(char* out, size_t cap) const;
    void copyLastError(char* out, size_t cap) const;
    uint32_t activePasskey() const;

    size_t deviceCount() const;
    bool copyDeviceAt(size_t index, BleScannedDevice& out) const;
    uint32_t revision() const;

private:
    BleKeyboardManager() = default;
    BleKeyboardManager(const BleKeyboardManager&) = delete;
    BleKeyboardManager& operator=(const BleKeyboardManager&) = delete;
};

}  // namespace cardputer_os
