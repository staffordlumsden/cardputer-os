#pragma once

#include <Arduino.h>
#include <cstdint>
#include <ctime>

namespace cardputer_os {

enum class ClockSource : uint8_t {
    Unset = 0,
    Manual,
    Syncing,
    Ntp,
};

class ClockManager {
public:
    static constexpr const char* kDefaultTimezone = "AEST-10AEDT,M10.1.0,M4.1.0/3";

    void begin();
    void update(bool networkConnected);
    bool setManual(const std::tm& localTime);
    bool setTimezone(const char* posixTimezone);

    bool valid() const;
    ClockSource source() const { return source_; }
    const char* sourceLabel() const;
    void formatTime(char* output, size_t outputSize) const;
    void formatDate(char* output, size_t outputSize) const;
    uint32_t revision() const { return revision_; }

private:
    static constexpr const char* kNvsNamespace = "adv_clock";
    static constexpr uint32_t kSyncTimeoutMs = 30000;

    void applyTimezone();
    void startNetworkSync();
    void setSource(ClockSource source);

    char timezone_[64] = {0};
    ClockSource source_ = ClockSource::Unset;
    bool syncRequested_ = false;
    uint32_t syncStartedMs_ = 0;
    uint32_t revision_ = 0;
};

}  // namespace cardputer_os
