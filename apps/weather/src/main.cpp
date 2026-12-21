#include <Arduino.h>
#include <ArduinoJson.h>
#include <M5Cardputer.h>
#include <Preferences.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>

#include "AppLifecycle.h"
#include "ClockManager.h"
#include "ConfigStore.h"
#include "DisplayManager.h"
#include "DisplayProfile.h"
#include "KeyboardManager.h"
#include "NetworkManager.h"
#include "RemoteCastServer.h"
#include "StorageManager.h"
#include "WeatherClient.h"
#include "WeatherModel.h"

using namespace cardputer_os;
using namespace weather_app;

namespace {

namespace int_colour {
constexpr uint16_t Peak = 0xFE6C;
constexpr uint16_t Main = 0xFD80;
constexpr uint16_t Mid = 0xC3C3;
constexpr uint16_t Grid = 0x3900;
constexpr uint16_t Off = 0x0820;
}  // namespace int_colour

namespace ext_colour {
constexpr uint16_t Peak = 0xFB00;
constexpr uint16_t Main = 0xF900;
constexpr uint16_t Mid = 0xBA40;
constexpr uint16_t Dim = 0x7100;
constexpr uint16_t Grid = 0x3000;
constexpr uint16_t Off = 0x0800;
constexpr uint16_t Black = 0x0000;
}  // namespace ext_colour

enum class Page : uint8_t { Now = 0, Hourly, Details, Settings, Search, Results };

ConfigStore gConfig;
StorageManager gStorage;
DisplayManager gDisplay;
KeyboardManager gKeyboard;
NetworkManager gNetwork;
RemoteCastServer gRemoteCast;
ClockManager gClock;
DisplayProfile gProfile;

Settings gSettings;
Forecast gForecast;
SearchResults gSearchResults;
WeatherResult gWeatherResult;
Page gPage = Page::Now;
int gSettingsCursor = 0;
int gResultCursor = 0;
int64_t gForecastPlaceId = 0;
uint32_t gSearchGeneration = 0;
uint32_t gFetchDueMs = 0;
uint8_t gFetchFailures = 0;
bool gBusy = false;
bool gHasForecast = false;
bool gInternalNeedsRedraw = true;
bool gExternalNeedsRedraw = true;
uint32_t gLastNetworkRevision = 0;
uint32_t gLastClockRevision = 0;
uint32_t gLastClockRefreshMs = 0;
char gTimeText[8] = "--:--";
char gStatus[64] = {0};
uint32_t gStatusUntilMs = 0;
char gSearchQuery[41] = {0};
size_t gSearchLength = 0;

void copyText(char* destination, size_t capacity, const char* source) {
    if (!destination || capacity == 0) return;
    if (!source) {
        destination[0] = '\0';
        return;
    }
    std::strncpy(destination, source, capacity - 1);
    destination[capacity - 1] = '\0';
}

bool hasPlace() { return gSettings.count > 0 && gSettings.selected < gSettings.count; }
const Place* selectedPlace() {
    return hasPlace() ? &gSettings.places[gSettings.selected] : nullptr;
}

int64_t weatherNowEpoch() {
    return gHasForecast && gForecast.currentTime > 0
               ? gForecast.currentTime
               : static_cast<int64_t>(std::time(nullptr));
}

void markRedraw() {
    gInternalNeedsRedraw = true;
    gExternalNeedsRedraw = true;
}

void setStatus(const char* text, uint32_t durationMs = 5000) {
    copyText(gStatus, sizeof(gStatus), text);
    gStatusUntilMs = millis() + durationMs;
    markRedraw();
}

void drawCentered(LovyanGFX& d,
                  const char* text,
                  int left,
                  int right,
                  int y,
                  uint16_t colour,
                  uint8_t size = 1) {
    char shortened[64] = {0};
    copyText(shortened, sizeof(shortened), text ? text : "");
    const int advance = 6 * size;
    size_t length = std::strlen(shortened);
    while (length && left + static_cast<int>(length) * advance > right) {
        shortened[--length] = '\0';
    }
    d.setTextSize(size);
    d.setTextColor(colour, ext_colour::Off);
    d.setCursor(left + (right - left - static_cast<int>(length) * advance) / 2, y);
    d.print(shortened);
}

void drawLine(LovyanGFX& d, int x1, int y1, int x2, int y2, uint16_t colour) {
    d.drawLine(x1, y1, x2, y2, colour);
}

void drawSun(LovyanGFX& d, int x, int y, int radius, uint16_t colour, bool rays) {
    d.drawCircle(x, y, radius, colour);
    d.drawCircle(x, y, std::max(1, radius - 2), colour);
    if (!rays) return;
    for (int i = 0; i < 8; ++i) {
        const float angle = i * 0.78539816f;
        const int innerX = x + static_cast<int>(std::sin(angle) * (radius + 4));
        const int innerY = y - static_cast<int>(std::cos(angle) * (radius + 4));
        const int outerX = x + static_cast<int>(std::sin(angle) * (radius + 9));
        const int outerY = y - static_cast<int>(std::cos(angle) * (radius + 9));
        drawLine(d, innerX, innerY, outerX, outerY, colour);
    }
}

void drawMoon(LovyanGFX& d,
              int x,
              int y,
              int radius,
              float phase,
              uint16_t colour,
              uint16_t background) {
    constexpr float kPi = 3.14159265359f;
    const float angle = phase * 2.0f * kPi;
    for (int py = -radius; py <= radius; ++py) {
        for (int px = -radius; px <= radius; ++px) {
            const float nx = static_cast<float>(px) / radius;
            const float ny = static_cast<float>(py) / radius;
            const float radius2 = nx * nx + ny * ny;
            if (radius2 > 1.0f) continue;
            const float terminator = std::sqrt(std::max(0.0f, 1.0f - radius2));
            const bool lit = nx * std::sin(angle) - terminator * std::cos(angle) > 0;
            d.drawPixel(x + px, y + py, lit ? colour : background);
        }
    }
    d.drawCircle(x, y, radius, ext_colour::Mid);
}

void drawCloud(LovyanGFX& d, int x, int y, uint16_t colour) {
    d.drawCircle(x - 9, y + 5, 7, colour);
    d.drawCircle(x + 3, y, 10, colour);
    drawLine(d, x - 16, y + 11, x + 17, y + 11, colour);
    drawLine(d, x - 16, y + 11, x - 13, y + 17, colour);
    drawLine(d, x + 17, y + 11, x + 13, y + 17, colour);
    drawLine(d, x - 13, y + 17, x + 13, y + 17, colour);
}

void drawWeatherIcon(LovyanGFX& d, int code, bool day, int x, int y, int scale = 1) {
    const uint16_t main = ext_colour::Main;
    const uint16_t peak = ext_colour::Peak;
    const uint16_t mid = ext_colour::Mid;
    if (code < 0) {
        d.setTextSize(2);
        d.setTextColor(mid, ext_colour::Off);
        d.setCursor(x - 6, y - 8);
        d.print("?");
        return;
    }
    const bool cloud = code >= 2;
    const bool fog = code == 45 || code == 48;
    const bool snow = (code >= 71 && code <= 77) || code == 85 || code == 86;
    const bool storm = code >= 95;
    if (code <= 2) {
        const int sunX = cloud ? x - 10 * scale : x;
        const int sunY = cloud ? y - 7 * scale : y - 12 * scale;
        if (day) drawSun(d, sunX, sunY, (cloud ? 5 : 8) * scale, peak, !cloud);
        else drawMoon(d, sunX, sunY, (cloud ? 6 : 10) * scale, 0.85f, peak,
                      ext_colour::Off);
    }
    if (cloud) {
        d.drawCircle(x - 9 * scale, y + 5 * scale, 6 * scale, main);
        d.drawCircle(x + 3 * scale, y, 9 * scale, main);
        drawLine(d, x - 15 * scale, y + 10 * scale, x + 15 * scale, y + 10 * scale, main);
        drawLine(d, x - 15 * scale, y + 10 * scale, x - 11 * scale, y + 16 * scale, main);
        drawLine(d, x + 15 * scale, y + 10 * scale, x + 11 * scale, y + 16 * scale, main);
        drawLine(d, x - 11 * scale, y + 16 * scale, x + 11 * scale, y + 16 * scale, main);
    }
    if (fog) {
        drawLine(d, x - 14 * scale, y + 26 * scale, x + 14 * scale, y + 26 * scale, mid);
        drawLine(d, x - 10 * scale, y + 32 * scale, x + 10 * scale, y + 32 * scale, mid);
    } else if (snow) {
        for (int i = -1; i <= 1; ++i) {
            const int sx = x + i * 10 * scale;
            drawLine(d, sx - 3 * scale, y + 27 * scale, sx + 3 * scale, y + 33 * scale, peak);
            drawLine(d, sx + 3 * scale, y + 27 * scale, sx - 3 * scale, y + 33 * scale, peak);
        }
    } else if (storm) {
        drawLine(d, x + 4 * scale, y + 22 * scale, x - 4 * scale, y + 31 * scale, peak);
        drawLine(d, x - 4 * scale, y + 31 * scale, x + 4 * scale, y + 31 * scale, peak);
        drawLine(d, x + 4 * scale, y + 31 * scale, x - 2 * scale, y + 39 * scale, peak);
    } else if (code >= 51) {
        for (int i = -1; i <= 1; ++i) {
            const int sx = x + i * 10 * scale;
            drawLine(d, sx, y + 24 * scale, sx - 3 * scale, y + 33 * scale, peak);
        }
    }
}

void drawHeader(LovyanGFX& d, const char* title) {
    d.fillRect(0, 0, d.width(), 18, ext_colour::Off);
    d.setTextSize(1);
    d.setTextColor(ext_colour::Peak, ext_colour::Off);
    d.setCursor(8, 5);
    d.print(title);
    d.setTextColor(ext_colour::Mid, ext_colour::Off);
    d.setCursor(196, 5);
    d.printf("WIFI[%c] %s", gNetwork.connected() ? 'X' : ' ', gTimeText);
    drawLine(d, 0, 17, d.width(), 17, ext_colour::Mid);
    d.drawRect(0, 0, d.width(), d.height(), ext_colour::Peak);
}

void drawFooter(LovyanGFX& d, const char* text) {
    drawLine(d, 0, 222, d.width(), 222, ext_colour::Mid);
    d.fillRect(1, 223, d.width() - 2, 16, ext_colour::Off);
    d.setTextSize(1);
    d.setTextColor(ext_colour::Main, ext_colour::Off);
    d.setCursor(8, 228);
    d.print(text);
}

void drawPanel(LovyanGFX& d, int x, int y, int width, int height, const char* title) {
    d.drawRect(x, y, width, height, ext_colour::Mid);
    d.setTextSize(1);
    d.setTextColor(ext_colour::Main, ext_colour::Off);
    d.setCursor(x + 5, y + 4);
    d.print(title);
    for (int lineY = y + 14; lineY < y + height - 2; lineY += 4) {
        drawLine(d, x + 2, lineY, x + width - 3, lineY, ext_colour::Grid);
    }
}

const Day* todayForecast() {
    if (!gHasForecast) return nullptr;
    const int index = todayIndex(gForecast, weatherNowEpoch());
    return index >= 0 ? &gForecast.days[index] : nullptr;
}

void drawNowPage(LovyanGFX& d) {
    if (!hasPlace()) {
        drawCentered(d, "NO LOCATION SAVED", 8, 312, 78, ext_colour::Peak, 2);
        drawCentered(d, "PRESS S TO SEARCH", 8, 312, 116, ext_colour::Main, 1);
        drawCentered(d, "MET NORWAY / NO API KEY", 8, 312, 145, ext_colour::Mid, 1);
        return;
    }
    const Place& place = *selectedPlace();
    drawCentered(d, place.name, 8, 312, 28, ext_colour::Peak, 2);
    drawCentered(d, gHasForecast ? condition(gForecast.code) : "Waiting for forecast",
                 8, 312, 52, ext_colour::Main, 1);

    char temperatureText[24] = "--";
    if (gHasForecast && gForecast.temperatureOk) {
        std::snprintf(temperatureText, sizeof(temperatureText), "%d%c",
                      static_cast<int>(std::round(
                          temperature(gForecast.temperature, gSettings.fahrenheit))),
                      gSettings.fahrenheit ? 'F' : 'C');
    }
    drawCentered(d, temperatureText, 8, 235, 75, ext_colour::Main, 5);
    drawWeatherIcon(d, gHasForecast ? gForecast.code : -1,
                    gHasForecast ? gForecast.day : true, 275, 88, 2);

    const Day* day = todayForecast();
    char high[16] = "--";
    char low[16] = "--";
    if (day && day->highOk) {
        std::snprintf(high, sizeof(high), "%.0f",
                      temperature(day->high, gSettings.fahrenheit));
    }
    if (day && day->lowOk) {
        std::snprintf(low, sizeof(low), "%.0f",
                      temperature(day->low, gSettings.fahrenheit));
    }
    char range[48] = {0};
    std::snprintf(range, sizeof(range), "HIGH %s   LOW %s", high, low);
    drawCentered(d, range, 8, 312, 147, ext_colour::Peak, 1);

    if (gHasForecast && gForecast.windOk) {
        char wind[64] = {0};
        if (gForecast.windSpeed <= 0.1f) {
            std::snprintf(wind, sizeof(wind), "WIND CALM");
        } else {
            std::snprintf(wind, sizeof(wind), "WIND %.0f KM/H FROM %s",
                          gForecast.windSpeed, windName(gForecast.windDirection));
        }
        drawCentered(d, wind, 8, 312, 174, ext_colour::Mid, 1);
    }
    const char* line = gStatus[0] ? gStatus :
                       !gNetwork.connected() ? "WI-FI NOT CONNECTED" :
                       gBusy ? "UPDATING FORECAST" :
                       gHasForecast ? "MET NORWAY FORECAST" :
                       "FORECAST UNAVAILABLE";
    drawCentered(d, line, 8, 312, 198, ext_colour::Mid, 1);
}

void drawHourlyPage(LovyanGFX& d) {
    drawCentered(d, "NEXT FIVE HOURS", 8, 312, 26, ext_colour::Mid, 1);
    const int64_t now = weatherNowEpoch();
    const unsigned start = gHasForecast ? nextHour(gForecast, now) : 0;
    for (unsigned i = 0; i < 5; ++i) {
        const int left = 8 + static_cast<int>(i) * 62;
        const int right = left + 56;
        const int centerX = left + 28;
        char time[16] = "--";
        char value[16] = "--";
        int code = -1;
        bool day = true;
        if (gHasForecast && start + i < gForecast.hourCount) {
            const Hour& hour = gForecast.hours[start + i];
            hourLabel(hour.time, gForecast.offsetSeconds, time, sizeof(time));
            if (hour.tempOk) {
                std::snprintf(value, sizeof(value), "%.0f",
                              temperature(hour.temperature, gSettings.fahrenheit));
            }
            code = hour.code;
            day = hour.day;
        }
        drawCentered(d, time, left, right, 50, ext_colour::Main, 1);
        drawWeatherIcon(d, code, day, centerX, 91, 1);
        drawCentered(d, value, left, right, 153, ext_colour::Peak, 2);
        if (gHasForecast && start + i < gForecast.hourCount) {
            const Hour& hour = gForecast.hours[start + i];
            if (hour.rainOk) {
                char rain[16] = {0};
                std::snprintf(rain, sizeof(rain), "%.1fmm", hour.rain);
                drawCentered(d, rain, left, right, 181, ext_colour::Mid, 1);
            }
        }
        if (i > 0) drawLine(d, left - 3, 42, left - 3, 196, ext_colour::Grid);
    }
}

void drawDetailsPage(LovyanGFX& d) {
    drawPanel(d, 8, 24, 148, 92, "RAIN / 24H mm");
    drawPanel(d, 164, 24, 148, 92, "WIND");
    drawPanel(d, 8, 124, 148, 92, "SUN / LOCAL");
    drawPanel(d, 164, 124, 148, 92, "MOON");

    const int64_t now = weatherNowEpoch();
    const unsigned start = gHasForecast ? nextHour(gForecast, now) : 0;
    float peak = 0;
    unsigned usable = 0;
    if (gHasForecast) {
        for (unsigned i = 0; i < 24 && start + i < gForecast.hourCount; ++i) {
            if (gForecast.hours[start + i].rainOk) {
                peak = std::max(peak, gForecast.hours[start + i].rain);
                ++usable;
            }
        }
    }
    if (usable) {
        const float scale = std::max(peak, 0.1f);
        drawLine(d, 14, 98, 148, 98, ext_colour::Mid);
        for (unsigned i = 0; i < 24 && start + i < gForecast.hourCount; ++i) {
            const Hour& hour = gForecast.hours[start + i];
            const int x = 16 + static_cast<int>(i) * 5;
            if (hour.rainOk) {
                const int height = static_cast<int>(std::round(hour.rain / scale * 30));
                if (height > 0) d.fillRect(x, 98 - height, 3, height, ext_colour::Peak);
                else d.drawPixel(x + 1, 97, ext_colour::Main);
            } else {
                drawLine(d, x, 94, x + 3, 97, ext_colour::Dim);
                drawLine(d, x + 3, 94, x, 97, ext_colour::Dim);
            }
        }
        char top[16] = {0};
        std::snprintf(top, sizeof(top), "%.1f", peak);
        d.setTextColor(ext_colour::Mid, ext_colour::Off);
        d.setCursor(14, 83);
        d.print(top);
    } else {
        drawCentered(d, "NO RAIN DATA", 8, 156, 76, ext_colour::Mid, 1);
    }

    d.drawCircle(238, 70, 22, ext_colour::Mid);
    d.setTextColor(ext_colour::Main, ext_colour::Off);
    d.setCursor(234, 42); d.print("N");
    d.setCursor(258, 66); d.print("E");
    d.setCursor(234, 91); d.print("S");
    d.setCursor(207, 66); d.print("W");
    if (gHasForecast && gForecast.windOk) {
        if (gForecast.windSpeed > 0.1f) {
            const float angle = gForecast.windDirection * 0.0174532925f;
            const int dx = static_cast<int>(std::sin(angle) * 16);
            const int dy = -static_cast<int>(std::cos(angle) * 16);
            drawLine(d, 238 - dx, 70 - dy, 238 + dx, 70 + dy, ext_colour::Peak);
        }
        char speed[24] = {0};
        std::snprintf(speed, sizeof(speed), "%.0f km/h", gForecast.windSpeed);
        drawCentered(d, speed, 172, 306, 98, ext_colour::Main, 1);
    } else {
        drawCentered(d, "--", 172, 306, 92, ext_colour::Mid, 2);
    }

    const Day* day = todayForecast();
    drawLine(d, 18, 196, 146, 196, ext_colour::Mid);
    for (int i = 0; i < 32; ++i) {
        const float a = i / 31.0f;
        const float b = (i + 1) / 31.0f;
        drawLine(d, 18 + static_cast<int>(a * 126),
                 196 - static_cast<int>(std::sin(a * 3.14159265f) * 35),
                 18 + static_cast<int>(b * 126),
                 196 - static_cast<int>(std::sin(b * 3.14159265f) * 35), ext_colour::Grid);
    }
    if (day) {
        char sunrise[16] = "--";
        char sunset[16] = "--";
        hourLabel(day->sunrise, gForecast.offsetSeconds, sunrise, sizeof(sunrise), true);
        hourLabel(day->sunset, gForecast.offsetSeconds, sunset, sizeof(sunset), true);
        d.setTextColor(ext_colour::Mid, ext_colour::Off);
        d.setCursor(12, 201); d.print(sunrise);
        d.setCursor(105, 201); d.print(sunset);
        const float progress = sunProgress(*day, now);
        if (progress >= 0) {
            d.fillCircle(18 + static_cast<int>(progress * 126),
                         196 - static_cast<int>(std::sin(progress * 3.14159265f) * 35),
                         4, ext_colour::Peak);
        }
    }

    if (day && day->moonOk) {
        drawMoon(d, 190, 169, 19, day->moonPhase, ext_colour::Main, ext_colour::Off);
        drawCentered(d, moonName(day->moonPhase), 214, 306, 147, ext_colour::Main, 1);
        char lit[24] = {0};
        std::snprintf(lit, sizeof(lit), "~%.0f%% LIT",
                      (1 - std::cos(day->moonPhase * 6.28318530718f)) * 50);
        drawCentered(d, lit, 214, 306, 187, ext_colour::Mid, 1);
    } else {
        d.drawCircle(190, 169, 19, ext_colour::Dim);
        drawCentered(d, "NO PHASE", 214, 306, 160, ext_colour::Mid, 1);
    }
}

void drawSettingsPage(LovyanGFX& d) {
    drawCentered(d, "SETTINGS", 8, 312, 28, ext_colour::Peak, 2);
    char units[32] = {0};
    std::snprintf(units, sizeof(units), "UNITS: %s", gSettings.fahrenheit ? "FAHRENHEIT" : "CELSIUS");
    d.drawRect(8, 52, 304, 24, ext_colour::Mid);
    d.setTextSize(1);
    d.setTextColor(ext_colour::Main, ext_colour::Off);
    d.setCursor(14, 61);
    d.print(units);
    d.setCursor(242, 61);
    d.print("F TOGGLE");

    d.setTextColor(ext_colour::Mid, ext_colour::Off);
    d.setCursor(10, 86);
    d.print("SAVED PLACES");
    if (gSettings.count == 0) {
        drawCentered(d, "NO PLACES / PRESS S TO SEARCH", 8, 312, 105, ext_colour::Mid, 1);
    } else {
        const int visible = std::min<int>(5, gSettings.count);
        int start = std::max(0, gSettingsCursor - visible + 1);
        start = std::min(start, std::max(0, static_cast<int>(gSettings.count) - visible));
        for (int row = 0; row < visible; ++row) {
            const int index = start + row;
            const int y = 101 + row * 19;
            const bool selected = index == gSettingsCursor;
            const bool active = static_cast<unsigned>(index) == gSettings.selected;
            if (selected) d.fillRect(8, y - 2, 304, 18, ext_colour::Main);
            d.setTextColor(selected ? ext_colour::Black : ext_colour::Main,
                           selected ? ext_colour::Main : ext_colour::Off);
            d.setCursor(12, y);
            d.printf("%c %-22s %s", active ? '*' : ' ', gSettings.places[index].name,
                     gSettings.places[index].country);
        }
    }
    drawCentered(d, "S SEARCH + SAVE   ENTER USE   X REMOVE", 8, 312, 201,
                 ext_colour::Mid, 1);
}

void drawSearchPage(LovyanGFX& d) {
    drawCentered(d, "SEARCH LOCATION", 8, 312, 28, ext_colour::Peak, 2);
    d.drawRect(8, 55, 304, 30, ext_colour::Mid);
    d.setTextSize(2);
    d.setTextColor(ext_colour::Main, ext_colour::Off);
    d.setCursor(16, 62);
    const size_t visibleStart = gSearchLength > 22 ? gSearchLength - 22 : 0;
    d.print(gSearchQuery + visibleStart);
    const int cursorX = 16 + static_cast<int>(gSearchLength - visibleStart) * 12;
    d.fillRect(cursorX, 62, 7, 15, ext_colour::Peak);
    drawCentered(d, "CITY OR CITY, COUNTRY", 8, 312, 100, ext_colour::Mid, 1);
    const char* message = gBusy ? "SEARCHING..." : gStatus[0] ? gStatus : "TYPE 2-40 CHARACTERS";
    drawCentered(d, message, 8, 312, 128, ext_colour::Peak, 1);
    drawCentered(d, "OPENSTREETMAP NOMINATIM", 8, 312, 158, ext_colour::Dim, 1);
}

void drawResultsPage(LovyanGFX& d) {
    drawCentered(d, "SEARCH RESULTS", 8, 312, 27, ext_colour::Peak, 2);
    if (gSearchResults.count == 0) {
        drawCentered(d, "NO MATCHES", 8, 312, 90, ext_colour::Mid, 2);
        return;
    }
    const int visible = std::min<int>(5, gSearchResults.count);
    int start = std::max(0, gResultCursor - visible + 1);
    start = std::min(start, std::max(0, static_cast<int>(gSearchResults.count) - visible));
    for (int row = 0; row < visible; ++row) {
        const int index = start + row;
        const int y = 55 + row * 29;
        const bool selected = index == gResultCursor;
        if (selected) d.fillRect(8, y - 2, 304, 27, ext_colour::Main);
        const Place& place = gSearchResults.places[index];
        d.setTextSize(1);
        d.setTextColor(selected ? ext_colour::Black : ext_colour::Main,
                       selected ? ext_colour::Main : ext_colour::Off);
        d.setCursor(12, y);
        d.print(place.name);
        d.setTextColor(selected ? ext_colour::Black : ext_colour::Mid,
                       selected ? ext_colour::Main : ext_colour::Off);
        d.setCursor(12, y + 11);
        d.printf("%s / %s", place.admin[0] ? place.admin : place.timezone, place.country);
    }
}

void externalRenderer(LovyanGFX& d, void*) {
    d.fillScreen(ext_colour::Off);
    for (int y = 20; y < 222; y += 4) {
        d.drawFastHLine(1, y, d.width() - 2, ext_colour::Grid);
    }
    const char* title = "WEATHER / NOW";
    const char* footer = "L/R PAGE  S SEARCH  F UNIT  R REFRESH  ESC HOME";
    switch (gPage) {
        case Page::Now: title = "WEATHER / NOW"; break;
        case Page::Hourly: title = "WEATHER / 5H"; break;
        case Page::Details: title = "WEATHER / DETAILS"; break;
        case Page::Settings:
            title = "WEATHER / SETTINGS";
            footer = "UP/DN PLACE  ENTER USE  S SEARCH  F UNIT  X REMOVE";
            break;
        case Page::Search:
            title = "WEATHER / SEARCH";
            footer = "TYPE  ENTER SEARCH  DEL ERASE  ESC BACK";
            break;
        case Page::Results:
            title = "WEATHER / RESULTS";
            footer = "UP/DN SELECT  ENTER SAVE  ESC BACK";
            break;
    }
    drawHeader(d, title);
    if (gPage == Page::Now) drawNowPage(d);
    else if (gPage == Page::Hourly) drawHourlyPage(d);
    else if (gPage == Page::Details) drawDetailsPage(d);
    else if (gPage == Page::Settings) drawSettingsPage(d);
    else if (gPage == Page::Search) drawSearchPage(d);
    else drawResultsPage(d);
    drawFooter(d, footer);
}

void drawInternal() {
    auto& d = gDisplay.internal();
    d.startWrite();
    d.fillScreen(int_colour::Off);
    d.setTextSize(1);
    d.setTextColor(int_colour::Peak, int_colour::Off);
    d.setCursor(6, 4);
    d.print("WEATHER");
    d.setTextColor(int_colour::Mid, int_colour::Off);
    d.setCursor(166, 4);
    d.printf("W[%c] %s", gNetwork.connected() ? 'X' : ' ', gTimeText);
    d.drawFastHLine(0, 18, d.width(), int_colour::Mid);
    d.setTextSize(1);
    d.setTextColor(int_colour::Main, int_colour::Off);
    d.setCursor(8, 28);
    if (!hasPlace()) {
        d.print("NO LOCATION");
        d.setTextColor(int_colour::Mid, int_colour::Off);
        d.setCursor(8, 44);
        d.print("USE EXTERNAL SCREEN TO SEARCH");
    } else {
        d.print(selectedPlace()->name);
        d.setTextSize(2);
        d.setCursor(8, 50);
        if (gHasForecast && gForecast.temperatureOk) {
            d.printf("%d%c", static_cast<int>(std::round(
                                 temperature(gForecast.temperature, gSettings.fahrenheit))),
                     gSettings.fahrenheit ? 'F' : 'C');
        } else {
            d.print("--");
        }
        d.setTextSize(1);
        d.setTextColor(int_colour::Mid, int_colour::Off);
        d.setCursor(8, 76);
        d.print(gHasForecast ? condition(gForecast.code) : "WAITING");
    }
    d.setCursor(8, 117);
    d.setTextColor(int_colour::Mid, int_colour::Off);
    const char* page = gPage == Page::Now ? "NOW" :
                       gPage == Page::Hourly ? "5H" :
                       gPage == Page::Details ? "DETAILS" :
                       gPage == Page::Settings ? "SETTINGS" :
                       gPage == Page::Search ? "SEARCH" : "RESULTS";
    d.printf("%s  ESC HOME", page);
    {
        char castBuf[20] = "CAST:OFF";
        if (gRemoteCast.running()) {
            std::snprintf(castBuf, sizeof(castBuf), "http://%s",
                          gNetwork.ipAddress().c_str());
        }
        d.setTextColor(
            gRemoteCast.running()
                ? (gRemoteCast.clientCount() > 0 ? int_colour::Peak : int_colour::Main)
                : int_colour::Mid,
            int_colour::Off);
        d.setCursor(120, 117);
        d.printf("%-19.19s", castBuf);
    }
    d.endWrite();
    gInternalNeedsRedraw = false;
}

void drawExternal() {
    if (gDisplay.isExternalReady()) {
        gDisplay.renderExternal(externalRenderer, nullptr);
    }
    gInternalNeedsRedraw = true;
    gExternalNeedsRedraw = false;
}

bool loadSettings() {
    Preferences preferences;
    if (!preferences.begin("adv_weather", true)) return false;
    const String encoded = preferences.getString("settings", "");
    preferences.end();
    if (encoded.isEmpty()) return false;

    JsonDocument document;
    if (deserializeJson(document, encoded) != DeserializationError::Ok) return false;
    if ((document["version"] | 0) != 1) return false;
    Settings loaded;
    loaded.fahrenheit = document["fahrenheit"] | false;
    loaded.selected = document["selected"] | 0U;
    JsonArrayConst places = document["places"].as<JsonArrayConst>();
    if (places.isNull() || places.size() > kMaxPlaces) return false;
    for (JsonVariantConst item : places) {
        Place& place = loaded.places[loaded.count];
        JsonObjectConst object = item.as<JsonObjectConst>();
        place.id = object["id"] | static_cast<int64_t>(0);
        place.latitude = object["latitude"] | 0.0;
        place.longitude = object["longitude"] | 0.0;
        copyText(place.name, sizeof(place.name), object["name"] | "");
        copyText(place.admin, sizeof(place.admin), object["admin"] | "");
        copyText(place.country, sizeof(place.country), object["country"] | "");
        copyText(place.timezone, sizeof(place.timezone), object["timezone"] | "");
        if (place.id <= 0 || place.name[0] == '\0') return false;
        ++loaded.count;
    }
    if (loaded.selected >= (loaded.count ? loaded.count : 1)) loaded.selected = 0;
    gSettings = loaded;
    gSettingsCursor = gSettings.count ? static_cast<int>(gSettings.selected) : 0;
    return true;
}

bool persistSettings() {
    JsonDocument document;
    document["version"] = 1;
    document["fahrenheit"] = gSettings.fahrenheit;
    document["selected"] = gSettings.selected;
    JsonArray places = document["places"].to<JsonArray>();
    for (unsigned i = 0; i < gSettings.count; ++i) {
        const Place& place = gSettings.places[i];
        JsonObject object = places.add<JsonObject>();
        object["id"] = place.id;
        object["latitude"] = place.latitude;
        object["longitude"] = place.longitude;
        object["name"] = place.name;
        object["admin"] = place.admin;
        object["country"] = place.country;
        object["timezone"] = place.timezone;
    }
    String encoded;
    serializeJson(document, encoded);
    if (encoded.length() >= kMaxSettings) return false;
    Preferences preferences;
    if (!preferences.begin("adv_weather", false)) return false;
    const size_t written = preferences.putString("settings", encoded);
    preferences.end();
    return written == encoded.length();
}

bool savePlace(const Place& place) {
    for (unsigned i = 0; i < gSettings.count; ++i) {
        if (gSettings.places[i].id == place.id) {
            gSettings.places[i] = place;
            gSettings.selected = i;
            gSettingsCursor = static_cast<int>(i);
            return true;
        }
    }
    if (gSettings.count >= kMaxPlaces) return false;
    gSettings.places[gSettings.count] = place;
    gSettings.selected = gSettings.count++;
    gSettingsCursor = static_cast<int>(gSettings.selected);
    return true;
}

void selectPlace(unsigned index) {
    if (index >= gSettings.count) return;
    gSettings.selected = index;
    gSettingsCursor = static_cast<int>(index);
    const Place& place = gSettings.places[index];
    if (gForecastPlaceId != place.id) {
        gHasForecast = false;
        gForecast = Forecast{};
        gForecastPlaceId = place.id;
    }
    gFetchDueMs = 0;
    gFetchFailures = 0;
    gPage = Page::Now;
    persistSettings();
    markRedraw();
}

void removePlace(unsigned index) {
    if (index >= gSettings.count) return;
    for (unsigned i = index + 1; i < gSettings.count; ++i) {
        gSettings.places[i - 1] = gSettings.places[i];
    }
    gSettings.places[--gSettings.count] = Place{};
    if (gSettings.selected > index) --gSettings.selected;
    if (gSettings.selected >= gSettings.count) {
        gSettings.selected = gSettings.count ? gSettings.count - 1 : 0;
    }
    gSettingsCursor = gSettings.count ? std::min<int>(index, gSettings.count - 1) : 0;
    gHasForecast = false;
    gForecast = Forecast{};
    gForecastPlaceId = 0;
    gFetchDueMs = 0;
    persistSettings();
    markRedraw();
}

void startForecastFetch() {
    if (gBusy || !hasPlace() || !gNetwork.connected()) return;
    WeatherJob job;
    job.kind = WeatherJobKind::Forecast;
    job.place = *selectedPlace();
    if (fetchStart(job)) {
        gBusy = true;
        setStatus("UPDATING FORECAST");
    }
}

void startSearchFetch() {
    if (gBusy || !gNetwork.connected() || gSearchLength < 2) {
        setStatus(!gNetwork.connected() ? "WI-FI NOT CONNECTED" : "ENTER AT LEAST 2 CHARACTERS");
        return;
    }
    WeatherJob job;
    job.kind = WeatherJobKind::Search;
    job.generation = ++gSearchGeneration;
    copyText(job.query, sizeof(job.query), gSearchQuery);
    if (fetchStart(job)) {
        gBusy = true;
        gSearchResults = SearchResults{};
        setStatus("SEARCHING OPENSTREETMAP");
    }
}

void beginSearch() {
    gPage = Page::Search;
    gSearchQuery[0] = '\0';
    gSearchLength = 0;
    gStatus[0] = '\0';
    markRedraw();
}

void cyclePage(int direction) {
    int page = static_cast<int>(gPage);
    if (page > static_cast<int>(Page::Settings)) page = static_cast<int>(Page::Now);
    page = (page + direction + 4) % 4;
    gPage = static_cast<Page>(page);
    markRedraw();
}

void cyclePlace(int direction) {
    if (gSettings.count <= 1) return;
    int index = static_cast<int>(gSettings.selected) + direction;
    if (index < 0) index = static_cast<int>(gSettings.count) - 1;
    if (index >= static_cast<int>(gSettings.count)) index = 0;
    selectPlace(static_cast<unsigned>(index));
}

void handleSearchKey(const KeyEvent& event) {
    if (event.action == KeyAction::Esc) {
        gPage = Page::Settings;
        markRedraw();
        return;
    }
    if (event.action == KeyAction::Back) {
        if (gSearchLength) gSearchQuery[--gSearchLength] = '\0';
        markRedraw();
        return;
    }
    if (event.action == KeyAction::Enter) {
        startSearchFetch();
        return;
    }
    if (event.action == KeyAction::Char && event.ch >= 32 && event.ch <= 126 &&
        gSearchLength < sizeof(gSearchQuery) - 1) {
        gSearchQuery[gSearchLength++] = event.ch;
        gSearchQuery[gSearchLength] = '\0';
        markRedraw();
    }
}

void handleResultsKey(const KeyEvent& event) {
    if (event.action == KeyAction::Esc || event.action == KeyAction::Back) {
        gPage = Page::Search;
        markRedraw();
        return;
    }
    if (gSearchResults.count == 0) return;
    if (event.action == KeyAction::Up ||
        (event.action == KeyAction::Char && event.ch == ';')) {
        gResultCursor = gResultCursor <= 0 ? gSearchResults.count - 1 : gResultCursor - 1;
        markRedraw();
    } else if (event.action == KeyAction::Down ||
               (event.action == KeyAction::Char && event.ch == '.')) {
        gResultCursor = (gResultCursor + 1) % gSearchResults.count;
        markRedraw();
    } else if (event.action == KeyAction::Enter) {
        if (savePlace(gSearchResults.places[gResultCursor])) {
            persistSettings();
            gHasForecast = false;
            gForecast = Forecast{};
            gForecastPlaceId = gSettings.places[gSettings.selected].id;
            gFetchDueMs = 0;
            gFetchFailures = 0;
            gPage = Page::Now;
            setStatus("LOCATION SAVED");
        } else {
            setStatus("PLACE LIST FULL / REMOVE ONE");
        }
    }
}

void handleSettingsKey(const KeyEvent& event) {
    if (event.action == KeyAction::Up ||
        (event.action == KeyAction::Char && event.ch == ';')) {
        if (gSettings.count) {
            gSettingsCursor = gSettingsCursor <= 0 ? gSettings.count - 1 : gSettingsCursor - 1;
            markRedraw();
        }
        return;
    }
    if (event.action == KeyAction::Down ||
        (event.action == KeyAction::Char && event.ch == '.')) {
        if (gSettings.count) {
            gSettingsCursor = (gSettingsCursor + 1) % gSettings.count;
            markRedraw();
        }
        return;
    }
    if (event.action == KeyAction::Enter && gSettings.count) {
        selectPlace(static_cast<unsigned>(gSettingsCursor));
        return;
    }
    if (event.action == KeyAction::Char) {
        if (event.ch == 's' || event.ch == 'S') beginSearch();
        else if (event.ch == 'f' || event.ch == 'F') {
            gSettings.fahrenheit = !gSettings.fahrenheit;
            persistSettings();
            setStatus(gSettings.fahrenheit ? "UNITS: FAHRENHEIT" : "UNITS: CELSIUS");
        } else if ((event.ch == 'x' || event.ch == 'X') && gSettings.count) {
            removePlace(static_cast<unsigned>(gSettingsCursor));
            setStatus("LOCATION REMOVED");
        }
    }
}

void handleKeyEvent(const KeyEvent& event) {
    if (event.action == KeyAction::Tab) {
        gDisplay.toggleActiveTarget();
        markRedraw();
        return;
    }
    if (gPage == Page::Search) {
        handleSearchKey(event);
        return;
    }
    if (gPage == Page::Results) {
        handleResultsKey(event);
        return;
    }
    if (event.action == KeyAction::Esc ||
        (event.action == KeyAction::Char && (event.ch == 'q' || event.ch == 'Q'))) {
        gRemoteCast.stop();
        AppLifecycle::returnToLauncher();
    }
    if (event.action == KeyAction::Left ||
        (event.action == KeyAction::Char && event.ch == ',')) {
        cyclePage(-1);
        return;
    }
    if (event.action == KeyAction::Right ||
        (event.action == KeyAction::Char && event.ch == '/')) {
        cyclePage(1);
        return;
    }
    if (gPage == Page::Settings) {
        handleSettingsKey(event);
        return;
    }
    if (event.action == KeyAction::Up) {
        cyclePlace(-1);
        return;
    }
    if (event.action == KeyAction::Down) {
        cyclePlace(1);
        return;
    }
    if (event.action == KeyAction::Char) {
        if (event.ch == 's' || event.ch == 'S') beginSearch();
        else if (event.ch == 'f' || event.ch == 'F') {
            gSettings.fahrenheit = !gSettings.fahrenheit;
            persistSettings();
            setStatus(gSettings.fahrenheit ? "UNITS: FAHRENHEIT" : "UNITS: CELSIUS");
        } else if (event.ch == 'r' || event.ch == 'R') {
            gFetchDueMs = 0;
            gFetchFailures = 0;
            startForecastFetch();
        }
    } else if (event.action == KeyAction::Enter && gPage == Page::Now) {
        gFetchDueMs = 0;
        startForecastFetch();
    }
}

void updateWeather() {
    gNetwork.update();
    if (gNetwork.connected() && !gRemoteCast.running()) {
        gRemoteCast.start();
        markRedraw();
    } else if (!gNetwork.connected() && gRemoteCast.running()) {
        gRemoteCast.stop();
        markRedraw();
    }
    gClock.update(gNetwork.connected());

    if (fetchResult(gWeatherResult)) {
        gBusy = false;
        const uint32_t now = millis();
        if (gWeatherResult.kind == WeatherJobKind::Search) {
            if (gWeatherResult.generation == gSearchGeneration) {
                if (gWeatherResult.ok) {
                    gSearchResults = gWeatherResult.search;
                    gResultCursor = 0;
                    gPage = Page::Results;
                    setStatus(gSearchResults.count ? "SELECT A LOCATION" : "NO MATCHES");
                } else {
                    setStatus(fetchErrorText(gWeatherResult.error), 8000);
                }
            }
        } else if (hasPlace() && gWeatherResult.placeId == selectedPlace()->id) {
            if (gWeatherResult.ok) {
                gForecast = gWeatherResult.forecast;
                gForecastPlaceId = gWeatherResult.placeId;
                gHasForecast = true;
                gFetchFailures = 0;
                gFetchDueMs = now + 15UL * 60UL * 1000UL;
                setStatus("FORECAST UPDATED");
            } else {
                gFetchFailures = std::min<uint8_t>(gFetchFailures + 1, 5);
                const uint32_t backoff = std::min<uint32_t>(60UL << (gFetchFailures - 1), 900UL);
                gFetchDueMs = now + backoff * 1000UL;
                setStatus(fetchErrorText(gWeatherResult.error), 8000);
            }
        }
        markRedraw();
    }

    if (hasPlace() && gForecastPlaceId != selectedPlace()->id) {
        gHasForecast = false;
        gForecast = Forecast{};
        gForecastPlaceId = selectedPlace()->id;
        gFetchDueMs = 0;
    }
    const uint32_t now = millis();
    if (!gBusy && gPage != Page::Search && gPage != Page::Results &&
        hasPlace() && gNetwork.connected() && now >= gFetchDueMs) {
        startForecastFetch();
    }
    if (gNetwork.revision() != gLastNetworkRevision) {
        gLastNetworkRevision = gNetwork.revision();
        if (!gNetwork.connected() && gBusy) gBusy = false;
        markRedraw();
    }
    if (gClock.revision() != gLastClockRevision) {
        gLastClockRevision = gClock.revision();
        markRedraw();
    }
    if (gStatusUntilMs && now >= gStatusUntilMs) {
        gStatusUntilMs = 0;
        gStatus[0] = '\0';
        markRedraw();
    }
}

}  // namespace

