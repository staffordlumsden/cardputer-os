#pragma once

#include <cstddef>

#include "WeatherModel.h"

namespace weather_app {

bool parseForecastJson(const char* body,
                       size_t size,
                       const Place& place,
                       Forecast& out);
bool parseSearchJson(const char* body, size_t size, SearchResults& out);

}  // namespace weather_app
