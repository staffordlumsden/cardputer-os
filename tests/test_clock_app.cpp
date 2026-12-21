#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>

#include "ClockCore.h"

using namespace cardputer_os::clock_app;

int main() {
    // 1. Timezone lookup & DST handling
    assert(std::string(lookupPosixTz("Australia/Sydney")) == "AEST-10AEDT,M10.1.0,M4.1.0/3");
    assert(std::string(lookupPosixTz("Asia/Seoul")) == "KST-9");
    assert(std::string(lookupPosixTz("Pacific/Auckland")) == "NZST-12NZDT,M9.5.0,M4.1.0/3");
    assert(lookupPosixTz("Mars/Olympus") == nullptr);

    // 2026-01-15 00:00:00 UTC -> Sydney AEDT (+11h = 11:00), Seoul KST (+9h = 09:00)
    // 2026-07-15 00:00:00 UTC -> Sydney AEST (+10h = 10:00), Seoul KST (+9h = 09:00)
    const time_t janUtc = 1768435200;
    const time_t julUtc = 1784073600;
    char tBuf[24], dBuf[32], aBuf[12];

    assert(formatTimeInTz(janUtc, lookupPosixTz("Australia/Sydney"), true,
                          tBuf, sizeof(tBuf), dBuf, sizeof(dBuf), aBuf, sizeof(aBuf)));
    assert(std::string(tBuf) == "11:00:00");
    assert(std::string(aBuf) == "AEDT");

    int hComp = -1, mComp = -1, sComp = -1;
    assert(extractTimeComponentsInTz(janUtc, lookupPosixTz("Australia/Sydney"), hComp, mComp, sComp));
    assert(hComp == 11 && mComp == 0 && sComp == 0);

    assert(formatTimeInTz(julUtc, lookupPosixTz("Australia/Sydney"), true,
                          tBuf, sizeof(tBuf), dBuf, sizeof(dBuf), aBuf, sizeof(aBuf)));
    assert(std::string(tBuf) == "10:00:00");
    assert(std::string(aBuf) == "AEST");

    assert(formatTimeInTz(janUtc, lookupPosixTz("Asia/Seoul"), false,
                          tBuf, sizeof(tBuf), dBuf, sizeof(dBuf), aBuf, sizeof(aBuf)));
    assert(std::string(tBuf) == "09:00:00 AM");

    // 2. Stopwatch monotonic state
    StopwatchState sw{};
    assert(sw.elapsedMs(1000) == 0);
    sw.startOrPause(1000);
    assert(sw.elapsedMs(2550) == 1550);
    sw.recordLap(2550);
    assert(sw.lapCount == 1);
    assert(sw.lapsMs[0] == 1550);
    sw.startOrPause(3000);
    assert(!sw.running);
    assert(sw.elapsedMs(9000) == 2000);
    sw.reset();
    assert(sw.elapsedMs(9000) == 0 && sw.lapCount == 0);

    // 3. Countdown timer
    TimerState tm{};
    tm.setDuration(0, 0, 5);
    assert(tm.remainingMs == 5000);
    tm.startOrPause(1000);
    assert(!tm.tick(4000));
    assert(tm.remainingMs == 2000);
    assert(tm.tick(6500));
    assert(tm.ringing && !tm.running && tm.remainingMs == 0);
    tm.stopRinging();
    assert(!tm.ringing);
    tm.reset();
    assert(tm.remainingMs == 5000);

    // 4. Alarm trigger, deduplication, repeat & snooze
    AlarmConfig alm{};
    alm.enabled = true;
    alm.hour = 11;
    alm.minute = 0;
    alm.repeat = AlarmRepeat::Once;
    AlarmRuntime rt{};

    // Must not trigger when clock is unset
    assert(!evaluateAlarmTrigger(alm, rt, janUtc, false, "AEST-10AEDT,M10.1.0,M4.1.0/3"));
    // Triggers at 11:00 AEDT (janUtc) and disables Once alarm
    assert(evaluateAlarmTrigger(alm, rt, janUtc, true, "AEST-10AEDT,M10.1.0,M4.1.0/3"));
    assert(rt.ringing);
    assert(!alm.enabled);
    // Re-enabling in the same minute must not double-trigger
    alm.enabled = true;
    assert(!evaluateAlarmTrigger(alm, rt, janUtc + 30, true, "AEST-10AEDT,M10.1.0,M4.1.0/3"));

    // Snooze test
    snoozeAlarm(alm, rt, janUtc);
    assert(!rt.ringing);
    assert(!evaluateAlarmTrigger(alm, rt, janUtc + 120, true, "AEST-10AEDT,M10.1.0,M4.1.0/3"));
    assert(evaluateAlarmTrigger(alm, rt, janUtc + 300, true, "AEST-10AEDT,M10.1.0,M4.1.0/3"));
    assert(rt.ringing);

    // 5. Open-Meteo Geocoding JSON parsing (valid, unknown TZ, malformed, empty)
    const char* sampleJson = R"JSON({
      "results": [
        {"name": "Rockdale", "admin1": "New South Wales", "country": "Australia", "timezone": "Australia/Sydney"},
        {"name": "Mystery", "admin1": "Unknown", "country": "Nowhere", "timezone": "Etc/Unknown"}
      ]
    })JSON";
    SavedCity parsed[4]{};
    const size_t n = parseOpenMeteoGeocodingJson(sampleJson, parsed, 4);
    assert(n == 2);
    assert(std::string(parsed[0].name) == "Rockdale");
    assert(parsed[0].tzKnown);
    assert(std::string(parsed[0].posixTz) == "AEST-10AEDT,M10.1.0,M4.1.0/3");
    assert(std::string(parsed[1].name) == "Mystery");
    assert(!parsed[1].tzKnown);

    assert(parseOpenMeteoGeocodingJson("{\"results\":[]}", parsed, 4) == 0);
    assert(parseOpenMeteoGeocodingJson("{bad json", parsed, 4) == 0);

    // 6. Default cities
    SavedCity defaults[kMaxSavedCities]{};
    size_t defCount = 0;
    populateDefaultCities(defaults, defCount, kMaxSavedCities);
    assert(defCount == 3);
    assert(std::string(defaults[0].name) == "Rockdale");
    assert(std::string(defaults[1].name) == "Seoul");
    assert(std::string(defaults[2].name) == "Tauranga");

    std::printf("ClockCore tests passed!\n");
    return 0;
}
