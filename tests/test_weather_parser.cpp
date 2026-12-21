#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>

#include "WeatherParser.h"

using namespace weather_app;

namespace {

std::string readFile(const char* path) {
    std::ifstream input(path, std::ios::binary);
    assert(input.good());
    return std::string(std::istreambuf_iterator<char>(input),
                       std::istreambuf_iterator<char>());
}

}  // namespace

int main() {
    const std::string search = readFile("tests/fixtures/weather-nominatim.json");
    SearchResults results;
    assert(parseSearchJson(search.data(), search.size(), results));
    assert(results.count > 0);
    assert(std::string(results.places[0].name) == "Sydney");
    assert(std::string(results.places[0].country) == "AU");

    const std::string forecast = readFile("tests/fixtures/weather-metno.json");
    Place place;
    std::strcpy(place.name, "Sydney");
    place.latitude = -33.8688;
    place.longitude = 151.2093;
    std::strcpy(place.timezone, "Australia/Sydney");
    Forecast parsed;
    assert(parseForecastJson(forecast.data(), forecast.size(), place, parsed));
    assert(parsed.hourCount >= 24);
    assert(parsed.dayCount >= 1);
    assert(parsed.temperatureOk);
    assert(std::string(parsed.timezone) == "Australia/Sydney");

    std::printf("Weather parser tests passed!\n");
    return 0;
}
