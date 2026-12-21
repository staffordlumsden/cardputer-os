#include "NetworkManager.h"

#include <Preferences.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <cstring>

namespace cardputer_os {

namespace {

template <size_t N>
void copyBounded(char (&dest)[N], const char* source) {
    if (!source) {
        dest[0] = '\0';
        return;
    }
    std::strncpy(dest, source, N - 1);
    dest[N - 1] = '\0';
}

}  // namespace

void NetworkManager::begin(bool enabled) {
    loadCredentials();
    setRadioEnabled(enabled);
    if (enabled && hasSavedCredentials()) {
        connectTo(savedSsid_, savedPassword_, false);
    }
}

void NetworkManager::update() {
    if (!radioEnabled_) {
        return;
    }

    if (state_ == NetworkState::Scanning) {
        if (!scanAttemptActive_) {
            if (static_cast<int32_t>(millis() - scanAttemptAtMs_) < 0) {
                return;
            }
            if (!startScanAttempt()) {
                scheduleNextScanAttempt(false);
            }
            return;
        }

        const int16_t result = WiFi.scanComplete();
        if (result >= 0) {
            scanAttemptActive_ = false;
            collectScanResults(result);
            WiFi.scanDelete();
            if (networkCount_ == 0 && scanAttemptIndex_ + 1 < kScanAttemptCount) {
                scheduleNextScanAttempt(true);
            } else {
                finishScan(result);
            }
        } else if (result == WIFI_SCAN_FAILED) {
            scanAttemptActive_ = false;
            WiFi.scanDelete();
            scheduleNextScanAttempt(false);
        }
        return;
    }

    if (WiFi.status() == WL_CONNECTED) {
        const String ssid = WiFi.SSID();
        if (std::strncmp(connectedSsid_, ssid.c_str(), sizeof(connectedSsid_)) != 0) {
            copyBounded(connectedSsid_, ssid.c_str());
            ++revision_;
        }
        if (state_ == NetworkState::Connecting || state_ == NetworkState::Idle ||
            state_ == NetworkState::Failed) {
            if (rememberPending_) {
                saveCredentials(connectedSsid_, pendingPassword_);
                rememberPending_ = false;
                pendingPassword_[0] = '\0';
            }
            lastError_[0] = '\0';
            setState(NetworkState::Connected);
            Serial.printf("[wifi] connected ssid=%s ip=%s\n",
                          connectedSsid_, WiFi.localIP().toString().c_str());
        }
        return;
    }

    if (state_ == NetworkState::Connected) {
        Serial.println("[wifi] disconnected");
        connectedSsid_[0] = '\0';
        connectStartedMs_ = millis();
        setState(NetworkState::Connecting);
    }

    if (state_ == NetworkState::Connecting &&
        millis() - connectStartedMs_ >= kConnectTimeoutMs) {
        setError("Connection timed out");
        setState(NetworkState::Failed);
    }
}

bool NetworkManager::setRadioEnabled(bool enabled) {
    if (enabled == radioEnabled_) {
        return true;
    }
    radioEnabled_ = enabled;
    if (enabled) {
        WiFi.persistent(false);
        WiFi.mode(WIFI_STA);
        WiFi.setAutoReconnect(true);
        setState(NetworkState::Idle);
    } else {
        WiFi.scanDelete();
        scanAttemptActive_ = false;
        scanAttemptIndex_ = 0;
        WiFi.disconnect(true, false);
        networkCount_ = 0;
        connectedSsid_[0] = '\0';
        setState(NetworkState::Disabled);
    }
    return true;
}

bool NetworkManager::startScan() {
    if (!radioEnabled_) {
        setError("Wi-Fi radio is off");
        return false;
    }
    networkCount_ = 0;
    lastError_[0] = '\0';
    scanAttemptIndex_ = 0;
    scanAttemptActive_ = false;
    WiFi.scanDelete();
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(false);
    WiFi.disconnect(false, false);
    const esp_err_t countryResult = esp_wifi_set_country_code("AU", false);
    Serial.printf("[wifi] scan prepare country=AU result=%d\n",
                  static_cast<int>(countryResult));
    scanAttemptAtMs_ = millis() + kScanPreparationDelayMs;
    setState(NetworkState::Scanning);
    return true;
}

bool NetworkManager::startScanAttempt() {
    WiFi.scanDelete();
    const bool passive = scanAttemptIndex_ > 0;
    const uint32_t dwellMs = passive ? 500 : 300;
    Serial.printf("[wifi] scan attempt=%u mode=%s dwell=%lu\n",
                  static_cast<unsigned>(scanAttemptIndex_ + 1),
                  passive ? "passive" : "active",
                  static_cast<unsigned long>(dwellMs));
    const int16_t result = WiFi.scanNetworks(true, true, passive, dwellMs);
    scanAttemptActive_ = result != WIFI_SCAN_FAILED;
    return scanAttemptActive_;
}

void NetworkManager::scheduleNextScanAttempt(bool emptyResult) {
    Serial.printf("[wifi] scan attempt=%u %s\n",
                  static_cast<unsigned>(scanAttemptIndex_ + 1),
                  emptyResult ? "found zero APs" : "failed");
    if (scanAttemptIndex_ + 1 >= kScanAttemptCount) {
        if (emptyResult) finishScan(0);
        else {
            setError("Wi-Fi scan failed");
            setState(NetworkState::Failed);
        }
        return;
    }
    ++scanAttemptIndex_;
    scanAttemptActive_ = false;
    scanAttemptAtMs_ = millis() + kScanPreparationDelayMs;
}

void NetworkManager::finishScan(int16_t rawCount) {
    WiFi.setAutoReconnect(true);
    Serial.printf("[wifi] scan complete raw=%d visible=%u\n", rawCount,
                  static_cast<unsigned>(networkCount_));
    setState(NetworkState::ScanReady);
}

bool NetworkManager::connectTo(const char* ssid, const char* password, bool remember) {
    if (!radioEnabled_ || !ssid || ssid[0] == '\0') {
        setError("SSID is required");
        return false;
    }
    const size_t passwordLength = password ? std::strlen(password) : 0;
    if (passwordLength > kMaxPasswordLength) {
        setError("Password is too long");
        return false;
    }

    copyBounded(connectedSsid_, ssid);
    copyBounded(pendingPassword_, password ? password : "");
    rememberPending_ = remember;
    lastError_[0] = '\0';
    WiFi.setAutoReconnect(true);
    WiFi.begin(ssid, password ? password : "");
    connectStartedMs_ = millis();
    setState(NetworkState::Connecting);
    return true;
}

void NetworkManager::disconnect(bool forgetSaved) {
    WiFi.disconnect(false, forgetSaved);
    connectedSsid_[0] = '\0';
    pendingPassword_[0] = '\0';
    rememberPending_ = false;
    if (forgetSaved) {
        clearCredentials();
    }
    setState(radioEnabled_ ? NetworkState::Idle : NetworkState::Disabled);
}

NetworkStatus NetworkManager::status() const {
    NetworkStatus result;
    result.wifiEnabled = radioEnabled_;
    result.connected = connected();
    result.state = state_;
    return result;
}

bool NetworkManager::connected() const {
    return radioEnabled_ && WiFi.status() == WL_CONNECTED;
}

String NetworkManager::ipAddress() const {
    return connected() ? WiFi.localIP().toString() : String("--");
}

const WifiNetworkInfo* NetworkManager::networkAt(size_t index) const {
    return index < networkCount_ ? &networks_[index] : nullptr;
}

void NetworkManager::setState(NetworkState state) {
    if (state_ != state) {
        state_ = state;
        ++revision_;
    }
}

void NetworkManager::loadCredentials() {
    Preferences prefs;
    if (!prefs.begin(kNvsNamespace, true)) {
        return;
    }
    copyBounded(savedSsid_, prefs.getString("ssid", "").c_str());
    copyBounded(savedPassword_, prefs.getString("pass", "").c_str());
    prefs.end();
}

void NetworkManager::saveCredentials(const char* ssid, const char* password) {
    copyBounded(savedSsid_, ssid);
    copyBounded(savedPassword_, password);
    Preferences prefs;
    if (prefs.begin(kNvsNamespace, false)) {
        prefs.putString("ssid", savedSsid_);
        prefs.putString("pass", savedPassword_);
        prefs.end();
    }
}

void NetworkManager::clearCredentials() {
    savedSsid_[0] = '\0';
    savedPassword_[0] = '\0';
    Preferences prefs;
    if (prefs.begin(kNvsNamespace, false)) {
        prefs.clear();
        prefs.end();
    }
}

void NetworkManager::collectScanResults(int16_t count) {
    networkCount_ = 0;
    for (int16_t i = 0; i < count && networkCount_ < kMaxNetworks; ++i) {
        const String ssid = WiFi.SSID(i);
        if (ssid.length() == 0) {
            continue;
        }
        bool duplicate = false;
        for (size_t j = 0; j < networkCount_; ++j) {
            if (std::strncmp(networks_[j].ssid, ssid.c_str(), sizeof(networks_[j].ssid)) == 0) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) {
            continue;
        }
        WifiNetworkInfo& item = networks_[networkCount_++];
        copyBounded(item.ssid, ssid.c_str());
        item.rssi = WiFi.RSSI(i);
        item.secure = WiFi.encryptionType(i) != WIFI_AUTH_OPEN;
    }
    ++revision_;
}

void NetworkManager::setError(const char* message) {
    copyBounded(lastError_, message);
    ++revision_;
}

}  // namespace cardputer_os
