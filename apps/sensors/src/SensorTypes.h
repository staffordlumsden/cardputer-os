#pragma once

#include <cstddef>
#include <cstdint>

namespace cardputer_os {
namespace sensors_app {

enum class SensorTab : uint8_t {
    Imu = 0,
    Mic = 1,
    Temp = 2,
    Radio = 3,
    Keyboard = 4,
    Count = 5,
};

inline const char* tabShortLabel(SensorTab tab) {
    switch (tab) {
        case SensorTab::Imu: return "IMU";
        case SensorTab::Mic: return "MIC";
        case SensorTab::Temp: return "TEMP";
        case SensorTab::Radio: return "RADIO";
        case SensorTab::Keyboard: return "KEYS";
        default: return "---";
    }
}

inline const char* tabLongLabel(SensorTab tab) {
    switch (tab) {
        case SensorTab::Imu: return "IMU 6-AXIS";
        case SensorTab::Mic: return "MICROPHONE";
        case SensorTab::Temp: return "SOC TEMP";
        case SensorTab::Radio: return "WIFI / BLE";
        case SensorTab::Keyboard: return "KEYBOARD";
        default: return "SENSORS";
    }
}

struct ImuState {
    bool available = false;
    float ax = 0.0f;
    float ay = 0.0f;
    float az = 1.0f;
    float gx = 0.0f;
    float gy = 0.0f;
    float gz = 0.0f;
    float pitchDeg = 0.0f;
    float rollDeg = 0.0f;
    float yawDeg = 0.0f;
    float imuTempC = 0.0f;
    bool imuTempValid = false;
    bool orientationInitialized = false;
};

static constexpr size_t kEqBands = 16;
static constexpr size_t kMicFftSize = 256;
static constexpr uint32_t kMicSampleRate = 16000;

struct MicState {
    bool available = false;
    bool active = false;
    float dbFs = -60.0f;
    float peakDbFs = -60.0f;
    uint16_t dominantHz = 0;
    uint8_t bands[kEqBands] = {0};     // 0..100 normalized height
    uint8_t peakHold[kEqBands] = {0};  // 0..100 decaying peak ticks
};

static constexpr size_t kTempHistoryLen = 76;

struct TempState {
    bool socValid = false;
    float socTempC = 0.0f;
    float minSocC = 0.0f;
    float maxSocC = 0.0f;
    bool imuValid = false;
    float imuTempC = 0.0f;
    int32_t batteryMv = 0;
    int32_t batteryPct = -1;
    int16_t historyDeciC[kTempHistoryLen] = {0};  // tenths of deg C
    size_t historyCount = 0;
    size_t historyHead = 0;
};

static constexpr size_t kMaxBlePeers = 4;

struct RadioState {
    bool wifiEnabled = false;
    bool wifiConnected = false;
    char wifiStatus[16] = "OFF";
    char wifiSsid[33] = "";
    int32_t wifiChannel = 0;
    int32_t wifiRssi = -127;
    char wifiIp[20] = "";

    bool bleEnabled = false;
    char bleMac[18] = "--:--:--:--:--:--";
    size_t bleConnectedCount = 0;
    char blePeers[kMaxBlePeers][18] = {{0}};

    uint8_t selectedControl = 0;  // 0 = Wi-Fi toggle, 1 = BLE toggle
};

static constexpr int kKbRows = 4;
static constexpr int kKbCols = 14;

struct KeyboardMatrixState {
    bool pressed[kKbRows][kKbCols] = {{false}};
    bool shiftActive = false;
    bool capsActive = false;
    bool fnActive = false;
    bool ctrlActive = false;
    bool optActive = false;
    bool altActive = false;
    uint8_t pressedCount = 0;
    char comboText[48] = "PRESS ANY KEY";
};

struct SensorsModel {
    SensorTab activeTab = SensorTab::Imu;
    bool externalReady = false;
    ImuState imu{};
    MicState mic{};
    TempState temp{};
    RadioState radio{};
    KeyboardMatrixState kb{};
};

}  // namespace sensors_app
}  // namespace cardputer_os
