#pragma once

#include <Arduino.h>
#include <cstdint>

namespace cardputer_os {

enum class NetworkState : uint8_t {
    Disabled = 0,
    Idle,
    Scanning,
    ScanReady,
    Connecting,
    Connected,
    Failed,
};

struct NetworkStatus {
    bool wifiEnabled = false;
    bool connected = false;
    NetworkState state = NetworkState::Disabled;
};

struct WifiNetworkInfo {
    char ssid[33] = {0};
    int32_t rssi = -127;
    bool secure = true;
};

class NetworkManager {
public:
    static constexpr size_t kMaxNetworks = 16;
    static constexpr size_t kMaxPasswordLength = 63;

    void begin(bool enabled = true);
    void update();

    bool setRadioEnabled(bool enabled);
    bool startScan();
    bool connectTo(const char* ssid, const char* password, bool remember = true);
    void disconnect(bool forgetSaved = false);

    NetworkState state() const { return state_; }
    NetworkStatus status() const;
    bool radioEnabled() const { return radioEnabled_; }
    bool connected() const;
    bool hasSavedCredentials() const { return savedSsid_[0] != '\0'; }
    const char* connectedSsid() const { return connectedSsid_; }
    String ipAddress() const;
    const char* lastError() const { return lastError_; }

    size_t networkCount() const { return networkCount_; }
    const WifiNetworkInfo* networkAt(size_t index) const;
    uint32_t revision() const { return revision_; }

private:
    static constexpr const char* kNvsNamespace = "adv_network";
    static constexpr uint32_t kConnectTimeoutMs = 20000;
    static constexpr uint32_t kScanPreparationDelayMs = 300;
    static constexpr uint8_t kScanAttemptCount = 2;

    void setState(NetworkState state);
    bool startScanAttempt();
    void scheduleNextScanAttempt(bool emptyResult);
    void finishScan(int16_t rawCount);
    void loadCredentials();
    void saveCredentials(const char* ssid, const char* password);
    void clearCredentials();
    void collectScanResults(int16_t count);
    void setError(const char* message);

    NetworkState state_ = NetworkState::Disabled;
    WifiNetworkInfo networks_[kMaxNetworks]{};
    size_t networkCount_ = 0;
    bool radioEnabled_ = false;
    uint32_t connectStartedMs_ = 0;
    uint32_t scanAttemptAtMs_ = 0;
    uint8_t scanAttemptIndex_ = 0;
    bool scanAttemptActive_ = false;
    uint32_t revision_ = 0;
    char savedSsid_[33] = {0};
    char savedPassword_[kMaxPasswordLength + 1] = {0};
    char pendingPassword_[kMaxPasswordLength + 1] = {0};
    char connectedSsid_[33] = {0};
    bool rememberPending_ = false;
    char lastError_[80] = {0};
};

}  // namespace cardputer_os
