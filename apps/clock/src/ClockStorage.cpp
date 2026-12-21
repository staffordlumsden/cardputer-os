#include "ClockStorage.h"

#include <Arduino.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <WiFiClient.h>
#include <algorithm>
#include <cstdio>
#include <cstring>

#include "ClockManager.h"

namespace cardputer_os {
namespace clock_app {

namespace {

constexpr const char* kAppNvsNamespace = "adv_clock_app";

void urlEncodeQuery(const char* src, char* out, size_t outCap) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    if (!src || !out || outCap == 0) return;
    size_t pos = 0;
    for (size_t i = 0; src[i] != '\0' && pos + 4 < outCap; ++i) {
        const unsigned char c = static_cast<unsigned char>(src[i]);
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') {
            out[pos++] = static_cast<char>(c);
        } else if (c == ' ') {
            out[pos++] = '+';
        } else {
            out[pos++] = '%';
            out[pos++] = kHex[(c >> 4) & 0x0F];
            out[pos++] = kHex[c & 0x0F];
        }
    }
    out[pos] = '\0';
}

}  // namespace

void loadClockAppPrefs(ClockAppPrefs& out) {
    out = ClockAppPrefs{};
    populateDefaultCities(out.cities, out.cityCount, kMaxSavedCities);

    Preferences prefs;
    if (prefs.begin(kAppNvsNamespace, true)) {
        out.use24Hour = prefs.getBool("use24h", true);
        String tzLbl = prefs.getString("tz_label", "Sydney (AEST/AEDT)");
        std::strncpy(out.localTzLabel, tzLbl.c_str(), sizeof(out.localTzLabel) - 1);

        out.alarm.enabled = prefs.getBool("alm_en", false);
        const uint8_t hr = prefs.getUChar("alm_hr", 7);
        const uint8_t mn = prefs.getUChar("alm_min", 0);
        const uint8_t rep = prefs.getUChar("alm_rep", 0);
        out.alarm.hour = hr < 24 ? hr : 7;
        out.alarm.minute = mn < 60 ? mn : 0;
        out.alarm.repeat = rep <= static_cast<uint8_t>(AlarmRepeat::Weekends)
                               ? static_cast<AlarmRepeat>(rep)
                               : AlarmRepeat::Once;
        out.alarm.volume = prefs.getUChar("alm_vol", 220);
        const uint8_t snz = prefs.getUChar("alm_snz", 5);
        out.alarm.snoozeMinutes = (snz >= 1 && snz <= 30) ? snz : 5;

        const uint8_t savedCount = prefs.getUChar("city_cnt", 0);
        if (savedCount > 0 && savedCount <= kMaxSavedCities) {
            size_t loaded = 0;
            for (size_t i = 0; i < savedCount; ++i) {
                char kName[16], kReg[16], kCtry[16], kIana[16], kPosix[16], kKnown[16];
                std::snprintf(kName, sizeof(kName), "c%u_n", static_cast<unsigned>(i));
                std::snprintf(kReg, sizeof(kReg), "c%u_r", static_cast<unsigned>(i));
                std::snprintf(kCtry, sizeof(kCtry), "c%u_c", static_cast<unsigned>(i));
                std::snprintf(kIana, sizeof(kIana), "c%u_i", static_cast<unsigned>(i));
                std::snprintf(kPosix, sizeof(kPosix), "c%u_p", static_cast<unsigned>(i));
                std::snprintf(kKnown, sizeof(kKnown), "c%u_k", static_cast<unsigned>(i));

                String nm = prefs.getString(kName, "");
                String pz = prefs.getString(kPosix, "");
                if (nm.length() == 0 || pz.length() == 0) continue;

                SavedCity& c = out.cities[loaded++];
                c = SavedCity{};
                std::strncpy(c.name, nm.c_str(), sizeof(c.name) - 1);
                std::strncpy(c.region, prefs.getString(kReg, "").c_str(), sizeof(c.region) - 1);
                std::strncpy(c.country, prefs.getString(kCtry, "").c_str(), sizeof(c.country) - 1);
                std::strncpy(c.ianaTz, prefs.getString(kIana, "").c_str(), sizeof(c.ianaTz) - 1);
                std::strncpy(c.posixTz, pz.c_str(), sizeof(c.posixTz) - 1);
                c.tzKnown = prefs.getBool(kKnown, lookupPosixTz(c.ianaTz) != nullptr);
            }
            if (loaded > 0) out.cityCount = loaded;
        }
        prefs.end();
    }

    Preferences clkPrefs;
    if (clkPrefs.begin("adv_clock", true)) {
        String pz = clkPrefs.getString("tz", ClockManager::kDefaultTimezone);
        std::strncpy(out.localPosixTz, pz.c_str(), sizeof(out.localPosixTz) - 1);
        clkPrefs.end();
    }
}

