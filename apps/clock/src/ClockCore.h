#pragma once

#include <cstddef>
#include <cstdint>
#include <ctime>

namespace cardputer_os {
namespace clock_app {

constexpr size_t kMaxSavedCities = 8;
constexpr size_t kMaxSearchResults = 8;
constexpr size_t kMaxStopwatchLaps = 8;

struct TimezonePreset {
    const char* iana;
    const char* label;
    const char* posix;
};

struct SavedCity {
    char name[32] = {0};
    char region[32] = {0};
    char country[28] = {0};
    char ianaTz[48] = {0};
    char posixTz[64] = {0};
    bool tzKnown = false;
};

struct StopwatchState {
    bool running = false;
    uint64_t accumulatedMs = 0;
    uint64_t startedAtMs = 0;
    uint64_t lapsMs[kMaxStopwatchLaps]{};
    size_t lapCount = 0;

    void startOrPause(uint64_t nowMs);
    void reset();
    void recordLap(uint64_t nowMs);
    uint64_t elapsedMs(uint64_t nowMs) const;
};

struct TimerState {
    uint32_t setHours = 0;
    uint32_t setMinutes = 5;
    uint32_t setSeconds = 0;
    bool running = false;
    bool ringing = false;
    uint64_t remainingMs = 5ULL * 60ULL * 1000ULL;
    uint64_t lastTickMs = 0;

    uint64_t configuredTotalMs() const;
    void setDuration(uint32_t h, uint32_t m, uint32_t s);
    void startOrPause(uint64_t nowMs);
    void reset();
    // Returns true on the exact transition to ringing == true.
    bool tick(uint64_t nowMs);
    void stopRinging();
};

enum class AlarmRepeat : uint8_t {
    Once = 0,
    Daily,
    Weekdays,
    Weekends,
};

struct AlarmConfig {
    bool enabled = false;
    uint8_t hour = 7;
    uint8_t minute = 0;
    AlarmRepeat repeat = AlarmRepeat::Once;
    uint8_t volume = 220;  // 0..255
    uint8_t snoozeMinutes = 5;
};

struct AlarmRuntime {
    bool ringing = false;
    time_t snoozeUntilEpoch = 0;
    int64_t lastTriggeredKey = -1;
};

// Looks up an embedded POSIX TZ string for an IANA timezone name.
// Returns nullptr if the IANA zone is not in the offline table.
const char* lookupPosixTz(const char* ianaName);

// Access curated local timezone presets for offline selection.
size_t localTimezonePresetCount();
const TimezonePreset* localTimezonePresetAt(size_t index);

// Formats a UTC epoch in the specified POSIX TZ string without permanently
// altering the caller's process TZ.
bool formatTimeInTz(time_t utcEpoch,
                    const char* posixTz,
                    bool use24h,
                    char* timeOut,
                    size_t timeCap,
                    char* dateOut,
                    size_t dateCap,
                    char* abbrOut,
                    size_t abbrCap);

// Extracts local hour (0..23), minute (0..59), second (0..59) in posixTz.
bool extractTimeComponentsInTz(time_t utcEpoch,
                               const char* posixTz,
                               int& hourOut,
                               int& minuteOut,
                               int& secondOut);

// Formats milliseconds as MM:SS.cc or HH:MM:SS.cc.
void formatStopwatchMs(uint64_t ms, char* out, size_t outCap);

// Formats milliseconds as HH:MM:SS.
void formatTimerMs(uint64_t ms, char* out, size_t outCap);

// Evaluates whether the alarm should fire at utcEpoch in localPosixTz.
// Deduplicates by local YYYYMMDDHHMM key so DST or clock edits never double-fire.
bool evaluateAlarmTrigger(AlarmConfig& cfg,
                          AlarmRuntime& rt,
                          time_t utcEpoch,
                          bool clockValid,
                          const char* localPosixTz);

void snoozeAlarm(const AlarmConfig& cfg, AlarmRuntime& rt, time_t utcEpoch);
void stopAlarm(AlarmRuntime& rt);

const char* alarmRepeatLabel(AlarmRepeat repeat);

// Parses Open-Meteo Geocoding JSON into SavedCity results.
size_t parseOpenMeteoGeocodingJson(const char* jsonText,
                                   SavedCity* outResults,
                                   size_t maxResults);

// Populates default cities (Rockdale/Sydney, Seoul, Tauranga).
void populateDefaultCities(SavedCity* cities, size_t& count, size_t maxCities);

}  // namespace clock_app
}  // namespace cardputer_os
