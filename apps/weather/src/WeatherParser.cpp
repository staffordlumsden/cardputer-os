#include "WeatherParser.h"

#include <ArduinoJson.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>

namespace weather_app {

namespace {

constexpr int64_t kKnownNewMoon = 947182440LL;
constexpr double kSynodicMonthSeconds = 2551442.8;
constexpr double kPi = 3.14159265358979323846;

int64_t daysFromCivil(int year, unsigned month, unsigned day) {
    year -= month <= 2;
    const int era = (year >= 0 ? year : year - 399) / 400;
    const unsigned yearOfEra = static_cast<unsigned>(year - era * 400);
    const unsigned adjustedMonth = month > 2 ? month - 3 : month + 9;
    const unsigned dayOfYear = (153 * adjustedMonth + 2) / 5 + day - 1;
    const unsigned dayOfEra =
        yearOfEra * 365 + yearOfEra / 4 - yearOfEra / 100 + dayOfYear;
    return static_cast<int64_t>(era) * 146097 + static_cast<int64_t>(dayOfEra) - 719468;
}

bool copyText(JsonVariantConst value, char* out, size_t capacity, bool required = true) {
    if (!out || capacity == 0) return false;
    out[0] = '\0';
    if (value.isNull() || !value.is<const char*>()) return !required;
    const char* source = value.as<const char*>();
    size_t offset = 0;
    while (source && *source && offset + 1 < capacity) {
        unsigned char c = static_cast<unsigned char>(*source++);
        if (c < 32 || c == 127) return false;
        if (c >= 128) {
            c = '?';
            while (static_cast<unsigned char>(*source) >= 0x80 &&
                   static_cast<unsigned char>(*source) <= 0xBF) {
                ++source;
            }
        }
        out[offset++] = static_cast<char>(c);
    }
    while (offset && out[offset - 1] == ' ') --offset;
    out[offset] = '\0';
    return !required || offset > 0;
}

bool optionalNumber(JsonVariantConst value,
                    float minimum,
                    float maximum,
                    float& out,
                    bool& valid) {
    valid = false;
    if (value.isNull()) return true;
    if (!value.is<double>() && !value.is<float>() && !value.is<int>()) return false;
    const float result = value.as<float>();
    if (result < minimum || result > maximum) return false;
    out = result;
    valid = true;
    return true;
}

bool numberOrString(JsonVariantConst value, double& out) {
    if (value.isNull()) return false;
    if (value.is<double>() || value.is<float>() || value.is<int>()) {
        out = value.as<double>();
        return true;
    }
    if (!value.is<const char*>()) return false;
    char* end = nullptr;
    const double parsed = std::strtod(value.as<const char*>(), &end);
    if (!end || *end != '\0') return false;
    out = parsed;
    return true;
}

bool parseIsoUtc(const char* text, int64_t& epoch) {
    if (!text) return false;
    int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0;
    if (std::sscanf(text, "%d-%d-%dT%d:%d:%dZ",
                    &year, &month, &day, &hour, &minute, &second) != 6) {
        return false;
    }
    if (month < 1 || month > 12 || day < 1 || day > 31 ||
        hour < 0 || hour > 23 || minute < 0 || minute > 59 ||
        second < 0 || second > 60) {
        return false;
    }
    epoch = daysFromCivil(year, static_cast<unsigned>(month), static_cast<unsigned>(day)) *
                86400LL +
            hour * 3600LL + minute * 60LL + second;
    return epoch >= 1704067200 && epoch <= 4102444799LL;
}

int mapMetSymbol(const char* symbol) {
    if (!symbol) return -1;
    if (std::strstr(symbol, "heavyrainandthunder")) return 99;
    if (std::strstr(symbol, "rainandthunder")) return 95;
    if (std::strstr(symbol, "heavyrainshowers")) return 82;
    if (std::strstr(symbol, "rainshowers")) return 81;
    if (std::strstr(symbol, "lightrainshowers")) return 80;
    if (std::strstr(symbol, "heavyrain")) return 65;
    if (std::strstr(symbol, "lightrain")) return 61;
    if (std::strstr(symbol, "rain")) return 63;
    if (std::strstr(symbol, "heavysnow")) return 75;
    if (std::strstr(symbol, "lightsnow")) return 71;
    if (std::strstr(symbol, "snowshowers")) return 85;
    if (std::strstr(symbol, "snow")) return 73;
    if (std::strstr(symbol, "sleet")) return 66;
    if (std::strstr(symbol, "fog")) return 45;
    if (std::strstr(symbol, "partlycloudy")) return 2;
    if (std::strstr(symbol, "cloudy")) return 3;
    if (std::strstr(symbol, "fair")) return 1;
    if (std::strstr(symbol, "clearsky")) return 0;
    return -1;
}

int64_t localMidnightEpoch(int64_t epoch, int offsetSeconds) {
    const int64_t local = epoch + offsetSeconds;
    const int64_t day = local >= 0 ? local / 86400 : (local - 86399) / 86400;
    return day * 86400 - offsetSeconds;
}

void calculateSunTimes(const Place& place,
                       int offsetSeconds,
                       int64_t dayEpoch,
                       int64_t& sunrise,
                       int64_t& sunset) {
    sunrise = 0;
    sunset = 0;
    const time_t localNoon = static_cast<time_t>(dayEpoch + offsetSeconds + 12 * 3600);
    std::tm date{};
    gmtime_r(&localNoon, &date);
    const int dayOfYear = date.tm_yday + 1;
    const double latitude = place.latitude * kPi / 180.0;
    const double declination =
        -23.44 * std::cos(2.0 * kPi * (dayOfYear + 10) / 365.0) * kPi / 180.0;
    const double cosine = -std::tan(latitude) * std::tan(declination);
    if (cosine < -1.0 || cosine > 1.0) return;
    const double hourAngle = std::acos(cosine) * 180.0 / kPi;
    const double solarNoon = 12.0 - place.longitude / 15.0 + offsetSeconds / 3600.0;
    const double riseHour = solarNoon - hourAngle / 15.0;
    const double setHour = solarNoon + hourAngle / 15.0;
    sunrise = dayEpoch + static_cast<int64_t>(riseHour * 3600.0);
    sunset = dayEpoch + static_cast<int64_t>(setHour * 3600.0);
}

float moonPhaseForEpoch(int64_t epoch) {
    double phase = std::fmod(static_cast<double>(epoch - kKnownNewMoon) /
                                 kSynodicMonthSeconds,
                             1.0);
    if (phase < 0) phase += 1.0;
    return static_cast<float>(phase);
}

}  // namespace

bool parseSearchJson(const char* body, size_t size, SearchResults& out) {
    JsonDocument document;
    if (deserializeJson(document, body, size) != DeserializationError::Ok) return false;
    JsonArrayConst array = document.as<JsonArrayConst>();
    if (array.isNull()) return false;

    SearchResults parsed;
    for (JsonVariantConst item : array) {
        JsonObjectConst object = item.as<JsonObjectConst>();
        if (object.isNull()) continue;
        Place place;
        const int64_t osmId = object["osm_id"] | static_cast<int64_t>(0);
        if (osmId <= 0) continue;
        char osmType[16] = {0};
        copyText(object["osm_type"], osmType, sizeof(osmType), false);
        place.id = osmId + (std::strcmp(osmType, "relation") == 0 ? 2000000000LL :
                           std::strcmp(osmType, "way") == 0 ? 1000000000LL : 0LL);
        double latitude = 0;
        double longitude = 0;
        if (!numberOrString(object["lat"], latitude) ||
            !numberOrString(object["lon"], longitude) ||
            latitude < -90 || latitude > 90 || longitude < -180 || longitude > 180) {
            continue;
        }
        place.latitude = latitude;
        place.longitude = longitude;
        JsonObjectConst address = object["address"].as<JsonObjectConst>();
        if (!copyText(object["name"], place.name, sizeof(place.name), false)) {
            if (!copyText(address["city"], place.name, sizeof(place.name), false) &&
                !copyText(address["town"], place.name, sizeof(place.name), false) &&
                !copyText(address["village"], place.name, sizeof(place.name), false) &&
                !copyText(address["municipality"], place.name, sizeof(place.name), false)) {
                continue;
            }
        }
        if (!copyText(address["state"], place.admin, sizeof(place.admin), false)) {
            copyText(address["county"], place.admin, sizeof(place.admin), false);
        }
        if (!copyText(address["country_code"], place.country, sizeof(place.country), false)) {
            std::strcpy(place.country, "--");
        } else {
            for (char* p = place.country; *p; ++p) {
                if (*p >= 'a' && *p <= 'z') *p = static_cast<char>(*p - 'a' + 'A');
            }
        }
        std::strcpy(place.timezone, "UTC");
        bool duplicate = false;
        for (unsigned i = 0; i < parsed.count; ++i) {
            duplicate = duplicate || parsed.places[i].id == place.id;
        }
        if (!duplicate && parsed.count < kMaxSearchResults) parsed.places[parsed.count++] = place;
    }
    if (array.size() > 0 && parsed.count == 0) return false;
    out = parsed;
    return true;
}

bool parseForecastJson(const char* body,
                       size_t size,
                       const Place& place,
                       Forecast& out) {
    JsonDocument document;
    JsonDocument filter;
    filter["properties"]["timeseries"][0]["time"] = true;
    filter["properties"]["timeseries"][0]["data"]["instant"]["details"]["air_temperature"] = true;
    filter["properties"]["timeseries"][0]["data"]["instant"]["details"]["wind_speed"] = true;
    filter["properties"]["timeseries"][0]["data"]["instant"]["details"]["wind_from_direction"] = true;
    filter["properties"]["timeseries"][0]["data"]["next_1_hours"]["summary"]["symbol_code"] = true;
    filter["properties"]["timeseries"][0]["data"]["next_1_hours"]["details"]["precipitation_amount"] = true;
    filter["properties"]["timeseries"][0]["data"]["next_6_hours"]["summary"]["symbol_code"] = true;
    if (deserializeJson(document, body, size,
                        DeserializationOption::Filter(filter)) != DeserializationError::Ok) {
        return false;
    }
    JsonObjectConst properties = document["properties"].as<JsonObjectConst>();
    JsonArrayConst series = properties["timeseries"].as<JsonArrayConst>();
    if (properties.isNull() || series.isNull() || series.size() < 24) return false;

    Forecast parsed;
    std::snprintf(parsed.timezone, sizeof(parsed.timezone), "%s", place.timezone);

    size_t count = 0;
    for (JsonVariantConst item : series) {
        if (count >= kMaxHours) break;
        JsonObjectConst entry = item.as<JsonObjectConst>();
        int64_t epoch = 0;
        if (!parseIsoUtc(entry["time"] | "", epoch)) return false;
        if (count == 0) parsed.offsetSeconds = utcOffsetForPlace(place, epoch);
        JsonObjectConst data = entry["data"].as<JsonObjectConst>();
        JsonObjectConst instant = data["instant"]["details"].as<JsonObjectConst>();
        Hour& hour = parsed.hours[count];
        hour.time = epoch;
        if (!optionalNumber(instant["air_temperature"], -100, 70,
                            hour.temperature, hour.tempOk)) {
            return false;
        }
        float windSpeed = 0;
        float windDirection = 0;
        bool speedOk = false;
        bool directionOk = false;
        if (!optionalNumber(instant["wind_speed"], 0, 150, windSpeed, speedOk) ||
            !optionalNumber(instant["wind_from_direction"], 0, 360,
                            windDirection, directionOk)) {
            return false;
        }
        const char* symbol = data["next_1_hours"]["summary"]["symbol_code"] | "";
        if (!symbol[0]) symbol = data["next_6_hours"]["summary"]["symbol_code"] | "";
        hour.code = mapMetSymbol(symbol);
        hour.day = std::strstr(symbol, "_night") == nullptr;
        float precipitation = 0;
        if (!optionalNumber(data["next_1_hours"]["details"]["precipitation_amount"],
                            0, 1000, precipitation, hour.rainOk)) {
            return false;
        }
        hour.rain = precipitation;
        if (count == 0) {
            parsed.currentTime = epoch;
            parsed.temperature = hour.temperature;
            parsed.temperatureOk = hour.tempOk;
            parsed.code = hour.code;
            parsed.day = hour.day;
            parsed.windSpeed = speedOk ? windSpeed * 3.6f : 0;
            parsed.windDirection = windDirection;
            parsed.windOk = speedOk && (directionOk || windSpeed == 0);
        }
        ++count;
    }
    parsed.hourCount = static_cast<unsigned>(count);
    if (parsed.hourCount < 24) return false;

    for (unsigned i = 0; i < parsed.hourCount; ++i) {
        const Hour& hour = parsed.hours[i];
        const int64_t midnight = localMidnightEpoch(hour.time, parsed.offsetSeconds);
        unsigned dayIndex = parsed.dayCount;
        for (unsigned j = 0; j < parsed.dayCount; ++j) {
            if (parsed.days[j].time == midnight) {
                dayIndex = j;
                break;
            }
        }
        if (dayIndex == parsed.dayCount) {
            if (parsed.dayCount >= kMaxDays) continue;
            Day& day = parsed.days[parsed.dayCount++];
            day.time = midnight;
        }
        Day& day = parsed.days[dayIndex];
        if (hour.tempOk) {
            if (!day.highOk || hour.temperature > day.high) {
                day.high = hour.temperature;
                day.highOk = true;
            }
            if (!day.lowOk || hour.temperature < day.low) {
                day.low = hour.temperature;
                day.lowOk = true;
            }
        }
    }
    for (unsigned i = 0; i < parsed.dayCount; ++i) {
        Day& day = parsed.days[i];
        calculateSunTimes(place, parsed.offsetSeconds, day.time,
                          day.sunrise, day.sunset);
        day.moonPhase = moonPhaseForEpoch(day.time + 12 * 3600);
        day.moonOk = true;
    }
    if (parsed.dayCount == 0) return false;
    out = parsed;
    return true;
}

}  // namespace weather_app
