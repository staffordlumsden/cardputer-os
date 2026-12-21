#include "ClockManager.h"

#include <Preferences.h>
#include <esp_sntp.h>
#include <sys/time.h>
#include <cstring>

namespace cardputer_os {

void ClockManager::begin() {
    Preferences prefs;
    String savedTimezone = kDefaultTimezone;
    if (prefs.begin(kNvsNamespace, true)) {
        savedTimezone = prefs.getString("tz", kDefaultTimezone);
        prefs.end();
    }
    std::strncpy(timezone_, savedTimezone.c_str(), sizeof(timezone_) - 1);
    timezone_[sizeof(timezone_) - 1] = '\0';
    applyTimezone();
    setSource(valid() ? ClockSource::Manual : ClockSource::Unset);
}

void ClockManager::update(bool networkConnected) {
    if (networkConnected && !syncRequested_ && source_ != ClockSource::Ntp) {
        startNetworkSync();
    }

    if (source_ == ClockSource::Syncing) {
        if (sntp_get_sync_status() == SNTP_SYNC_STATUS_COMPLETED && valid()) {
            setSource(ClockSource::Ntp);
        } else if (millis() - syncStartedMs_ >= kSyncTimeoutMs) {
            syncRequested_ = false;
            setSource(valid() ? ClockSource::Manual : ClockSource::Unset);
        }
    }
}

bool ClockManager::setManual(const std::tm& localTime) {
    std::tm candidate = localTime;
    const time_t epoch = mktime(&candidate);
    if (epoch < 1704067200) {
        return false;
    }
    timeval tv{epoch, 0};
    if (settimeofday(&tv, nullptr) != 0) {
        return false;
    }
    syncRequested_ = false;
    setSource(ClockSource::Manual);
    return true;
}

bool ClockManager::setTimezone(const char* posixTimezone) {
    if (!posixTimezone || posixTimezone[0] == '\0' ||
        std::strlen(posixTimezone) >= sizeof(timezone_)) {
        return false;
    }
    std::strncpy(timezone_, posixTimezone, sizeof(timezone_) - 1);
    timezone_[sizeof(timezone_) - 1] = '\0';
    Preferences prefs;
    if (prefs.begin(kNvsNamespace, false)) {
        prefs.putString("tz", timezone_);
        prefs.end();
    }
    applyTimezone();
    ++revision_;
    return true;
}

bool ClockManager::valid() const {
    const time_t now = time(nullptr);
    return now >= 1704067200;
}

const char* ClockManager::sourceLabel() const {
    switch (source_) {
        case ClockSource::Manual: return "MANUAL";
        case ClockSource::Syncing: return "SYNC";
        case ClockSource::Ntp: return "NTP";
        default: return "UNSET";
    }
}

void ClockManager::formatTime(char* output, size_t outputSize) const {
    if (!output || outputSize == 0) {
        return;
    }
    if (!valid()) {
        std::snprintf(output, outputSize, "--:--");
        return;
    }
    const time_t now = time(nullptr);
    std::tm local{};
    localtime_r(&now, &local);
    std::strftime(output, outputSize, "%H:%M", &local);
}

void ClockManager::formatDate(char* output, size_t outputSize) const {
    if (!output || outputSize == 0) {
        return;
    }
    if (!valid()) {
        std::snprintf(output, outputSize, "DATE UNSET");
        return;
    }
    const time_t now = time(nullptr);
    std::tm local{};
    localtime_r(&now, &local);
    std::strftime(output, outputSize, "%a %d %b %Y", &local);
}

void ClockManager::applyTimezone() {
    setenv("TZ", timezone_, 1);
    tzset();
}

void ClockManager::startNetworkSync() {
    configTzTime(timezone_, "pool.ntp.org", "time.cloudflare.com", "time.nist.gov");
    syncRequested_ = true;
    syncStartedMs_ = millis();
    setSource(ClockSource::Syncing);
}

void ClockManager::setSource(ClockSource source) {
    if (source_ != source) {
        source_ = source;
        ++revision_;
    }
}

}  // namespace cardputer_os
