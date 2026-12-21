#pragma once

#include <cstddef>
#include <cstdint>

namespace weather_app {

constexpr unsigned kMaxPlaces = 6;
constexpr unsigned kMaxHours = 32;
constexpr unsigned kMaxDays = 4;
constexpr unsigned kMaxSearchResults = 8;
constexpr size_t kMaxResponse = 49152;
constexpr size_t kMaxSettings = 4096;

struct Place {
    int64_t id = 0;
    double latitude = 0;
    double longitude = 0;
    char name[41] = {0};
    char admin[33] = {0};
    char country[3] = {0};
    char timezone[49] = {0};
};

struct Settings {
    bool fahrenheit = false;
    unsigned count = 0;
    unsigned selected = 0;
    Place places[kMaxPlaces]{};
};

struct Hour {
    int64_t time = 0;
    float temperature = 0;
    float rain = 0;
    int code = -1;
    bool tempOk = false;
    bool rainOk = false;
    bool day = true;
};

struct Day {
    int64_t time = 0;
    int64_t sunrise = 0;
    int64_t sunset = 0;
    float high = 0;
    float low = 0;
    float moonPhase = 0;
    bool highOk = false;
    bool lowOk = false;
    bool moonOk = false;
};

struct Forecast {
    int64_t currentTime = 0;
    int offsetSeconds = 0;
    int code = -1;
    float temperature = 0;
    float windSpeed = 0;
    float windDirection = 0;
    bool temperatureOk = false;
    bool windOk = false;
    bool day = true;
    unsigned hourCount = 0;
    unsigned dayCount = 0;
    Hour hours[kMaxHours]{};
    Day days[kMaxDays]{};
    char timezone[49] = {0};
};

struct SearchResults {
    unsigned count = 0;
    Place places[kMaxSearchResults]{};
};

bool addDefaultPlaces(Settings& settings);
int utcOffsetForPlace(const Place& place, int64_t epoch);
const char* condition(int code);
float temperature(float celsius, bool fahrenheit);
void hourLabel(int64_t epoch, int offsetSeconds, char* out, size_t capacity, bool minutes = false);
unsigned nextHour(const Forecast& forecast, int64_t epoch);
int todayIndex(const Forecast& forecast, int64_t epoch);
bool makeForecastUrl(const Place& place, char* out, size_t capacity);
bool makeSearchUrl(const char* query, char* out, size_t capacity);
const char* moonName(float phase);
const char* windName(float degrees);
float sunProgress(const Day& day, int64_t epoch);

}  // namespace weather_app
