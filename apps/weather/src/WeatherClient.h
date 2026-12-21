#pragma once

#include <cstdint>

#include "WeatherModel.h"

namespace weather_app {

enum class WeatherJobKind : uint8_t { Forecast, Search };

enum class FetchError : uint8_t {
    None = 0,
    Memory,
    Transport,
    Http,
    ContentType,
    TooLarge,
    Incomplete,
    Json,
};

struct WeatherJob {
    WeatherJobKind kind = WeatherJobKind::Forecast;
    Place place{};
    char query[41] = {0};
    uint32_t generation = 0;
};

struct WeatherResult {
    WeatherJobKind kind = WeatherJobKind::Forecast;
    int64_t placeId = 0;
    uint32_t generation = 0;
    bool ok = false;
    FetchError error = FetchError::None;
    int status = 0;
    unsigned retryAfterSeconds = 0;
    Forecast forecast{};
    SearchResults search{};
};

bool fetchInit();
bool fetchStart(const WeatherJob& job);
bool fetchResult(WeatherResult& result);
const char* fetchErrorText(FetchError error);

}  // namespace weather_app