void setup() {
    AppLifecycle::commitCooperativeRecovery();
    Serial.begin(115200);
    auto config = M5.config();
    M5Cardputer.begin(config, true);
    gKeyboard.begin();
    gClock.begin();
    gConfig.loadFromNvs(gProfile);
    gProfile.external.enabled = true;
    gProfile.external.frequency = 40000000;
    gProfile.external.pins.miso = -1;
    gProfile.external.pins.dc = 6;
    gProfile.external.pins.rst = 3;
    gProfile.mode = DisplayMode::Independent;
    gProfile.internalRole = InternalDisplayRole::Status;
    gStorage.beginBus();
    gDisplay.begin(gProfile, gStorage.spiMutex());
    gDisplay.enableMirror(true);
    if (gDisplay.isExternalReady()) gDisplay.setActiveTarget(DisplayTarget::External);
    loadSettings();
    if (addDefaultPlaces(gSettings)) persistSettings();
    gSettingsCursor = gSettings.count ? static_cast<int>(gSettings.selected) : 0;
    if (hasPlace()) gForecastPlaceId = selectedPlace()->id;
    fetchInit();
    gNetwork.begin(true);
    gRemoteCast.begin(gDisplay, gKeyboard);
    if (gNetwork.connected()) gRemoteCast.start();
    gClock.formatTime(gTimeText, sizeof(gTimeText));
    gLastNetworkRevision = gNetwork.revision();
    gLastClockRevision = gClock.revision();
    Serial.printf("Weather app: external=%s places=%u\n",
                  gDisplay.isExternalReady() ? "ready" : gDisplay.lastError(),
                  gSettings.count);
}

void loop() {
    M5Cardputer.update();
    updateWeather();
    KeyEvent event;
    if (gKeyboard.poll(event)) handleKeyEvent(event);

    const uint32_t now = millis();
    if (now - gLastClockRefreshMs >= 1000) {
        gLastClockRefreshMs = now;
        char nextTime[8] = {0};
        gClock.formatTime(nextTime, sizeof(nextTime));
        if (std::strcmp(nextTime, gTimeText) != 0) {
            copyText(gTimeText, sizeof(gTimeText), nextTime);
            markRedraw();
        }
    }
    if (gInternalNeedsRedraw) drawInternal();
    if (gExternalNeedsRedraw) drawExternal();
    gRemoteCast.update();
    delay(10);
}
