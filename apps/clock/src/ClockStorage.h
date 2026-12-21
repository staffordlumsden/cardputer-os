#pragma once

#include <cstddef>
#include <cstdint>

#include "ClockCore.h"

namespace cardputer_os {
namespace clock_app {

struct ClockAppPrefs {
    bool use24Hour = true;
    char localPosixTz[64] = "AEST-10AEDT,M10.1.0,M4.1.0/3";
    char localTzLabel[32] = "Sydney (AEST/AEDT)";
    AlarmConfig alarm{};
    SavedCity cities[kMaxSavedCities]{};
    size_t cityCount = 0;
};

void loadClockAppPrefs(ClockAppPrefs& out);
void saveClockAppPrefs(const ClockAppPrefs& prefs);

size_t fetchOpenMeteoCities(const char* query,
                            SavedCity* outResults,
                            size_t maxResults,
                            char* statusOut,
                            size_t statusCap);

}  // namespace clock_app
}  // namespace cardputer_os