void saveClockAppPrefs(const ClockAppPrefs& p) {
    Preferences prefs;
    if (!prefs.begin(kAppNvsNamespace, false)) return;

    prefs.putBool("use24h", p.use24Hour);
    prefs.putString("tz_label", p.localTzLabel);
    prefs.putBool("alm_en", p.alarm.enabled);
    prefs.putUChar("alm_hr", p.alarm.hour);
    prefs.putUChar("alm_min", p.alarm.minute);
    prefs.putUChar("alm_rep", static_cast<uint8_t>(p.alarm.repeat));
    prefs.putUChar("alm_vol", p.alarm.volume);
    prefs.putUChar("alm_snz", p.alarm.snoozeMinutes);

    const size_t cnt = std::min(p.cityCount, kMaxSavedCities);
    prefs.putUChar("city_cnt", static_cast<uint8_t>(cnt));
    for (size_t i = 0; i < cnt; ++i) {
        char kName[16], kReg[16], kCtry[16], kIana[16], kPosix[16], kKnown[16];
        std::snprintf(kName, sizeof(kName), "c%u_n", static_cast<unsigned>(i));
        std::snprintf(kReg, sizeof(kReg), "c%u_r", static_cast<unsigned>(i));
        std::snprintf(kCtry, sizeof(kCtry), "c%u_c", static_cast<unsigned>(i));
        std::snprintf(kIana, sizeof(kIana), "c%u_i", static_cast<unsigned>(i));
        std::snprintf(kPosix, sizeof(kPosix), "c%u_p", static_cast<unsigned>(i));
        std::snprintf(kKnown, sizeof(kKnown), "c%u_k", static_cast<unsigned>(i));
        prefs.putString(kName, p.cities[i].name);
        prefs.putString(kReg, p.cities[i].region);
        prefs.putString(kCtry, p.cities[i].country);
        prefs.putString(kIana, p.cities[i].ianaTz);
        prefs.putString(kPosix, p.cities[i].posixTz);
        prefs.putBool(kKnown, p.cities[i].tzKnown);
    }
    prefs.end();
}

size_t fetchOpenMeteoCities(const char* query,
                            SavedCity* outResults,
                            size_t maxResults,
                            char* statusOut,
                            size_t statusCap) {
    if (!query || query[0] == '\0') {
        std::snprintf(statusOut, statusCap, "ENTER A CITY NAME");
        return 0;
    }

    char encoded[96] = {0};
    urlEncodeQuery(query, encoded, sizeof(encoded));
    String url = String("http://geocoding-api.open-meteo.com/v1/search?name=") +
                 encoded + "&count=8&language=en&format=json";

    WiFiClient client;
    HTTPClient http;
    http.setTimeout(7000);
    if (!http.begin(client, url)) {
        std::snprintf(statusOut, statusCap, "ERR: HTTP INIT FAILED");
        return 0;
    }
    const int code = http.GET();
    if (code != 200) {
        std::snprintf(statusOut, statusCap, "ERR: HTTP %d", code);
        http.end();
        return 0;
    }
    const String payload = http.getString();
    http.end();

    const size_t count = parseOpenMeteoGeocodingJson(payload.c_str(), outResults, maxResults);
    if (count == 0) {
        std::snprintf(statusOut, statusCap, "NO MATCHING CITIES");
    } else {
        std::snprintf(statusOut, statusCap, "%u RESULT(S)", static_cast<unsigned>(count));
    }
    return count;
}

}  // namespace clock_app
}  // namespace cardputer_os
