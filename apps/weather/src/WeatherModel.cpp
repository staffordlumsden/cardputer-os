#include "WeatherModel.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>

namespace weather_app {

namespace {

constexpr int64_t kFirstEpoch = 1704067200;
constexpr int64_t kLastEpoch = 4102444799;

Place defaultPlace(int64_t id,
                   double latitude,
                   double longitude,
                   const char* name,
                   const char* admin,
                   const char* country,
                   const char* timezone) {
    Place place;
    place.id = id;
    place.latitude = latitude;
    place.longitude = longitude;
    std::snprintf(place.name, sizeof(place.name), "%s", name);
    std::snprintf(place.admin, sizeof(place.admin), "%s", admin);
    std::snprintf(place.country, sizeof(place.country), "%s", country);
    std::snprintf(place.timezone, sizeof(place.timezone), "%s", timezone);
    return place;
}

}  // namespace

bool addDefaultPlaces(Settings& settings) {
    // Public builds ship with no preloaded personal locations.
    // Users search and save their own locations via OpenStreetMap Nominatim.
    if (settings.count && settings.selected >= settings.count) {
        settings.selected = 0;
        return true;
    }
    return false;
}

int utcOffsetForPlace(const Place& place, int64_t epoch) {
    const time_t value = static_cast<time_t>(epoch);
    std::tm utc{};
    gmtime_r(&value, &utc);
    if (std::strstr(place.timezone, "Seoul") != nullptr) return 9 * 3600;
    if (std::strstr(place.timezone, "Auckland") != nullptr) {
        const bool daylight = utc.tm_mon >= 9 || utc.tm_mon <= 2;
        return (daylight ? 13 : 12) * 3600;
    }
    if (std::strstr(place.timezone, "Sydney") != nullptr) {
        const bool daylight = utc.tm_mon >= 9 || utc.tm_mon <= 2;
        return (daylight ? 11 : 10) * 3600;
    }
    return 0;
}

const char* condition(int code) {
    switch (code) {
        case 0: return "Clear sky";
        case 1: return "Mainly clear";
        case 2: return "Partly cloudy";
        case 3: return "Overcast";
        case 45: return "Fog";
        case 48: return "Freezing fog";
        case 51: return "Light drizzle";
        case 53: return "Drizzle";
        case 55: return "Heavy drizzle";
        case 56:
        case 57: return "Freezing drizzle";
        case 61: return "Light rain";
        case 63: return "Rain";
        case 65: return "Heavy rain";
        case 66:
        case 67: return "Freezing rain";
        case 71: return "Light snow";
        case 73: return "Snow";
        case 75: return "Heavy snow";
        case 77: return "Snow grains";
        case 80: return "Light showers";
        case 81: return "Rain showers";
        case 82: return "Heavy showers";
        case 85: return "Snow showers";
        case 86: return "Heavy snow showers";
        case 95:
        case 97: return "Thunderstorm";
        case 96:
        case 99: return "Storm with hail";
        default: return "Not available";
    }
}

float temperature(float celsius, bool fahrenheit) {
    return fahrenheit ? celsius * 1.8f + 32.0f : celsius;
}

void hourLabel(int64_t epoch,
               int offsetSeconds,
               char* out,
               size_t capacity,
               bool minutes) {
    if (!out || capacity == 0) return;
    if (epoch < kFirstEpoch || epoch > kLastEpoch) {
        std::snprintf(out, capacity, "--");
        return;
    }
    const time_t local = static_cast<time_t>(epoch + offsetSeconds);
    std::tm value{};
    gmtime_r(&local, &value);
    const int hour12 = value.tm_hour % 12 ? value.tm_hour % 12 : 12;
    if (minutes) {
        std::snprintf(out, capacity, "%d:%02d%s", hour12, value.tm_min,
                      value.tm_hour < 12 ? "am" : "pm");
    } else if (value.tm_hour == 12) {
        std::snprintf(out, capacity, "Noon");
    } else {
        std::snprintf(out, capacity, "%d%s", hour12, value.tm_hour < 12 ? "am" : "pm");
    }
}

unsigned nextHour(const Forecast& forecast, int64_t epoch) {
    unsigned index = 0;
    while (index < forecast.hourCount && forecast.hours[index].time <= epoch) ++index;
    return index;
}

int todayIndex(const Forecast& forecast, int64_t epoch) {
    const time_t localNow = static_cast<time_t>(epoch + forecast.offsetSeconds);
    std::tm now{};
    gmtime_r(&localNow, &now);
    for (unsigned i = 0; i < forecast.dayCount; ++i) {
        const time_t localDay = static_cast<time_t>(forecast.days[i].time + forecast.offsetSeconds);
        std::tm day{};
        gmtime_r(&localDay, &day);
        if (day.tm_year == now.tm_year && day.tm_yday == now.tm_yday) return static_cast<int>(i);
    }
    return -1;
}

bool makeForecastUrl(const Place& place, char* out, size_t capacity) {
    if (!out || capacity == 0) return false;
    const int written = std::snprintf(
        out, capacity,
        "https://api.met.no/weatherapi/locationforecast/2.0/compact?lat=%.5f&lon=%.5f",
        place.latitude, place.longitude);
    return written > 0 && static_cast<size_t>(written) < capacity;
}

bool makeSearchUrl(const char* query, char* out, size_t capacity) {
    if (!query || !out || capacity == 0) return false;
    const size_t length = std::strlen(query);
    if (length < 2 || length > 40) return false;
    char encoded[121] = {0};
    size_t offset = 0;
    static constexpr char kHex[] = "0123456789ABCDEF";
    for (size_t i = 0; i < length; ++i) {
        const unsigned char c = static_cast<unsigned char>(query[i]);
        if (c < 32 || c > 126) return false;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '.') {
            encoded[offset++] = static_cast<char>(c);
        } else {
            if (offset + 3 >= sizeof(encoded)) return false;
            encoded[offset++] = '%';
            encoded[offset++] = kHex[c >> 4];
            encoded[offset++] = kHex[c & 0x0F];
        }
    }
    encoded[offset] = '\0';
    const int written = std::snprintf(
        out, capacity,
        "https://nominatim.openstreetmap.org/search?format=jsonv2&addressdetails=1&limit=8&q=%s",
        encoded);
    return written > 0 && static_cast<size_t>(written) < capacity;
}

const char* moonName(float phase) {
    const unsigned index = static_cast<unsigned>(
        std::floor((phase - std::floor(phase)) * 8.0f + 0.5f)) % 8;
    static const char* const names[] = {
        "New moon", "Waxing crescent", "First quarter", "Waxing gibbous",
        "Full moon", "Waning gibbous", "Last quarter", "Waning crescent",
    };
    return names[index];
}

const char* windName(float degrees) {
    static const char* const names[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    return names[static_cast<unsigned>(std::floor((degrees + 22.5f) / 45.0f)) % 8];
}

float sunProgress(const Day& day, int64_t epoch) {
    if (!day.sunrise || day.sunset <= day.sunrise ||
        epoch < day.sunrise || epoch > day.sunset) {
        return -1;
    }
    return static_cast<float>(epoch - day.sunrise) /
           static_cast<float>(day.sunset - day.sunrise);
}

}  // namespace weather_app
