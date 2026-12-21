// Exercise the actual WeatherClient request path using an Arduino HTTP double
// that follows HTTPClient's opt-in response-header collection semantics.
#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>

#include "../apps/weather/src/WeatherClient.cpp"

FakeSerial Serial;
FakeWeatherResponse fakeWeatherResponse;

using namespace weather_app;

static std::string readFile(const char* path) {
    std::ifstream input(path, std::ios::binary);
    assert(input.good());
    return std::string(std::istreambuf_iterator<char>(input),
                       std::istreambuf_iterator<char>());
}

int main(int argc, char** argv) {
    const std::string forecast = readFile(argc > 1 ? argv[1] : "tests/fixtures/weather-metno.json");
    const std::string search = readFile(argc > 2 ? argv[2] : "tests/fixtures/weather-nominatim.json");
    WeatherJob job;
    job.place.latitude = -33.9531;
    job.place.longitude = 151.1473;
    std::strcpy(job.place.timezone, "Australia/Sydney");

    fakeWeatherResponse = FakeWeatherResponse{};
    fakeWeatherResponse.body = forecast;
    WeatherResult result;
    assert(requestWeather(job, result));
    assert(result.error == FetchError::None);
    assert(result.forecast.temperatureOk && result.forecast.hourCount >= 24);

    fakeWeatherResponse = FakeWeatherResponse{};
    fakeWeatherResponse.body = search;
    fakeWeatherResponse.declaredLength = -1;
    job.kind = WeatherJobKind::Search;
    std::strcpy(job.query, "Sydney");
    result = WeatherResult{};
    assert(requestWeather(job, result));
    assert(result.search.count > 0 && std::strcmp(result.search.places[0].name, "Sydney") == 0);

    fakeWeatherResponse = FakeWeatherResponse{};
    fakeWeatherResponse.status = 429;
    fakeWeatherResponse.retryAfter = "120";
    result = WeatherResult{};
    assert(!requestWeather(job, result));
    assert(result.error == FetchError::Http && result.retryAfterSeconds == 120);

    fakeWeatherResponse = FakeWeatherResponse{};
    fakeWeatherResponse.body = "<html>oops</html>";
    fakeWeatherResponse.contentType = "text/html";
    result = WeatherResult{};
    assert(!requestWeather(job, result));
    assert(result.error == FetchError::ContentType);

    fakeWeatherResponse = FakeWeatherResponse{};
    fakeWeatherResponse.body = "not json";
    result = WeatherResult{};
    assert(!requestWeather(job, result));
    assert(result.error == FetchError::Json);

    fakeWeatherResponse = FakeWeatherResponse{};
    fakeWeatherResponse.body = search;
    fakeWeatherResponse.declaredLength = static_cast<int>(search.size()) + 1;
    result = WeatherResult{};
    assert(!requestWeather(job, result));
    assert(result.error == FetchError::Incomplete);

    fakeWeatherResponse = FakeWeatherResponse{};
    fakeWeatherResponse.declaredLength = static_cast<int>(kMaxResponse) + 1;
    result = WeatherResult{};
    assert(!requestWeather(job, result));
    assert(result.error == FetchError::TooLarge);
    std::puts("Weather HTTP request tests passed");
}
