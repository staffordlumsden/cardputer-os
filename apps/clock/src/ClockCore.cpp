#include "ClockCore.h"

#include <ArduinoJson.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace cardputer_os {
namespace clock_app {

namespace {

constexpr TimezonePreset kTimezoneTable[] = {
    {"Australia/Sydney", "Sydney (AEST/AEDT)", "AEST-10AEDT,M10.1.0,M4.1.0/3"},
    {"Australia/Melbourne", "Melbourne (AEST/AEDT)", "AEST-10AEDT,M10.1.0,M4.1.0/3"},
    {"Australia/Brisbane", "Brisbane (AEST)", "AEST-10"},
    {"Australia/Adelaide", "Adelaide (ACST/ACDT)", "ACST-9:30ACDT,M10.1.0,M4.1.0/3"},
    {"Australia/Perth", "Perth (AWST)", "AWST-8"},
    {"Australia/Hobart", "Hobart (AEST/AEDT)", "AEST-10AEDT,M10.1.0,M4.1.0/3"},
    {"Australia/Darwin", "Darwin (ACST)", "ACST-9:30"},
    {"Pacific/Auckland", "Auckland/Tauranga (NZ)", "NZST-12NZDT,M9.5.0,M4.1.0/3"},
    {"Pacific/Fiji", "Fiji (FJT)", "<+12>-12"},
    {"Asia/Seoul", "Seoul (KST)", "KST-9"},
    {"Asia/Tokyo", "Tokyo (JST)", "JST-9"},
    {"Asia/Singapore", "Singapore (SGT)", "<+08>-8"},
    {"Asia/Hong_Kong", "Hong Kong (HKT)", "HKT-8"},
    {"Asia/Shanghai", "Shanghai/Beijing (CST)", "CST-8"},
    {"Asia/Taipei", "Taipei (CST)", "CST-8"},
    {"Asia/Manila", "Manila (PST)", "PST-8"},
    {"Asia/Bangkok", "Bangkok (ICT)", "<+07>-7"},
    {"Asia/Jakarta", "Jakarta (WIB)", "WIB-7"},
    {"Asia/Ho_Chi_Minh", "Ho Chi Minh (ICT)", "<+07>-7"},
    {"Asia/Kolkata", "India (IST)", "IST-5:30"},
    {"Asia/Dubai", "Dubai (GST)", "<+04>-4"},
    {"Asia/Riyadh", "Riyadh (AST)", "<+03>-3"},
    {"Europe/London", "London (GMT/BST)", "GMT0BST,M3.5.0/1,M10.5.0"},
    {"Europe/Dublin", "Dublin (GMT/IST)", "IST-1GMT0,M10.5.0,M3.5.0/1"},
    {"Europe/Paris", "Paris (CET/CEST)", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"Europe/Berlin", "Berlin (CET/CEST)", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"Europe/Rome", "Rome (CET/CEST)", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"Europe/Madrid", "Madrid (CET/CEST)", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"Europe/Amsterdam", "Amsterdam (CET/CEST)", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"Europe/Zurich", "Zurich (CET/CEST)", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"Europe/Stockholm", "Stockholm (CET/CEST)", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"Europe/Warsaw", "Warsaw (CET/CEST)", "CET-1CEST,M3.5.0,M10.5.0/3"},
    {"Europe/Athens", "Athens (EET/EEST)", "EET-2EEST,M3.5.0/3,M10.5.0/4"},
    {"Europe/Istanbul", "Istanbul (TRT)", "<+03>-3"},
    {"America/New_York", "New York (EST/EDT)", "EST5EDT,M3.2.0,M11.1.0"},
    {"America/Toronto", "Toronto (EST/EDT)", "EST5EDT,M3.2.0,M11.1.0"},
    {"America/Chicago", "Chicago (CST/CDT)", "CST6CDT,M3.2.0,M11.1.0"},
    {"America/Denver", "Denver (MST/MDT)", "MST7MDT,M3.2.0,M11.1.0"},
    {"America/Phoenix", "Phoenix (MST)", "MST7"},
    {"America/Los_Angeles", "Los Angeles (PST/PDT)", "PST8PDT,M3.2.0,M11.1.0"},
    {"America/Vancouver", "Vancouver (PST/PDT)", "PST8PDT,M3.2.0,M11.1.0"},
    {"America/Anchorage", "Anchorage (AKST/AKDT)", "AKST9AKDT,M3.2.0,M11.1.0"},
    {"Pacific/Honolulu", "Honolulu (HST)", "HST10"},
    {"America/Sao_Paulo", "Sao Paulo (BRT)", "<-03>3"},
    {"America/Argentina/Buenos_Aires", "Buenos Aires (ART)", "<-03>3"},
    {"America/Mexico_City", "Mexico City (CST)", "CST6"},
    {"Africa/Johannesburg", "Johannesburg (SAST)", "SAST-2"},
    {"Africa/Cairo", "Cairo (EET/EEST)", "EET-2EEST,M4.5.5/0,M10.5.4/24"},
    {"UTC", "UTC", "UTC0"},
    {"Etc/UTC", "UTC", "UTC0"},
};

void copyBounded(char* dst, size_t cap, const char* src) {
    if (!dst || cap == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    std::strncpy(dst, src, cap - 1);
    dst[cap - 1] = '\0';
}

bool dayMatchesRepeat(int tmWday, AlarmRepeat repeat) {
    switch (repeat) {
        case AlarmRepeat::Once:
        case AlarmRepeat::Daily:
            return true;
        case AlarmRepeat::Weekdays:
            return tmWday >= 1 && tmWday <= 5;
        case AlarmRepeat::Weekends:
            return tmWday == 0 || tmWday == 6;
        default:
            return false;
    }
}

}  // namespace

void StopwatchState::startOrPause(uint64_t nowMs) {
    if (running) {
        if (nowMs >= startedAtMs) {
            accumulatedMs += (nowMs - startedAtMs);
        }
        running = false;
    } else {
        startedAtMs = nowMs;
        running = true;
    }
}

void StopwatchState::reset() {
    running = false;
    accumulatedMs = 0;
    startedAtMs = 0;
    lapCount = 0;
}

void StopwatchState::recordLap(uint64_t nowMs) {
    const uint64_t cur = elapsedMs(nowMs);
    if (lapCount < kMaxStopwatchLaps) {
        lapsMs[lapCount++] = cur;
    } else {
        for (size_t i = 1; i < kMaxStopwatchLaps; ++i) {
            lapsMs[i - 1] = lapsMs[i];
        }
        lapsMs[kMaxStopwatchLaps - 1] = cur;
    }
}

uint64_t StopwatchState::elapsedMs(uint64_t nowMs) const {
    if (!running) return accumulatedMs;
    return accumulatedMs + (nowMs >= startedAtMs ? (nowMs - startedAtMs) : 0);
}

uint64_t TimerState::configuredTotalMs() const {
    return (static_cast<uint64_t>(setHours) * 3600ULL +
            static_cast<uint64_t>(setMinutes) * 60ULL +
            static_cast<uint64_t>(setSeconds)) *
           1000ULL;
}

void TimerState::setDuration(uint32_t h, uint32_t m, uint32_t s) {
    setHours = std::min<uint32_t>(h, 99);
    setMinutes = std::min<uint32_t>(m, 59);
    setSeconds = std::min<uint32_t>(s, 59);
    running = false;
    ringing = false;
    remainingMs = configuredTotalMs();
}

void TimerState::startOrPause(uint64_t nowMs) {
    if (ringing) {
        ringing = false;
        return;
    }
    if (running) {
        tick(nowMs);
        running = false;
    } else {
        if (remainingMs == 0) {
            remainingMs = configuredTotalMs();
        }
        if (remainingMs > 0) {
            lastTickMs = nowMs;
            running = true;
        }
    }
}

void TimerState::reset() {
    running = false;
    ringing = false;
    remainingMs = configuredTotalMs();
    lastTickMs = 0;
}

bool TimerState::tick(uint64_t nowMs) {
    if (!running) return false;
    if (nowMs <= lastTickMs) return false;
    const uint64_t delta = nowMs - lastTickMs;
    lastTickMs = nowMs;
    if (delta >= remainingMs) {
        remainingMs = 0;
        running = false;
        ringing = true;
        return true;
    }
    remainingMs -= delta;
    return false;
}

void TimerState::stopRinging() {
    ringing = false;
}

const char* lookupPosixTz(const char* ianaName) {
    if (!ianaName || ianaName[0] == '\0') return nullptr;
    for (size_t i = 0; i < sizeof(kTimezoneTable) / sizeof(kTimezoneTable[0]); ++i) {
        if (std::strcmp(kTimezoneTable[i].iana, ianaName) == 0) {
            return kTimezoneTable[i].posix;
        }
    }
    return nullptr;
}

size_t localTimezonePresetCount() {
    return sizeof(kTimezoneTable) / sizeof(kTimezoneTable[0]);
}

const TimezonePreset* localTimezonePresetAt(size_t index) {
    return index < localTimezonePresetCount() ? &kTimezoneTable[index] : nullptr;
}

bool formatTimeInTz(time_t utcEpoch,
                    const char* posixTz,
                    bool use24h,
                    char* timeOut,
                    size_t timeCap,
                    char* dateOut,
                    size_t dateCap,
                    char* abbrOut,
                    size_t abbrCap) {
    if (!posixTz || posixTz[0] == '\0') return false;
    const char* prevTz = std::getenv("TZ");
    char savedTz[96] = {0};
    bool hadPrev = false;
    if (prevTz) {
        copyBounded(savedTz, sizeof(savedTz), prevTz);
        hadPrev = true;
    }

    setenv("TZ", posixTz, 1);
    tzset();
    std::tm local{};
    localtime_r(&utcEpoch, &local);

    if (timeOut && timeCap > 0) {
        std::strftime(timeOut, timeCap, use24h ? "%H:%M:%S" : "%I:%M:%S %p", &local);
    }
    if (dateOut && dateCap > 0) {
        std::strftime(dateOut, dateCap, "%a %d %b %Y", &local);
    }
    if (abbrOut && abbrCap > 0) {
        std::strftime(abbrOut, abbrCap, "%Z", &local);
    }

    if (hadPrev) {
        setenv("TZ", savedTz, 1);
    } else {
        unsetenv("TZ");
    }
    tzset();
    return true;
}

bool extractTimeComponentsInTz(time_t utcEpoch,
                               const char* posixTz,
                               int& hourOut,
                               int& minuteOut,
                               int& secondOut) {
    if (!posixTz || posixTz[0] == '\0') return false;
    const char* prevTz = std::getenv("TZ");
    char savedTz[96] = {0};
    bool hadPrev = false;
    if (prevTz) {
        copyBounded(savedTz, sizeof(savedTz), prevTz);
        hadPrev = true;
    }

    setenv("TZ", posixTz, 1);
    tzset();
    std::tm local{};
    localtime_r(&utcEpoch, &local);
    hourOut = local.tm_hour;
    minuteOut = local.tm_min;
    secondOut = local.tm_sec;

    if (hadPrev) {
        setenv("TZ", savedTz, 1);
    } else {
        unsetenv("TZ");
    }
    tzset();
    return true;
}

void formatStopwatchMs(uint64_t ms, char* out, size_t outCap) {
    if (!out || outCap == 0) return;
    const uint64_t centis = (ms / 10ULL) % 100ULL;
    const uint64_t totalSec = ms / 1000ULL;
    const uint64_t secs = totalSec % 60ULL;
    const uint64_t mins = (totalSec / 60ULL) % 60ULL;
    const uint64_t hrs = totalSec / 3600ULL;
    if (hrs > 0) {
        std::snprintf(out, outCap, "%02llu:%02llu:%02llu.%02llu",
                      static_cast<unsigned long long>(hrs),
                      static_cast<unsigned long long>(mins),
                      static_cast<unsigned long long>(secs),
                      static_cast<unsigned long long>(centis));
    } else {
        std::snprintf(out, outCap, "%02llu:%02llu.%02llu",
                      static_cast<unsigned long long>(mins),
                      static_cast<unsigned long long>(secs),
                      static_cast<unsigned long long>(centis));
    }
}

void formatTimerMs(uint64_t ms, char* out, size_t outCap) {
    if (!out || outCap == 0) return;
    const uint64_t totalSec = (ms + 999ULL) / 1000ULL;
    const uint64_t secs = totalSec % 60ULL;
    const uint64_t mins = (totalSec / 60ULL) % 60ULL;
    const uint64_t hrs = totalSec / 3600ULL;
    std::snprintf(out, outCap, "%02llu:%02llu:%02llu",
                  static_cast<unsigned long long>(hrs),
                  static_cast<unsigned long long>(mins),
                  static_cast<unsigned long long>(secs));
}

bool evaluateAlarmTrigger(AlarmConfig& cfg,
                          AlarmRuntime& rt,
                          time_t utcEpoch,
                          bool clockValid,
                          const char* localPosixTz) {
    if (!clockValid || !localPosixTz || localPosixTz[0] == '\0') {
        return false;
    }

    if (rt.snoozeUntilEpoch > 0 && utcEpoch >= rt.snoozeUntilEpoch) {
        rt.snoozeUntilEpoch = 0;
        rt.ringing = true;
        return true;
    }

    if (!cfg.enabled) {
        return false;
    }

    const char* prevTz = std::getenv("TZ");
    char savedTz[96] = {0};
    bool hadPrev = false;
    if (prevTz) {
        copyBounded(savedTz, sizeof(savedTz), prevTz);
        hadPrev = true;
    }
    setenv("TZ", localPosixTz, 1);
    tzset();
    std::tm local{};
    localtime_r(&utcEpoch, &local);
    if (hadPrev) setenv("TZ", savedTz, 1);
    else unsetenv("TZ");
    tzset();

    const int64_t key =
        static_cast<int64_t>(local.tm_year + 1900) * 100000000LL +
        static_cast<int64_t>(local.tm_mon + 1) * 1000000LL +
        static_cast<int64_t>(local.tm_mday) * 10000LL +
        static_cast<int64_t>(local.tm_hour) * 100LL +
        static_cast<int64_t>(local.tm_min);

    if (local.tm_hour != cfg.hour || local.tm_min != cfg.minute) {
        return false;
    }
    if (!dayMatchesRepeat(local.tm_wday, cfg.repeat)) {
        return false;
    }
    if (key == rt.lastTriggeredKey) {
        return false;
    }

    rt.lastTriggeredKey = key;
    rt.ringing = true;
    if (cfg.repeat == AlarmRepeat::Once) {
        cfg.enabled = false;
    }
    return true;
}

void snoozeAlarm(const AlarmConfig& cfg, AlarmRuntime& rt, time_t utcEpoch) {
    rt.ringing = false;
    const uint32_t mins = cfg.snoozeMinutes == 0 ? 5 : cfg.snoozeMinutes;
    rt.snoozeUntilEpoch = utcEpoch + static_cast<time_t>(mins) * 60;
}

void stopAlarm(AlarmRuntime& rt) {
    rt.ringing = false;
    rt.snoozeUntilEpoch = 0;
}

const char* alarmRepeatLabel(AlarmRepeat repeat) {
    switch (repeat) {
        case AlarmRepeat::Once: return "ONCE";
        case AlarmRepeat::Daily: return "DAILY";
        case AlarmRepeat::Weekdays: return "WEEKDAYS";
        case AlarmRepeat::Weekends: return "WEEKENDS";
        default: return "ONCE";
    }
}

size_t parseOpenMeteoGeocodingJson(const char* jsonText,
                                   SavedCity* outResults,
                                   size_t maxResults) {
    if (!jsonText || !outResults || maxResults == 0) return 0;

    JsonDocument doc;
    if (deserializeJson(doc, jsonText)) {
        return 0;
    }
    JsonArray results = doc["results"].as<JsonArray>();
    if (results.isNull()) {
        return 0;
    }

    size_t count = 0;
    for (JsonObject item : results) {
        if (count >= maxResults) break;
        const char* name = item["name"] | "";
        const char* tz = item["timezone"] | "";
        if (name[0] == '\0' || tz[0] == '\0') continue;

        SavedCity& city = outResults[count++];
        city = SavedCity{};
        copyBounded(city.name, sizeof(city.name), name);
        copyBounded(city.region, sizeof(city.region), item["admin1"] | "");
        copyBounded(city.country, sizeof(city.country), item["country"] | "");
        copyBounded(city.ianaTz, sizeof(city.ianaTz), tz);
        const char* posix = lookupPosixTz(tz);
        if (posix) {
            copyBounded(city.posixTz, sizeof(city.posixTz), posix);
            city.tzKnown = true;
        } else {
            copyBounded(city.posixTz, sizeof(city.posixTz), "UTC0");
            city.tzKnown = false;
        }
    }
    return count;
}

void populateDefaultCities(SavedCity* cities, size_t& count, size_t maxCities) {
    count = 0;
    if (!cities || maxCities == 0) return;

    struct DefaultSpec {
        const char* name;
        const char* region;
        const char* country;
        const char* iana;
    };
    const DefaultSpec defaults[] = {
        {"Rockdale", "New South Wales", "Australia", "Australia/Sydney"},
        {"Seoul", "Seoul", "South Korea", "Asia/Seoul"},
        {"Tauranga", "Bay of Plenty", "New Zealand", "Pacific/Auckland"},
    };

    for (size_t i = 0; i < sizeof(defaults) / sizeof(defaults[0]) && count < maxCities; ++i) {
        SavedCity& c = cities[count++];
        c = SavedCity{};
        copyBounded(c.name, sizeof(c.name), defaults[i].name);
        copyBounded(c.region, sizeof(c.region), defaults[i].region);
        copyBounded(c.country, sizeof(c.country), defaults[i].country);
        copyBounded(c.ianaTz, sizeof(c.ianaTz), defaults[i].iana);
        const char* posix = lookupPosixTz(defaults[i].iana);
        if (posix) {
            copyBounded(c.posixTz, sizeof(c.posixTz), posix);
            c.tzKnown = true;
        }
    }
}

}  // namespace clock_app
}  // namespace cardputer_os
