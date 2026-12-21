#include "WeatherClient.h"

#include <Arduino.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <strings.h>

#include "WeatherParser.h"

namespace weather_app {

namespace {

QueueHandle_t gJobs = nullptr;
QueueHandle_t gResults = nullptr;


bool requestWeather(const WeatherJob& job, WeatherResult& result) {
    char url[768] = {0};
    if (job.kind == WeatherJobKind::Forecast) {
        if (!makeForecastUrl(job.place, url, sizeof(url))) {
            result.error = FetchError::Json;
            return false;
        }
    } else if (!makeSearchUrl(job.query, url, sizeof(url))) {
        result.error = FetchError::Json;
        return false;
    }

    WiFiClientSecure client;
    client.setInsecure();  // Both providers serve public, non-personal data.
    HTTPClient http;
    http.setConnectTimeout(12000);
    http.setTimeout(20000);
    http.setReuse(false);
    http.useHTTP10(true);
    http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
    if (!http.begin(client, url)) {
        result.error = FetchError::Memory;
        return false;
    }
    // Arduino-ESP32 discards response headers unless registered before GET.
    const char* responseHeaders[] = {"Content-Type", "Retry-After"};
    http.collectHeaders(responseHeaders, 2);
    http.addHeader("Accept", "application/json");
    http.addHeader("User-Agent", "ADV-Console-Weather/0.1.2");
    result.status = http.GET();
    if (result.status <= 0) {
        result.error = FetchError::Transport;
        http.end();
        return false;
    }

    const String retryAfter = http.header("Retry-After");
    if (!retryAfter.isEmpty()) {
        unsigned value = 0;
        bool valid = true;
        for (size_t i = 0; i < retryAfter.length(); ++i) {
            const char c = retryAfter[i];
            if (c < '0' || c > '9' || value > 3600) {
                valid = false;
                break;
            }
            value = value * 10 + static_cast<unsigned>(c - '0');
        }
        if (valid) result.retryAfterSeconds = std::min(value, 3600u);
    }

    const String contentType = http.header("Content-Type");
    if (result.status != 200) {
        result.error = FetchError::Http;
        http.end();
        return false;
    }
    if (!contentType.startsWith("application/json")) {
        result.error = FetchError::ContentType;
        http.end();
        return false;
    }
    const int declaredLength = http.getSize();
    if (declaredLength > static_cast<int>(kMaxResponse)) {
        result.error = FetchError::TooLarge;
        http.end();
        return false;
    }

    char* body = static_cast<char*>(std::malloc(kMaxResponse + 1));
    if (!body) {
        http.end();
        result.error = FetchError::Memory;
        return false;
    }
    WiFiClient* stream = http.getStreamPtr();
    size_t received = 0;
    const uint32_t started = millis();
    while (stream && received < kMaxResponse) {
        if (declaredLength >= 0 && received >= static_cast<size_t>(declaredLength)) break;
        const int available = stream->available();
        if (available > 0) {
            const size_t wanted = std::min<size_t>(
                static_cast<size_t>(available), kMaxResponse - received);
            const int count = stream->readBytes(body + received, wanted);
            if (count <= 0) break;
            received += static_cast<size_t>(count);
            continue;
        }
        if (!http.connected() && declaredLength < 0) break;
        if (millis() - started > 25000) break;
        vTaskDelay(1);
    }
    http.end();
    if (received == 0 || received >= kMaxResponse ||
        (declaredLength >= 0 && received != static_cast<size_t>(declaredLength))) {
        std::free(body);
        result.error = received >= kMaxResponse ? FetchError::TooLarge
                                                : FetchError::Incomplete;
        return false;
    }
    body[received] = '\0';
    const bool parsed = job.kind == WeatherJobKind::Forecast
                            ? parseForecastJson(body, received, job.place,
                                                result.forecast)
                            : parseSearchJson(body, received, result.search);
    std::free(body);
    result.error = parsed ? FetchError::None : FetchError::Json;
    return parsed;
}

void worker(void*) {
    WeatherJob job;
    WeatherResult result;
    for (;;) {
        if (xQueueReceive(gJobs, &job, portMAX_DELAY) != pdTRUE) continue;
        result = WeatherResult{};
        result.kind = job.kind;
        result.placeId = job.place.id;
        result.generation = job.generation;
        result.ok = requestWeather(job, result);
        Serial.printf("[weather] fetch kind=%u ok=%u status=%d error=%u (%s) result_count=%u\n",
                      static_cast<unsigned>(job.kind), result.ok ? 1U : 0U,
                      result.status, static_cast<unsigned>(result.error),
                      fetchErrorText(result.error),
                      result.kind == WeatherJobKind::Search ? result.search.count : 0U);
        xQueueSend(gResults, &result, portMAX_DELAY);
    }
}

}  // namespace

bool fetchInit() {
    gJobs = xQueueCreate(1, sizeof(WeatherJob));
    gResults = xQueueCreate(1, sizeof(WeatherResult));
    return gJobs && gResults &&
           xTaskCreate(worker, "weather_https", 16384, nullptr, 3, nullptr) == pdPASS;
}

bool fetchStart(const WeatherJob& job) {
    return gJobs && xQueueSend(gJobs, &job, 0) == pdTRUE;
}

bool fetchResult(WeatherResult& result) {
    return gResults && xQueueReceive(gResults, &result, 0) == pdTRUE;
}

const char* fetchErrorText(FetchError error) {
    switch (error) {
        case FetchError::None: return "Updated";
        case FetchError::Memory: return "Low memory";
        case FetchError::Http: return "Weather server unavailable";
        case FetchError::ContentType: return "Unexpected response type";
        case FetchError::Json: return "Invalid weather data";
        case FetchError::TooLarge: return "Response too large";
        case FetchError::Incomplete: return "Download incomplete";
        default: return "Connection failed";
    }
}

}  // namespace weather_app
