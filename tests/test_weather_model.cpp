#include <cassert>
#include <cmath>
#include <cstring>
#include <string>

#include "WeatherModel.h"

using namespace weather_app;

int main() {
    assert(std::string(condition(0)) == "Clear sky");
    assert(std::string(condition(95)) == "Thunderstorm");
    assert(std::string(condition(-1)) == "Not available");

    assert(std::fabs(temperature(0.0f, false)) < 0.01f);
    assert(std::fabs(temperature(100.0f, true) - 212.0f) < 0.01f);
    assert(std::string(windName(0)) == "N");
    assert(std::string(windName(180)) == "S");
    assert(std::string(moonName(0.0f)) == "New moon");
    assert(std::string(moonName(0.5f)) == "Full moon");

    char label[16] = {0};
    hourLabel(1705316400, 3600, label, sizeof(label));
    assert(std::string(label) == "Noon");
    hourLabel(1705276800, 0, label, sizeof(label));
    assert(std::string(label) == "12am");
    hourLabel(1705320000, 0, label, sizeof(label), true);
    assert(std::string(label) == "12:00pm");

    Place place{};
    place.latitude = -33.8688;
    place.longitude = 151.2093;
    char url[768] = {0};
    assert(makeForecastUrl(place, url, sizeof(url)));
    assert(std::strstr(url, "api.met.no/weatherapi/locationforecast/2.0/compact"));
    assert(std::strstr(url, "lat=-33.86880"));
    assert(std::strstr(url, "lon=151.20930"));

    assert(makeSearchUrl("Sydney, AU", url, sizeof(url)));
    assert(std::strstr(url, "nominatim.openstreetmap.org/search"));
    assert(std::strstr(url, "q=Sydney%2C%20AU"));
    assert(!makeSearchUrl("A", url, sizeof(url)));

    Day day{};
    day.sunrise = 1000;
    day.sunset = 2000;
    assert(sunProgress(day, 1500) > 0.49f && sunProgress(day, 1500) < 0.51f);
    assert(sunProgress(day, 900) < 0);

    Settings settings;
    assert(!addDefaultPlaces(settings));
    assert(settings.count == 0);

    return 0;
}
