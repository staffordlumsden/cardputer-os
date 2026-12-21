#include <Arduino.h>
#include <M5Cardputer.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>

#include "AppLifecycle.h"
#include "ClockCore.h"
#include "ClockManager.h"
#include "ClockStorage.h"
#include "ClockVisuals.h"
#include "ConfigStore.h"
#include "DisplayManager.h"
#include "DisplayProfile.h"
#include "KeyboardManager.h"
#include "NetworkManager.h"
#include "RemoteCastServer.h"
#include "StorageManager.h"

using namespace cardputer_os;
using namespace cardputer_os::clock_app;

namespace {

namespace int_colour {
constexpr uint16_t Peak = 0xFE6C;
constexpr uint16_t Main = 0xFD80;
constexpr uint16_t Mid = 0xC3C3;
constexpr uint16_t Grid = 0x3900;
constexpr uint16_t Off = 0x0820;
constexpr uint16_t Black = 0x0000;
}  // namespace int_colour

namespace ext_colour {
constexpr uint16_t Peak = 0xFC00;
constexpr uint16_t Main = 0xFB20;
constexpr uint16_t Mid = 0xCA60;
constexpr uint16_t Dim = 0x7980;
constexpr uint16_t Grid = 0x38C0;
constexpr uint16_t Off = 0x0800;
constexpr uint16_t Black = 0x0000;
}  // namespace ext_colour

enum VisualPalIdx : uint8_t {
    kPalOff = 0,
    kPalGrid = 1,
    kPalDim = 2,
    kPalMid = 3,
    kPalMain = 4,
    kPalPeak = 5,
    kPalBlack = 6,
};

constexpr int kVisualFrameW = 128;
constexpr int kVisualFrameH = 150;
constexpr int kVisualSpriteW = kVisualFrameW - 2;  // 126 px
constexpr int kVisualSpriteH = kVisualFrameH - 2;  // 148 px
constexpr int kRightVisualX = 186;
constexpr int kRightVisualY = 36;
constexpr int kLeftVisualX = 8;
constexpr int kLeftVisualY = 36;
constexpr float kWorldTextScale = 2.5f;

enum class ClockTab : uint8_t {
    Local = 0,
    World,
    Stopwatch,
    Timer,
    Alarm,
};

constexpr size_t kTabCount = 5;

ConfigStore gConfig;
StorageManager gStorage;
DisplayManager gDisplay;
KeyboardManager gKeyboard;
NetworkManager gNetwork;
RemoteCastServer gRemoteCast;
ClockManager gClock;
DisplayProfile gProfile;
ClockAppPrefs gPrefs{};

ClockTab gActiveTab = ClockTab::Local;
bool gFullScreen = false;

bool gEditingManualTime = false;
int gManualField = 0;
int gManualYear = 2026;
int gManualMonth = 11;
int gManualDay = 25;
int gManualHour = 12;
int gManualMinute = 0;

bool gSelectingLocalTz = false;
size_t gTzSelection = 0;
size_t gTzScroll = 0;

size_t gCitySelection = 0;
size_t gCityScroll = 0;

bool gSearchingCity = false;
bool gShowingSearchResults = false;
char gSearchQuery[33] = {0};
size_t gSearchQueryLen = 0;
SavedCity gSearchResults[kMaxSearchResults]{};
size_t gSearchResultCount = 0;
size_t gSearchResultSelection = 0;
char gSearchStatus[48] = {0};

StopwatchState gStopwatch{};
TimerState gTimer{};
bool gEditingTimer = false;
int gTimerField = 0;

AlarmRuntime gAlarmRt{};
bool gEditingAlarm = false;
int gAlarmField = 0;

uint32_t gSpeakerStepMs = 0;
uint8_t gSpeakerStep = 0;
uint32_t gSpeakerTestUntilMs = 0;

bool gInternalNeedsRedraw = true;
bool gInternalTickRedraw = false;
bool gExternalNeedsRedraw = true;
bool gExternalTickRedraw = false;
bool gExternalVisualRedraw = false;
uint32_t gLastClockRevision = 0;
uint32_t gLastNetworkRevision = 0;
uint32_t gLastRemoteClients = 0;
uint32_t gLastSecondDrawMs = 0;
uint32_t gLastStopwatchDrawMs = 0;
uint32_t gLastTimerDrawMs = 0;
uint32_t gLastImuMs = 0;
time_t gLastCheckedMinuteEpoch = -1;

LGFX_Sprite gVisualSprite{};
bool gVisualSpriteReady = false;
ClockImuState gImu{};
float gEarthSpinDeg = 0.0f;
int gPrevTimerBlocks = -1;

void initVisualSprite() {
    if (gVisualSpriteReady) return;
    gVisualSprite.setColorDepth(4);
    if (gVisualSprite.createSprite(kVisualSpriteW, kVisualSpriteH) != nullptr) {
        gVisualSprite.setPaletteColor(kPalOff, ext_colour::Off);
        gVisualSprite.setPaletteColor(kPalGrid, ext_colour::Grid);
        gVisualSprite.setPaletteColor(kPalDim, ext_colour::Dim);
        gVisualSprite.setPaletteColor(kPalMid, ext_colour::Mid);
        gVisualSprite.setPaletteColor(kPalMain, ext_colour::Main);
        gVisualSprite.setPaletteColor(kPalPeak, ext_colour::Peak);
        gVisualSprite.setPaletteColor(kPalBlack, ext_colour::Black);
        gVisualSpriteReady = true;
    }
}

void copyTruncated(char* dst, size_t cap, const char* src, size_t maxChars) {
    if (!dst || cap == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    const size_t limit = std::min(cap - 1, maxChars);
    const size_t len = std::strlen(src);
    if (len <= limit) {
        std::memcpy(dst, src, len);
        dst[len] = '\0';
    } else if (limit >= 2) {
        std::memcpy(dst, src, limit - 1);
        dst[limit - 1] = '~';
        dst[limit] = '\0';
    } else {
        dst[0] = '\0';
    }
}

void drawSpriteReticle(LGFX_Sprite& sp) {
    const int w = sp.width();
    const int h = sp.height();
    sp.drawFastHLine(3, 3, 6, kPalDim);
    sp.drawFastVLine(3, 3, 6, kPalDim);
    sp.drawFastHLine(w - 9, 3, 6, kPalDim);
    sp.drawFastVLine(w - 4, 3, 6, kPalDim);
    sp.drawFastHLine(3, h - 4, 6, kPalDim);
    sp.drawFastVLine(3, h - 9, 6, kPalDim);
    sp.drawFastHLine(w - 9, h - 4, 6, kPalDim);
    sp.drawFastVLine(w - 4, h - 9, 6, kPalDim);
}

void drawLocalAnalogueSprite(LovyanGFX& d) {
    if (!gVisualSpriteReady) return;

    int hr = 10;
    int mn = 10;
    int sc = 0;
    if (gClock.valid()) {
        extractTimeComponentsInTz(time(nullptr), gPrefs.localPosixTz, hr, mn, sc);
    }

    ProjectedClock3D proj{};
    projectAnalogueClock3D(hr, mn, sc,
                           gImu.pitchDeg, gImu.rollDeg, gImu.yawDeg,
                           gImu.swayX, gImu.swayY,
                           kVisualSpriteW / 2, kVisualSpriteH / 2 + 2, 46.0f, proj);

    gVisualSprite.fillScreen(kPalOff);
    drawSpriteReticle(gVisualSprite);

    for (size_t i = 0; i < proj.count; ++i) {
        const WireSegment& s = proj.segments[i];
        gVisualSprite.drawLine(s.a.x, s.a.y, s.b.x, s.b.y, static_cast<uint8_t>(s.tone));
    }
    gVisualSprite.fillCircle(proj.center.x, proj.center.y, 2, kPalPeak);

    gVisualSprite.setTextSize(1);
    gVisualSprite.setTextColor(kPalPeak, kPalOff);
    gVisualSprite.setCursor(6, 6);
    gVisualSprite.print("3D CLOCK");
    gVisualSprite.setTextColor(kPalMid, kPalOff);
    gVisualSprite.setCursor(kVisualSpriteW - 36, kVisualSpriteH - 12);
    gVisualSprite.print(gImu.available ? "ACCEL" : "FIXED");

    gVisualSprite.pushSprite(&d, kRightVisualX + 1, kRightVisualY + 1);
}

void drawWorldEarthSprite(LovyanGFX& d) {
    if (!gVisualSpriteReady) return;

    ProjectedEarth3D proj{};
    projectEarth3D(gEarthSpinDeg,
                   gImu.pitchDeg, gImu.rollDeg, gImu.yawDeg,
                   gImu.swayX, gImu.swayY,
                   kVisualSpriteW / 2, kVisualSpriteH / 2 + 2, 44.0f, proj);

    gVisualSprite.fillScreen(kPalOff);
    drawSpriteReticle(gVisualSprite);

    for (size_t i = 0; i < proj.count; ++i) {
        const WireSegment& s = proj.segments[i];
        gVisualSprite.drawLine(s.a.x, s.a.y, s.b.x, s.b.y, static_cast<uint8_t>(s.tone));
    }

    gVisualSprite.setTextSize(1);
    gVisualSprite.setTextColor(kPalPeak, kPalOff);
    gVisualSprite.setCursor(6, 6);
    gVisualSprite.print("3D EARTH");
    gVisualSprite.setTextColor(kPalMid, kPalOff);
    gVisualSprite.setCursor(kVisualSpriteW - 36, kVisualSpriteH - 12);
    gVisualSprite.print(gImu.available ? "ACCEL" : "FIXED");

    gVisualSprite.pushSprite(&d, kRightVisualX + 1, kRightVisualY + 1);
}

void drawStopwatchDialSprite(LovyanGFX& d, uint64_t elapsedMs) {
    if (!gVisualSpriteReady) return;

    const int cx = kVisualSpriteW / 2;
    const int cy = kVisualSpriteH / 2 + 8;
    constexpr int kRadius = 46;

    StopwatchDial2D dial{};
    computeStopwatchDial2D(elapsedMs, cx, cy, kRadius, dial);

    gVisualSprite.fillScreen(kPalOff);
    drawSpriteReticle(gVisualSprite);

    // Classic 2D flat line-drawing stopwatch top crown & side pushers.
    const int pressOffset = gStopwatch.running ? 2 : 0;
    const int crownTopY = cy - kRadius - 14 + pressOffset;
    gVisualSprite.drawRect(cx - 5, cy - kRadius - 8, 10, 8, kPalMain);
    gVisualSprite.drawRect(cx - 11, crownTopY, 22, 6, kPalPeak);
    // Angled side pusher nubs at +/- 34 deg.
    for (int side = -1; side <= 1; side += 2) {
        const float ang = static_cast<float>(side) * 0.59f;
        const int x0 = cx + static_cast<int>(std::lround((kRadius + 1) * std::sin(ang)));
        const int y0 = cy - static_cast<int>(std::lround((kRadius + 1) * std::cos(ang)));
        const int x1 = cx + static_cast<int>(std::lround((kRadius + 8) * std::sin(ang)));
        const int y1 = cy - static_cast<int>(std::lround((kRadius + 8) * std::cos(ang)));
        gVisualSprite.drawLine(x0, y0, x1, y1, kPalMid);
        gVisualSprite.fillCircle(x1, y1, 2, kPalMain);
    }

    // Outer & inner dial circles.
    gVisualSprite.drawCircle(cx, cy, kRadius, kPalMain);
    gVisualSprite.drawCircle(cx, cy, kRadius - 3, kPalMid);

    // 60-second dial ticks (12 major, 48 minor).
    for (int s = 0; s < 60; ++s) {
        const float ang = (2.0f * 3.14159265f * static_cast<float>(s)) / 60.0f;
        const bool cardinal = (s % 15 == 0);
        const bool major = (s % 5 == 0);
        const float rOut = static_cast<float>(kRadius - 4);
        const float rIn = cardinal ? (rOut - 8.0f) : (major ? (rOut - 5.0f) : (rOut - 2.0f));
        const int x0 = cx + static_cast<int>(std::lround(rIn * std::sin(ang)));
        const int y0 = cy - static_cast<int>(std::lround(rIn * std::cos(ang)));
        const int x1 = cx + static_cast<int>(std::lround(rOut * std::sin(ang)));
        const int y1 = cy - static_cast<int>(std::lround(rOut * std::cos(ang)));
        const uint8_t col = cardinal ? kPalPeak : (major ? kPalMain : kPalDim);
        gVisualSprite.drawLine(x0, y0, x1, y1, col);
    }

    // Minutes sub-dial (30-min chronometer register).
    gVisualSprite.drawCircle(dial.subCenter.x, dial.subCenter.y, dial.subRadius, kPalMid);
    for (int m = 0; m < 12; ++m) {
        const float ang = (2.0f * 3.14159265f * static_cast<float>(m)) / 12.0f;
        const int tx = dial.subCenter.x + static_cast<int>(std::lround((dial.subRadius - 2) * std::sin(ang)));
        const int ty = dial.subCenter.y - static_cast<int>(std::lround((dial.subRadius - 2) * std::cos(ang)));
        gVisualSprite.drawPixel(tx, ty, (m % 3 == 0) ? kPalPeak : kPalDim);
    }
    gVisualSprite.drawLine(dial.subCenter.x, dial.subCenter.y,
                           dial.minTip.x, dial.minTip.y, kPalMain);
    gVisualSprite.fillCircle(dial.subCenter.x, dial.subCenter.y, 1, kPalPeak);

    // Sweeping seconds hand + counterweight tail.
    gVisualSprite.drawLine(dial.secTail.x, dial.secTail.y,
                           dial.secTip.x, dial.secTip.y, kPalPeak);
    gVisualSprite.fillCircle(cx, cy, 3, kPalPeak);
    gVisualSprite.drawPixel(cx, cy, kPalBlack);

    gVisualSprite.setTextSize(1);
    gVisualSprite.setTextColor(kPalMid, kPalOff);
    gVisualSprite.setCursor(6, kVisualSpriteH - 12);
    gVisualSprite.print("60S");
    gVisualSprite.setTextColor(gStopwatch.running ? kPalPeak : kPalDim, kPalOff);
    gVisualSprite.setCursor(kVisualSpriteW - 26, kVisualSpriteH - 12);
    gVisualSprite.print(gStopwatch.running ? "RUN" : "STP");

    gVisualSprite.pushSprite(&d, kLeftVisualX + 1, kLeftVisualY + 1);
}

void drawTimerBlocks(LovyanGFX& d, int filledBlocks, bool forceAll) {
    constexpr int kBlockW = 24;
    constexpr int kBlockH = 12;
    constexpr int kGapX = 5;
    constexpr int kGapY = 5;
    constexpr int kGridW = kTimerBlockCols * kBlockW + (kTimerBlockCols - 1) * kGapX;  // 285 px
    constexpr int kOriginX = (320 - kGridW) / 2;                                        // 17 px
    constexpr int kOriginY = 112;

    const int clamped = std::max(0, std::min(kTimerTotalBlocks, filledBlocks));
    if (!forceAll && clamped == gPrevTimerBlocks) {
        return;
    }

    for (int i = 0; i < kTimerTotalBlocks; ++i) {
        const bool wasFilled = (i < gPrevTimerBlocks);
        const bool nowFilled = (i < clamped);
        const bool wasLead = (gPrevTimerBlocks > 0 && i == gPrevTimerBlocks - 1);
        const bool nowLead = (clamped > 0 && i == clamped - 1);
        if (!forceAll && wasFilled == nowFilled && wasLead == nowLead) {
            continue;
        }
        const int col = i % kTimerBlockCols;
        const int row = i / kTimerBlockCols;
        const int x = kOriginX + col * (kBlockW + kGapX);
        const int y = kOriginY + row * (kBlockH + kGapY);

        if (nowFilled) {
            const uint16_t fill = (nowLead && gTimer.running) ? ext_colour::Peak : ext_colour::Main;
            d.fillRect(x, y, kBlockW, kBlockH, fill);
            d.drawRect(x, y, kBlockW, kBlockH, ext_colour::Peak);
        } else {
            d.fillRect(x, y, kBlockW, kBlockH, ext_colour::Off);
            d.drawRect(x, y, kBlockW, kBlockH, ext_colour::Grid);
        }
    }

    d.setTextSize(1);
    d.setTextColor(ext_colour::Mid, ext_colour::Off);
    d.setCursor(220, 97);
    d.printf("%2d/%2d BLOCKS", clamped, kTimerTotalBlocks);
    gPrevTimerBlocks = clamped;
}

const char* tabName(ClockTab tab) {
    switch (tab) {
        case ClockTab::Local: return "LOCAL";
        case ClockTab::World: return "WORLD";
        case ClockTab::Stopwatch: return "STOPW";
        case ClockTab::Timer: return "TIMER";
        case ClockTab::Alarm: return "ALARM";
        default: return "CLOCK";
    }
}

bool anyAlertRinging() {
    return gAlarmRt.ringing || gTimer.ringing;
}

void stopAllAlerts() {
    stopAlarm(gAlarmRt);
    gTimer.stopRinging();
    gSpeakerTestUntilMs = 0;
    M5Cardputer.Speaker.stop();
    gInternalNeedsRedraw = true;
    gExternalNeedsRedraw = true;
}

void updateSpeakerEngine(uint32_t nowMs) {
    const bool testActive = gSpeakerTestUntilMs > 0 && nowMs < gSpeakerTestUntilMs;
    if (!anyAlertRinging() && !testActive) {
        if (gSpeakerTestUntilMs != 0) {
            gSpeakerTestUntilMs = 0;
            M5Cardputer.Speaker.stop();
        }
        return;
    }
    if (nowMs - gSpeakerStepMs < 170) return;
    gSpeakerStepMs = nowMs;
    M5Cardputer.Speaker.setVolume(gPrefs.alarm.volume);

    static constexpr float kPattern[] = {2400.0f, 1850.0f, 2650.0f, 0.0f, 2400.0f, 2650.0f, 0.0f, 0.0f};
    const float freq = kPattern[gSpeakerStep % 8];
    ++gSpeakerStep;
    if (freq > 0.0f) M5Cardputer.Speaker.tone(freq, 140);
    else M5Cardputer.Speaker.stop();
}

void beginManualTimeEditor() {
    if (gClock.valid()) {
        const time_t now = time(nullptr);
        std::tm tmNow{};
        localtime_r(&now, &tmNow);
        gManualYear = tmNow.tm_year + 1900;
        gManualMonth = tmNow.tm_mon + 1;
        gManualDay = tmNow.tm_mday;
        gManualHour = tmNow.tm_hour;
        gManualMinute = tmNow.tm_min;
    }
    gManualField = 0;
    gEditingManualTime = true;
}

void drawInternalDynamicValues(LovyanGFX& d) {
    char timeStr[24] = "--:--:--";
    char dateStr[32] = "TIME UNSET";
    char abbrStr[12] = "";
    if (gClock.valid()) {
        formatTimeInTz(time(nullptr), gPrefs.localPosixTz, gPrefs.use24Hour,
                       timeStr, sizeof(timeStr), dateStr, sizeof(dateStr),
                       abbrStr, sizeof(abbrStr));
    }

    d.setTextSize(2);
    d.setTextColor(gClock.valid() ? int_colour::Peak : int_colour::Mid, int_colour::Off);
    d.setCursor(10, anyAlertRinging() ? 52 : 34);
    d.printf("%-11s", timeStr);

    char dateLine[40] = {0};
    std::snprintf(dateLine, sizeof(dateLine), "%s %s", dateStr, abbrStr);
    d.setTextSize(1);
    d.setTextColor(int_colour::Mid, int_colour::Off);
    d.setCursor(10, anyAlertRinging() ? 76 : 62);
    d.printf("%-32s", dateLine);

    const uint64_t nowMs = millis();
    char swBuf[20], tmBuf[20], swField[24], tmField[24];
    formatStopwatchMs(gStopwatch.elapsedMs(nowMs), swBuf, sizeof(swBuf));
    formatTimerMs(gTimer.remainingMs, tmBuf, sizeof(tmBuf));
    std::snprintf(swField, sizeof(swField), "SW:%s%s", swBuf, gStopwatch.running ? "*" : "");
    std::snprintf(tmField, sizeof(tmField), "TMR:%s%s", tmBuf, gTimer.running ? "*" : "");
    d.setTextColor(int_colour::Main, int_colour::Off);
    d.setCursor(10, 92);
    d.printf("%-16s", swField);
    d.setCursor(132, 92);
    d.printf("%-14s", tmField);
}

void drawInternal() {
    auto& d = gDisplay.internal();
    d.startWrite();
    if (gInternalNeedsRedraw) {
        d.fillScreen(int_colour::Off);

        const bool intFocus = gDisplay.activeTarget() == DisplayTarget::Internal;
        d.drawRect(0, 0, d.width(), d.height(), intFocus ? int_colour::Peak : int_colour::Grid);

        d.setTextSize(1);
        d.setTextColor(int_colour::Main, int_colour::Off);
        d.setCursor(6, 5);
        d.printf("CLOCK / %s", tabName(gActiveTab));
        d.setTextColor(int_colour::Mid, int_colour::Off);
        d.setCursor(148, 5);
        d.printf("[%s] %s", gClock.sourceLabel(), gNetwork.connected() ? "WF" : "--");
        d.drawFastHLine(1, 16, d.width() - 2, int_colour::Mid);

        if (anyAlertRinging()) {
            d.fillRect(4, 22, d.width() - 8, 22, int_colour::Peak);
            d.setTextColor(int_colour::Black, int_colour::Peak);
            d.setCursor(10, 29);
            d.print(gAlarmRt.ringing ? "[!!] ALARM  SPACE:STOP  Z:SNOOZE"
                                     : "[!!] TIMER DONE   SPACE:STOP");
        }

        d.setTextSize(1);
        d.setTextColor(gPrefs.alarm.enabled ? int_colour::Peak : int_colour::Mid, int_colour::Off);
        d.setCursor(10, 106);
        d.printf("ALM:%02u:%02u [%s]", gPrefs.alarm.hour, gPrefs.alarm.minute,
                 gPrefs.alarm.enabled ? alarmRepeatLabel(gPrefs.alarm.repeat) : "OFF");

        char castBuf[24] = "CAST:OFF";
        if (gRemoteCast.running()) {
            char rawUrl[32] = {0};
            std::snprintf(rawUrl, sizeof(rawUrl), "http://%s", gNetwork.ipAddress().c_str());
            copyTruncated(castBuf, sizeof(castBuf), rawUrl, 21);
        }
        d.setTextColor(gRemoteCast.running()
                           ? (gRemoteCast.clientCount() > 0 ? int_colour::Peak : int_colour::Main)
                           : int_colour::Mid,
                       int_colour::Off);
        d.setCursor(108, 106);
        d.printf("%-21s", castBuf);

        d.drawFastHLine(1, 118, d.width() - 2, int_colour::Grid);
        d.setTextColor(int_colour::Mid, int_colour::Off);
        d.setCursor(6, 123);
        d.print(gFullScreen ? ",/:TAB  X:EXIT FULL  Q:LAUNCHER"
                            : ",/:TAB  X:FULL  Q/ESC:LAUNCHER");
    }
    drawInternalDynamicValues(d);
    d.endWrite();
    gInternalNeedsRedraw = false;
    gInternalTickRedraw = false;
}

void drawExternalTabs(LovyanGFX& d) {
    d.fillScreen(ext_colour::Off);
    const bool extFocus = gDisplay.activeTarget() == DisplayTarget::External;
    d.drawRect(0, 0, d.width(), d.height(), extFocus ? ext_colour::Peak : ext_colour::Grid);

    const int tabW = 62;
    for (size_t i = 0; i < kTabCount; ++i) {
        const int x = 5 + static_cast<int>(i) * tabW;
        const bool active = static_cast<size_t>(gActiveTab) == i;
        if (active) {
            d.fillRect(x, 4, tabW - 2, 15, ext_colour::Main);
            d.setTextColor(ext_colour::Black, ext_colour::Main);
        } else {
            d.drawRect(x, 4, tabW - 2, 15, ext_colour::Grid);
            d.setTextColor(ext_colour::Mid, ext_colour::Off);
        }
        d.setTextSize(1);
        d.setCursor(x + 8, 8);
        d.print(tabName(static_cast<ClockTab>(i)));
    }
    d.drawFastHLine(1, 22, d.width() - 2, ext_colour::Mid);
}

void drawExternalFooter(LovyanGFX& d, const char* text) {
    d.drawFastHLine(1, 222, d.width() - 2, ext_colour::Mid);
    d.fillRect(1, 223, d.width() - 2, 16, ext_colour::Off);
    d.setTextSize(1);
    d.setTextColor(ext_colour::Main, ext_colour::Off);
    d.setCursor(8, 228);
    d.print(text);
}

void drawLocalTab(LovyanGFX& d) {
    if (gSelectingLocalTz) {
        d.setTextSize(1);
        d.setTextColor(ext_colour::Peak, ext_colour::Off);
        d.setCursor(12, 28);
        d.print("SELECT LOCAL TIMEZONE (OFFLINE POSIX TZ)");
        constexpr size_t kRows = 10;
        const size_t total = localTimezonePresetCount();
        if (gTzSelection < gTzScroll) gTzScroll = gTzSelection;
        else if (gTzSelection >= gTzScroll + kRows) gTzScroll = gTzSelection - kRows + 1;

        for (size_t r = 0; r < kRows; ++r) {
            const size_t idx = gTzScroll + r;
            if (idx >= total) break;
            const TimezonePreset* p = localTimezonePresetAt(idx);
            const int y = 46 + static_cast<int>(r) * 17;
            const bool sel = idx == gTzSelection;
            if (sel) d.fillRect(8, y - 2, 304, 15, ext_colour::Main);
            d.setTextColor(sel ? ext_colour::Black : ext_colour::Main,
                           sel ? ext_colour::Main : ext_colour::Off);
            d.setCursor(14, y);
            d.printf("%c %-34s", sel ? '>' : ' ', p->label);
        }
        drawExternalFooter(d, "UP/DN SEL  ENTER APPLY  ESC CANCEL");
        return;
    }

    if (gEditingManualTime) {
        d.setTextSize(1);
        d.setTextColor(ext_colour::Peak, ext_colour::Off);
        d.setCursor(14, 34);
        d.print("SET LOCAL DATE & TIME MANUALLY");

        const int vals[5] = {gManualYear, gManualMonth, gManualDay, gManualHour, gManualMinute};
        const char* labels[5] = {"YEAR", "MON", "DAY", "HR", "MIN"};
        for (int i = 0; i < 5; ++i) {
            const int x = 14 + i * 58;
            const bool sel = i == gManualField;
            d.drawRect(x, 64, 52, 42, sel ? ext_colour::Peak : ext_colour::Mid);
            d.setTextColor(ext_colour::Mid, ext_colour::Off);
            d.setCursor(x + 8, 70);
            d.print(labels[i]);
            d.setTextSize(2);
            d.setTextColor(sel ? ext_colour::Peak : ext_colour::Main, ext_colour::Off);
            d.setCursor(x + 4, 84);
            d.printf(i == 0 ? "%04d" : "%02d", vals[i]);
            d.setTextSize(1);
        }
        d.setTextColor(ext_colour::Mid, ext_colour::Off);
        d.setCursor(14, 128);
        d.print("LEFT/RIGHT FIELD   UP/DOWN ADJUST");
        drawExternalFooter(d, "ENTER SAVE  ESC CANCEL");
        return;
    }

    char timeStr[24] = "--:--:--";
    char dateStr[32] = "CLOCK UNSET";
    char abbrStr[12] = "";
    if (gClock.valid()) {
        formatTimeInTz(time(nullptr), gPrefs.localPosixTz, gPrefs.use24Hour,
                       timeStr, sizeof(timeStr), dateStr, sizeof(dateStr),
                       abbrStr, sizeof(abbrStr));
    }

    d.setTextSize(1);
    d.setTextColor(gClock.valid() ? ext_colour::Main : ext_colour::Peak, ext_colour::Off);
    d.setCursor(10, 27);
    d.printf("STATUS:[%s] %s", gClock.sourceLabel(), gPrefs.use24Hour ? "24H" : "12H");

    d.drawRect(8, 40, 172, 46, ext_colour::Mid);
    d.setTextSize(2);
    d.setTextColor(gClock.valid() ? ext_colour::Peak : ext_colour::Mid, ext_colour::Off);
    d.setCursor(14, 55);
    d.print(timeStr);

    d.setTextSize(1);
    d.setTextColor(ext_colour::Main, ext_colour::Off);
    d.setCursor(10, 96);
    char dateLine[30] = {0};
    std::snprintf(dateLine, sizeof(dateLine), "%s (%s)", dateStr, abbrStr[0] ? abbrStr : "--");
    char shortDate[29] = {0};
    copyTruncated(shortDate, sizeof(shortDate), dateLine, 28);
    d.print(shortDate);

    char shortZone[24] = {0};
    copyTruncated(shortZone, sizeof(shortZone), gPrefs.localTzLabel, 22);
    d.setTextColor(ext_colour::Mid, ext_colour::Off);
    d.setCursor(10, 114);
    d.printf("ZONE:%s", shortZone);

    char shortWifi[24] = {0};
    copyTruncated(shortWifi, sizeof(shortWifi),
                  gNetwork.connected() ? gNetwork.connectedSsid() : "OFFLINE", 22);
    d.setCursor(10, 130);
    d.printf("WIFI:%s", shortWifi);

    d.setCursor(10, 152);
    d.printf("IMU :%s", gImu.available ? "BMI270 ACTIVE" : "NOT DETECTED");

    d.setCursor(10, 174);
    d.print("F:12/24H  T:TZ  M:SET");
    d.setCursor(10, 188);
    d.print("S:NTP SYNC  R:ZERO YAW");

    // Right pane: 3D wireframe analogue clock driven by accelerometer.
    d.drawRect(kRightVisualX, kRightVisualY, kVisualFrameW, kVisualFrameH, ext_colour::Mid);
    drawLocalAnalogueSprite(d);

    drawExternalFooter(d, ",/:TAB  F:FMT  T:TZ  M:SET  X:FULL");
}

void drawWorldTab(LovyanGFX& d) {
    if (gSearchingCity) {
        d.setTextSize(1);
        d.setTextColor(ext_colour::Peak, ext_colour::Off);
        d.setCursor(14, 32);
        d.print("SEARCH CITY (OPEN-METEO GEOCODING)");
        d.drawRect(14, 52, 292, 28, ext_colour::Mid);
        d.setTextColor(ext_colour::Main, ext_colour::Off);
        d.setCursor(22, 62);
        d.print(gSearchQuery);
        d.fillRect(22 + static_cast<int>(gSearchQueryLen) * 6, 61, 5, 9, ext_colour::Peak);
        d.setTextColor(ext_colour::Mid, ext_colour::Off);
        d.setCursor(14, 96);
        d.print("TYPE CITY NAME THEN PRESS ENTER");
        drawExternalFooter(d, "TYPE  ENTER SEARCH  DEL ERASE  ESC BACK");
        return;
    }

    if (gShowingSearchResults) {
        d.setTextSize(1);
        d.setTextColor(ext_colour::Peak, ext_colour::Off);
        d.setCursor(12, 28);
        d.printf("RESULTS: %s", gSearchStatus);

        if (gSearchResultCount == 0) {
            d.setTextColor(ext_colour::Main, ext_colour::Off);
            d.setCursor(16, 70);
            d.print("NO RESULTS FOUND OR NETWORK ERROR");
            drawExternalFooter(d, "A NEW SEARCH  ESC BACK");
            return;
        }

        for (size_t i = 0; i < gSearchResultCount && i < 8; ++i) {
            const int y = 44 + static_cast<int>(i) * 21;
            const bool sel = i == gSearchResultSelection;
            if (sel) d.fillRect(8, y - 2, 304, 19, ext_colour::Main);
            d.setTextColor(sel ? ext_colour::Black : ext_colour::Main,
                           sel ? ext_colour::Main : ext_colour::Off);
            d.setCursor(12, y);
            const SavedCity& c = gSearchResults[i];
            d.printf("%c %s, %s (%s)", sel ? '>' : ' ', c.name,
                     c.region[0] ? c.region : c.country, c.country);
            d.setCursor(24, y + 9);
            d.printf("%s %s", c.ianaTz, c.tzKnown ? "" : "[TZ UNKNOWN]");
        }
        drawExternalFooter(d, "UP/DN SEL  ENTER SAVE CITY  ESC BACK");
        return;
    }

    // Left pane: 2.5x world clock text for the selected city.
    // Right pane: 3D wireframe Earth driven by accelerometer.
    d.setTextSize(1);
    d.setTextColor(ext_colour::Mid, ext_colour::Off);
    d.setCursor(8, 26);
    if (gPrefs.cityCount == 0) {
        d.print("NO SAVED CITIES");
    } else {
        d.printf("CITY %u/%u  UP/DN:NEXT",
                 static_cast<unsigned>(gCitySelection + 1),
                 static_cast<unsigned>(gPrefs.cityCount));
    }

    if (gPrefs.cityCount > 0) {
        if (gCitySelection >= gPrefs.cityCount) gCitySelection = gPrefs.cityCount - 1;
        const SavedCity& c = gPrefs.cities[gCitySelection];
        const time_t nowUtc = time(nullptr);

        char tFull[24] = "--:--:--";
        char dFull[32] = "UNSET";
        char aBuf[12] = "--";
        if (gClock.valid() && c.tzKnown) {
            formatTimeInTz(nowUtc, c.posixTz, gPrefs.use24Hour,
                           tFull, sizeof(tFull), dFull, sizeof(dFull), aBuf, sizeof(aBuf));
        } else if (!c.tzKnown) {
            std::snprintf(tFull, sizeof(tFull), "NO TZ");
        }

        // Keep 2.5x text <= 11 chars wide (165 px) inside 176 px left pane.
        char shortCity[14] = {0};
        copyTruncated(shortCity, sizeof(shortCity), c.name, 11);

        char worldTime[12] = {0};
        if (gPrefs.use24Hour || std::strlen(tFull) <= 8) {
            copyTruncated(worldTime, sizeof(worldTime), tFull, 8);
        } else {
            // Convert "HH:MM:SS PM" -> "HH:MM PM" (8 chars) so it fits cleanly at 2.5x.
            std::snprintf(worldTime, sizeof(worldTime), "%.5s %s", tFull, tFull + 9);
        }

        char shortDate[14] = {0};
        copyTruncated(shortDate, sizeof(shortDate), dFull, 10);

        char shortTz[14] = {0};
        copyTruncated(shortTz, sizeof(shortTz), aBuf[0] ? aBuf : "--", 11);

        char shortCountry[14] = {0};
        copyTruncated(shortCountry, sizeof(shortCountry), c.country, 11);

        d.setTextSize(kWorldTextScale);
        d.setTextColor(ext_colour::Peak, ext_colour::Off);
        d.setCursor(8, 42);
        d.print(shortCity);

        d.drawRect(6, 68, 174, 30, ext_colour::Mid);
        d.setTextColor(ext_colour::Peak, ext_colour::Off);
        d.setCursor(12, 74);
        d.print(worldTime);

        d.setTextColor(ext_colour::Main, ext_colour::Off);
        d.setCursor(8, 106);
        d.print(shortDate);

        d.setTextColor(ext_colour::Mid, ext_colour::Off);
        d.setCursor(8, 136);
        d.print(shortTz);

        d.setCursor(8, 166);
        d.print(shortCountry);
    } else {
        d.setTextSize(kWorldTextScale);
        d.setTextColor(ext_colour::Main, ext_colour::Off);
        d.setCursor(8, 72);
        d.print("PRESS A");
        d.setCursor(8, 102);
        d.print("TO ADD");
    }

    d.setTextSize(1);
    d.setTextColor(ext_colour::Mid, ext_colour::Off);
    d.setCursor(8, 198);
    d.print("A:SEARCH  D:DEL  R:0YAW");

    d.drawRect(kRightVisualX, kRightVisualY, kVisualFrameW, kVisualFrameH, ext_colour::Mid);
    drawWorldEarthSprite(d);

    drawExternalFooter(d, "UP/DN CITY  A ADD  D DEL  R:0YAW");
}

void drawStopwatchTab(LovyanGFX& d) {
    const uint64_t elapsed = gStopwatch.elapsedMs(millis());
    char swBuf[24] = {0};
    formatStopwatchMs(elapsed, swBuf, sizeof(swBuf));

    // Left pane: flat 2D line-drawing mechanical stopwatch dial.
    d.setTextSize(1);
    d.setTextColor(ext_colour::Mid, ext_colour::Off);
    d.setCursor(8, 26);
    d.print("CHRONOMETER 2D");
    d.drawRect(kLeftVisualX, kLeftVisualY, kVisualFrameW, kVisualFrameH, ext_colour::Mid);
    drawStopwatchDialSprite(d, elapsed);

    // Right pane: digital display + laps.
    d.setTextSize(1);
    d.setTextColor(gStopwatch.running ? ext_colour::Peak : ext_colour::Main, ext_colour::Off);
    d.setCursor(142, 26);
    d.printf("STOPWATCH [%s]", gStopwatch.running ? "RUNNING" : "PAUSED");

    d.drawRect(142, 38, 170, 44, ext_colour::Mid);
    d.setTextSize(2);
    d.setTextColor(ext_colour::Peak, ext_colour::Off);
    d.setCursor(148, 52);
    d.print(swBuf);

    d.setTextSize(1);
    d.setTextColor(ext_colour::Mid, ext_colour::Off);
    d.setCursor(142, 92);
    d.printf("LAPS (%u/%u):", static_cast<unsigned>(gStopwatch.lapCount),
             static_cast<unsigned>(kMaxStopwatchLaps));

    const size_t start = gStopwatch.lapCount > 6 ? gStopwatch.lapCount - 6 : 0;
    for (size_t i = start; i < gStopwatch.lapCount; ++i) {
        char lapBuf[24] = {0};
        formatStopwatchMs(gStopwatch.lapsMs[i], lapBuf, sizeof(lapBuf));
        const int y = 106 + static_cast<int>(i - start) * 16;
        d.setTextColor(ext_colour::Main, ext_colour::Off);
        d.setCursor(144, y);
        d.printf("L%u", static_cast<unsigned>(i + 1));
        d.setCursor(172, y);
        d.print(lapBuf);
    }

    drawExternalFooter(d, "SPACE/ENT START/PAUSE  L LAP  R RESET");
}

void drawTimerTab(LovyanGFX& d) {
    char tmBuf[24] = {0};
    formatTimerMs(gTimer.remainingMs, tmBuf, sizeof(tmBuf));

    d.setTextSize(1);
    d.setTextColor(gTimer.ringing ? ext_colour::Peak : ext_colour::Main, ext_colour::Off);
    d.setCursor(14, 27);
    d.printf("COUNTDOWN TIMER   [%s]",
             gTimer.ringing ? "RINGING!" : (gTimer.running ? "RUNNING" : "READY"));

    if (gEditingTimer) {
        const uint32_t vals[3] = {gTimer.setHours, gTimer.setMinutes, gTimer.setSeconds};
        const char* lbls[3] = {"HOURS", "MINS", "SECS"};
        for (int i = 0; i < 3; ++i) {
            const int x = 22 + i * 96;
            const bool sel = i == gTimerField;
            d.drawRect(x, 54, 84, 54, sel ? ext_colour::Peak : ext_colour::Mid);
            d.setTextColor(ext_colour::Mid, ext_colour::Off);
            d.setCursor(x + 20, 62);
            d.print(lbls[i]);
            d.setTextSize(3);
            d.setTextColor(sel ? ext_colour::Peak : ext_colour::Main, ext_colour::Off);
            d.setCursor(x + 22, 78);
            d.printf("%02lu", static_cast<unsigned long>(vals[i]));
            d.setTextSize(1);
        }
        d.setTextColor(ext_colour::Mid, ext_colour::Off);
        d.setCursor(14, 126);
        d.print("LEFT/RIGHT FIELD  UP/DOWN ADJUST  ENT OK");
        drawExternalFooter(d, "ENTER DONE  ESC CANCEL");
        return;
    }

    d.drawRect(12, 40, 296, 48, gTimer.ringing ? ext_colour::Peak : ext_colour::Mid);
    d.setTextSize(3);
    d.setTextColor(ext_colour::Peak, ext_colour::Off);
    d.setCursor(88, 53);
    d.print(tmBuf);

    d.setTextSize(1);
    d.setTextColor(ext_colour::Mid, ext_colour::Off);
    d.setCursor(17, 97);
    d.printf("SET: %02lu:%02lu:%02lu",
             static_cast<unsigned long>(gTimer.setHours),
             static_cast<unsigned long>(gTimer.setMinutes),
             static_cast<unsigned long>(gTimer.setSeconds));

    // 50 proportional countdown blocks underneath the timer (5 rows x 10 cols).
    const int filledBlocks =
        computeTimerFilledBlocks(gTimer.remainingMs, gTimer.configuredTotalMs());
    gPrevTimerBlocks = -1;
    drawTimerBlocks(d, filledBlocks, true);

    drawExternalFooter(d, "SPACE/ENT RUN/STOP  E EDIT  R RESET");
}

void drawAlarmTab(LovyanGFX& d) {
    d.setTextSize(1);
    d.setTextColor(gAlarmRt.ringing ? ext_colour::Peak : ext_colour::Main, ext_colour::Off);
    d.setCursor(14, 30);
    d.printf("SPEAKER ALARM   [%s]",
             gAlarmRt.ringing ? "RINGING!" : (gPrefs.alarm.enabled ? "ARMED" : "OFF"));

    if (gEditingAlarm) {
        const uint8_t vals[2] = {gPrefs.alarm.hour, gPrefs.alarm.minute};
        const char* lbls[2] = {"HOUR", "MIN"};
        for (int i = 0; i < 2; ++i) {
            const int x = 58 + i * 108;
            const bool sel = i == gAlarmField;
            d.drawRect(x, 54, 92, 54, sel ? ext_colour::Peak : ext_colour::Mid);
            d.setTextColor(ext_colour::Mid, ext_colour::Off);
            d.setCursor(x + 28, 62);
            d.print(lbls[i]);
            d.setTextSize(3);
            d.setTextColor(sel ? ext_colour::Peak : ext_colour::Main, ext_colour::Off);
            d.setCursor(x + 24, 78);
            d.printf("%02u", vals[i]);
            d.setTextSize(1);
        }
        drawExternalFooter(d, "LEFT/RIGHT FIELD  UP/DOWN ADJ  ENT SAVE");
        return;
    }

    d.drawRect(12, 48, 296, 54, gPrefs.alarm.enabled ? ext_colour::Peak : ext_colour::Mid);
    d.setTextSize(3);
    d.setTextColor(gPrefs.alarm.enabled ? ext_colour::Peak : ext_colour::Mid, ext_colour::Off);
    d.setCursor(92, 62);
    d.printf("%02u:%02u", gPrefs.alarm.hour, gPrefs.alarm.minute);

    d.setTextSize(1);
    d.setTextColor(ext_colour::Main, ext_colour::Off);
    d.setCursor(14, 114);
    d.printf("REPEAT: %-10s  VOL: %u%%", alarmRepeatLabel(gPrefs.alarm.repeat),
             static_cast<unsigned>((gPrefs.alarm.volume * 100U) / 255U));
    if (gAlarmRt.snoozeUntilEpoch > 0) {
        d.setTextColor(ext_colour::Peak, ext_colour::Off);
        d.setCursor(14, 132);
        d.printf("SNOOZED (%u MIN)", gPrefs.alarm.snoozeMinutes);
    }

    d.drawRect(12, 152, 296, 44, ext_colour::Grid);
    d.setTextColor(ext_colour::Mid, ext_colour::Off);
    d.setCursor(18, 160);
    d.print("LIMITATION: SOUNDS ONLY WHILE CLOCK APP");
    d.setCursor(18, 174);
    d.print("IS OPEN AND DEVICE IS AWAKE.");

    drawExternalFooter(d, "E ON/OFF  T TIME  M REP  +/- VOL  B TEST");
}

void drawCenteredText(LovyanGFX& d, const char* text, int y, uint8_t size,
                      uint16_t fg, uint16_t bg) {
    if (!text) return;
    d.setTextSize(size);
    d.setTextColor(fg, bg);
    const int textW = static_cast<int>(std::strlen(text)) * 6 * static_cast<int>(size);
    const int x = std::max(8, (d.width() - textW) / 2);
    d.setCursor(x, y);
    d.print(text);
}

void drawFullScreenDynamic(LovyanGFX& d, bool forceAll) {
    if (gActiveTab == ClockTab::Local) {
        char timeStr[24] = "--:--:--";
        char dateStr[32] = "CLOCK UNSET";
        char abbrStr[12] = "";
        if (gClock.valid()) {
            formatTimeInTz(time(nullptr), gPrefs.localPosixTz, gPrefs.use24Hour,
                           timeStr, sizeof(timeStr), dateStr, sizeof(dateStr),
                           abbrStr, sizeof(abbrStr));
        }
        const size_t len = std::strlen(timeStr);
        const uint8_t tSize = (len <= 8) ? 5 : 4;
        const int tY = (len <= 8) ? 74 : 78;
        d.fillRect(6, 70, d.width() - 12, 48, ext_colour::Off);
        drawCenteredText(d, timeStr, tY, tSize,
                         gClock.valid() ? ext_colour::Peak : ext_colour::Mid,
                         ext_colour::Off);

        char dateLine[48] = {0};
        std::snprintf(dateLine, sizeof(dateLine), "%s %s", dateStr, abbrStr[0] ? abbrStr : "");
        char shortDate[26] = {0};
        copyTruncated(shortDate, sizeof(shortDate), dateLine, 25);
        d.fillRect(6, 134, d.width() - 12, 20, ext_colour::Off);
        drawCenteredText(d, shortDate, 136, 2, ext_colour::Main, ext_colour::Off);

        if (forceAll) {
            char shortZone[48] = {0};
            copyTruncated(shortZone, sizeof(shortZone), gPrefs.localTzLabel, 46);
            drawCenteredText(d, shortZone, 168, 1, ext_colour::Mid, ext_colour::Off);
        }
    } else if (gActiveTab == ClockTab::World) {
        if (gPrefs.cityCount > 0) {
            if (gCitySelection >= gPrefs.cityCount) gCitySelection = gPrefs.cityCount - 1;
            const SavedCity& c = gPrefs.cities[gCitySelection];
            char tFull[24] = "--:--:--";
            char dFull[32] = "UNSET";
            char aBuf[12] = "--";
            if (gClock.valid() && c.tzKnown) {
                formatTimeInTz(time(nullptr), c.posixTz, gPrefs.use24Hour,
                               tFull, sizeof(tFull), dFull, sizeof(dFull),
                               aBuf, sizeof(aBuf));
            } else if (!c.tzKnown) {
                std::snprintf(tFull, sizeof(tFull), "NO TZ");
            }

            if (forceAll) {
                char shortCity[18] = {0};
                copyTruncated(shortCity, sizeof(shortCity), c.name, 16);
                drawCenteredText(d, shortCity, 36, 3, ext_colour::Main, ext_colour::Off);
            }

            const size_t len = std::strlen(tFull);
            const uint8_t tSize = (len <= 8) ? 5 : 4;
            const int tY = (len <= 8) ? 80 : 84;
            d.fillRect(6, 76, d.width() - 12, 48, ext_colour::Off);
            drawCenteredText(d, tFull, tY, tSize, ext_colour::Peak, ext_colour::Off);

            char dateLine[48] = {0};
            std::snprintf(dateLine, sizeof(dateLine), "%s %s", dFull, aBuf[0] ? aBuf : "");
            char shortDate[26] = {0};
            copyTruncated(shortDate, sizeof(shortDate), dateLine, 25);
            d.fillRect(6, 140, d.width() - 12, 20, ext_colour::Off);
            drawCenteredText(d, shortDate, 142, 2, ext_colour::Main, ext_colour::Off);

            if (forceAll) {
                char shortCountry[48] = {0};
                copyTruncated(shortCountry, sizeof(shortCountry), c.country, 46);
                drawCenteredText(d, shortCountry, 174, 1, ext_colour::Mid, ext_colour::Off);
            }
        } else if (forceAll) {
            drawCenteredText(d, "NO SAVED CITIES", 96, 2, ext_colour::Main, ext_colour::Off);
            drawCenteredText(d, "EXIT FULL SCREEN (X) AND PRESS A", 128, 1,
                             ext_colour::Mid, ext_colour::Off);
        }
    } else if (gActiveTab == ClockTab::Stopwatch) {
        const uint64_t elapsed = gStopwatch.elapsedMs(millis());
        char swBuf[24] = {0};
        formatStopwatchMs(elapsed, swBuf, sizeof(swBuf));
        d.fillRect(6, 60, d.width() - 12, 40, ext_colour::Off);
        drawCenteredText(d, swBuf, 64, 4, ext_colour::Peak, ext_colour::Off);

        if (forceAll) {
            const size_t start = gStopwatch.lapCount > 3 ? gStopwatch.lapCount - 3 : 0;
            for (size_t i = start; i < gStopwatch.lapCount; ++i) {
                char lapBuf[24] = {0};
                char rowBuf[36] = {0};
                formatStopwatchMs(gStopwatch.lapsMs[i], lapBuf, sizeof(lapBuf));
                std::snprintf(rowBuf, sizeof(rowBuf), "L%u  %s",
                              static_cast<unsigned>(i + 1), lapBuf);
                const int y = 122 + static_cast<int>(i - start) * 24;
                drawCenteredText(d, rowBuf, y, 2, ext_colour::Main, ext_colour::Off);
            }
        }
    } else if (gActiveTab == ClockTab::Timer) {
        char tmBuf[24] = {0};
        formatTimerMs(gTimer.remainingMs, tmBuf, sizeof(tmBuf));
        d.fillRect(6, 48, d.width() - 12, 38, ext_colour::Off);
        drawCenteredText(d, tmBuf, 52, 4, ext_colour::Peak, ext_colour::Off);

        const int filledBlocks =
            computeTimerFilledBlocks(gTimer.remainingMs, gTimer.configuredTotalMs());
        if (forceAll) gPrevTimerBlocks = -1;
        drawTimerBlocks(d, filledBlocks, forceAll);
    } else if (gActiveTab == ClockTab::Alarm && forceAll) {
        char almBuf[16] = {0};
        std::snprintf(almBuf, sizeof(almBuf), "%02u:%02u",
                      gPrefs.alarm.hour, gPrefs.alarm.minute);
        drawCenteredText(d, almBuf, 68, 5,
                         gPrefs.alarm.enabled ? ext_colour::Peak : ext_colour::Mid,
                         ext_colour::Off);
        char infoBuf[36] = {0};
        std::snprintf(infoBuf, sizeof(infoBuf), "%s  VOL %u%%",
                      alarmRepeatLabel(gPrefs.alarm.repeat),
                      static_cast<unsigned>((gPrefs.alarm.volume * 100U) / 255U));
        drawCenteredText(d, infoBuf, 136, 2, ext_colour::Main, ext_colour::Off);
        if (gAlarmRt.snoozeUntilEpoch > 0) {
            char snzBuf[28] = {0};
            std::snprintf(snzBuf, sizeof(snzBuf), "SNOOZED (%u MIN)",
                          gPrefs.alarm.snoozeMinutes);
            drawCenteredText(d, snzBuf, 168, 1, ext_colour::Peak, ext_colour::Off);
        }
    }
}

void drawFullScreenExternal(LovyanGFX& d) {
    d.fillScreen(ext_colour::Off);
    const bool extFocus = gDisplay.activeTarget() == DisplayTarget::External;
    d.drawRect(0, 0, d.width(), d.height(), extFocus ? ext_colour::Peak : ext_colour::Grid);

    if (anyAlertRinging()) {
        d.fillRect(8, 6, 304, 16, ext_colour::Peak);
        d.setTextSize(1);
        d.setTextColor(ext_colour::Black, ext_colour::Peak);
        d.setCursor(14, 10);
        d.print(gAlarmRt.ringing ? "[!!] ALARM RINGING  SPACE:STOP  Z:SNOOZE"
                                 : "[!!] TIMER DONE     SPACE/ENT:STOP");
    } else {
        d.setTextSize(1);
        d.setTextColor(ext_colour::Mid, ext_colour::Off);
        d.setCursor(10, 8);
        if (gActiveTab == ClockTab::Local) {
            d.printf("LOCAL [%s] %s", gClock.sourceLabel(), gPrefs.use24Hour ? "24H" : "12H");
        } else if (gActiveTab == ClockTab::World) {
            if (gPrefs.cityCount > 0) {
                d.printf("WORLD  CITY %u/%u", static_cast<unsigned>(gCitySelection + 1),
                         static_cast<unsigned>(gPrefs.cityCount));
            } else {
                d.print("WORLD");
            }
        } else if (gActiveTab == ClockTab::Stopwatch) {
            d.setTextColor(gStopwatch.running ? ext_colour::Peak : ext_colour::Mid, ext_colour::Off);
            d.printf("STOPWATCH [%s]", gStopwatch.running ? "RUN" : "PAUSED");
        } else if (gActiveTab == ClockTab::Timer) {
            d.setTextColor(gTimer.running ? ext_colour::Peak : ext_colour::Mid, ext_colour::Off);
            d.printf("TIMER [%s]", gTimer.running ? "RUN" : "READY");
        } else if (gActiveTab == ClockTab::Alarm) {
            d.setTextColor(gPrefs.alarm.enabled ? ext_colour::Peak : ext_colour::Mid, ext_colour::Off);
            d.printf("ALARM [%s]", gPrefs.alarm.enabled ? "ARMED" : "OFF");
        }
    }

    drawFullScreenDynamic(d, true);

    d.setTextSize(1);
    d.setTextColor(ext_colour::Dim, ext_colour::Off);
    d.setCursor(268, 224);
    d.print("X:EXIT");
}

void externalVisualRenderer(LovyanGFX& d, void*) {
    if (gFullScreen) return;
    if (gActiveTab == ClockTab::Local && !gSelectingLocalTz && !gEditingManualTime) {
        drawLocalAnalogueSprite(d);
    } else if (gActiveTab == ClockTab::World && !gSearchingCity && !gShowingSearchResults) {
        drawWorldEarthSprite(d);
    }
}

void externalTickRenderer(LovyanGFX& d, void*) {
    if (gFullScreen) {
        drawFullScreenDynamic(d, false);
        return;
    }
    if (gActiveTab == ClockTab::Local && !gSelectingLocalTz && !gEditingManualTime) {
        char timeStr[24] = "--:--:--";
        char dateStr[32] = "CLOCK UNSET";
        char abbrStr[12] = "";
        if (gClock.valid()) {
            formatTimeInTz(time(nullptr), gPrefs.localPosixTz, gPrefs.use24Hour,
                           timeStr, sizeof(timeStr), dateStr, sizeof(dateStr),
                           abbrStr, sizeof(abbrStr));
        }
        d.fillRect(10, 44, 168, 38, ext_colour::Off);
        d.setTextSize(2);
        d.setTextColor(gClock.valid() ? ext_colour::Peak : ext_colour::Mid, ext_colour::Off);
        d.setCursor(14, 55);
        d.print(timeStr);

        char dateLine[30] = {0};
        std::snprintf(dateLine, sizeof(dateLine), "%s (%s)", dateStr, abbrStr[0] ? abbrStr : "--");
        char shortDate[29] = {0};
        copyTruncated(shortDate, sizeof(shortDate), dateLine, 28);
        d.fillRect(10, 95, 172, 11, ext_colour::Off);
        d.setTextSize(1);
        d.setTextColor(ext_colour::Main, ext_colour::Off);
        d.setCursor(10, 96);
        d.print(shortDate);

        drawLocalAnalogueSprite(d);
    } else if (gActiveTab == ClockTab::World && !gSearchingCity && !gShowingSearchResults) {
        if (gPrefs.cityCount > 0) {
            if (gCitySelection >= gPrefs.cityCount) gCitySelection = gPrefs.cityCount - 1;
            const SavedCity& c = gPrefs.cities[gCitySelection];
            const time_t nowUtc = time(nullptr);

            char tFull[24] = "--:--:--";
            char dFull[32] = "UNSET";
            char aBuf[12] = "--";
            if (gClock.valid() && c.tzKnown) {
                formatTimeInTz(nowUtc, c.posixTz, gPrefs.use24Hour,
                               tFull, sizeof(tFull), dFull, sizeof(dFull), aBuf, sizeof(aBuf));
            } else if (!c.tzKnown) {
                std::snprintf(tFull, sizeof(tFull), "NO TZ");
            }

            char worldTime[12] = {0};
            if (gPrefs.use24Hour || std::strlen(tFull) <= 8) {
                copyTruncated(worldTime, sizeof(worldTime), tFull, 8);
            } else {
                std::snprintf(worldTime, sizeof(worldTime), "%.5s %s", tFull, tFull + 9);
            }
            char shortDate[14] = {0};
            copyTruncated(shortDate, sizeof(shortDate), dFull, 10);

            d.fillRect(8, 70, 170, 26, ext_colour::Off);
            d.setTextSize(kWorldTextScale);
            d.setTextColor(ext_colour::Peak, ext_colour::Off);
            d.setCursor(12, 74);
            d.print(worldTime);

            d.fillRect(8, 104, 172, 24, ext_colour::Off);
            d.setTextColor(ext_colour::Main, ext_colour::Off);
            d.setCursor(8, 106);
            d.print(shortDate);
            d.setTextSize(1);
        }
        drawWorldEarthSprite(d);
    } else if (gActiveTab == ClockTab::Stopwatch) {
        const uint64_t elapsed = gStopwatch.elapsedMs(millis());
        char swBuf[24] = {0};
        formatStopwatchMs(elapsed, swBuf, sizeof(swBuf));

        drawStopwatchDialSprite(d, elapsed);

        d.fillRect(144, 42, 166, 36, ext_colour::Off);
        d.setTextSize(2);
        d.setTextColor(ext_colour::Peak, ext_colour::Off);
        d.setCursor(148, 52);
        d.print(swBuf);
    } else if (gActiveTab == ClockTab::Timer && !gEditingTimer) {
        char tmBuf[24] = {0};
        formatTimerMs(gTimer.remainingMs, tmBuf, sizeof(tmBuf));
        d.setTextSize(3);
        d.setTextColor(ext_colour::Peak, ext_colour::Off);
        d.setCursor(88, 53);
        d.printf("%-8s", tmBuf);

        const int filledBlocks =
            computeTimerFilledBlocks(gTimer.remainingMs, gTimer.configuredTotalMs());
        drawTimerBlocks(d, filledBlocks, false);
    }
}

void externalRenderer(LovyanGFX& d, void*) {
    if (gFullScreen) {
        drawFullScreenExternal(d);
        return;
    }
    drawExternalTabs(d);
    if (anyAlertRinging()) {
        d.fillRect(8, 24, 304, 16, ext_colour::Peak);
        d.setTextColor(ext_colour::Black, ext_colour::Peak);
        d.setCursor(14, 28);
        d.print(gAlarmRt.ringing ? "[!!] ALARM RINGING  SPACE:STOP  Z:SNOOZE"
                                 : "[!!] TIMER DONE     SPACE/ENT:STOP");
    }
    switch (gActiveTab) {
        case ClockTab::Local: drawLocalTab(d); break;
        case ClockTab::World: drawWorldTab(d); break;
        case ClockTab::Stopwatch: drawStopwatchTab(d); break;
        case ClockTab::Timer: drawTimerTab(d); break;
        case ClockTab::Alarm: drawAlarmTab(d); break;
    }
}

void drawExternal() {
    if (gDisplay.isExternalReady()) {
        if (gExternalNeedsRedraw) {
            gDisplay.renderExternal(externalRenderer, nullptr);
        } else if (gExternalTickRedraw) {
            gDisplay.renderExternal(externalTickRenderer, nullptr);
        } else if (gExternalVisualRedraw) {
            gDisplay.renderExternal(externalVisualRenderer, nullptr);
        }
    }
    gExternalNeedsRedraw = false;
    gExternalTickRedraw = false;
    gExternalVisualRedraw = false;
}

bool isTextOrModalInputActive() {
    return gSearchingCity || gShowingSearchResults || gSelectingLocalTz ||
           gEditingManualTime || gEditingTimer || gEditingAlarm;
}

void handleModalInput(const KeyEvent& ev) {
    if (gSearchingCity) {
        if (ev.action == KeyAction::Esc) gSearchingCity = false;
        else if (ev.action == KeyAction::Back && gSearchQueryLen > 0) gSearchQuery[--gSearchQueryLen] = '\0';
        else if (ev.action == KeyAction::Enter) {
            gSearchingCity = false;
            gShowingSearchResults = true;
            gSearchResultSelection = 0;
            if (!gNetwork.connected()) {
                gSearchResultCount = 0;
                std::snprintf(gSearchStatus, sizeof(gSearchStatus), "OFFLINE: CONNECT WIFI FIRST");
            } else {
                gSearchResultCount = fetchOpenMeteoCities(
                    gSearchQuery, gSearchResults, kMaxSearchResults,
                    gSearchStatus, sizeof(gSearchStatus));
            }
        } else if (ev.action == KeyAction::Char && ev.ch >= 32 && ev.ch <= 126 &&
                   gSearchQueryLen + 1 < sizeof(gSearchQuery)) {
            gSearchQuery[gSearchQueryLen++] = ev.ch;
            gSearchQuery[gSearchQueryLen] = '\0';
        }
        return;
    }

    if (gShowingSearchResults) {
        const bool up = ev.action == KeyAction::Up || (ev.action == KeyAction::Char && ev.ch == ';');
        const bool dn = ev.action == KeyAction::Down || (ev.action == KeyAction::Char && ev.ch == '.');
        if (ev.action == KeyAction::Esc || ev.action == KeyAction::Back) gShowingSearchResults = false;
        else if (up && gSearchResultCount > 0) gSearchResultSelection = gSearchResultSelection == 0 ? gSearchResultCount - 1 : gSearchResultSelection - 1;
        else if (dn && gSearchResultCount > 0) gSearchResultSelection = (gSearchResultSelection + 1) % gSearchResultCount;
        else if (ev.action == KeyAction::Enter && gSearchResultCount > 0) {
            if (gPrefs.cityCount < kMaxSavedCities) {
                gPrefs.cities[gPrefs.cityCount++] = gSearchResults[gSearchResultSelection];
                gCitySelection = gPrefs.cityCount - 1;
                saveClockAppPrefs(gPrefs);
            }
            gShowingSearchResults = false;
        } else if (ev.action == KeyAction::Char && (ev.ch == 'a' || ev.ch == 'A')) {
            gShowingSearchResults = false;
            gSearchingCity = true;
        }
        return;
    }

    if (gSelectingLocalTz) {
        const size_t total = localTimezonePresetCount();
        const bool up = ev.action == KeyAction::Up || (ev.action == KeyAction::Char && ev.ch == ';');
        const bool dn = ev.action == KeyAction::Down || (ev.action == KeyAction::Char && ev.ch == '.');
        if (ev.action == KeyAction::Esc || ev.action == KeyAction::Back) gSelectingLocalTz = false;
        else if (up && total > 0) gTzSelection = gTzSelection == 0 ? total - 1 : gTzSelection - 1;
        else if (dn && total > 0) gTzSelection = (gTzSelection + 1) % total;
        else if (ev.action == KeyAction::Enter) {
            const TimezonePreset* p = localTimezonePresetAt(gTzSelection);
            if (p) {
                std::strncpy(gPrefs.localPosixTz, p->posix, sizeof(gPrefs.localPosixTz) - 1);
                std::strncpy(gPrefs.localTzLabel, p->label, sizeof(gPrefs.localTzLabel) - 1);
                gClock.setTimezone(p->posix);
                saveClockAppPrefs(gPrefs);
            }
            gSelectingLocalTz = false;
        }
        return;
    }

    if (gEditingManualTime) {
        const bool up = ev.action == KeyAction::Up || (ev.action == KeyAction::Char && ev.ch == ';');
        const bool dn = ev.action == KeyAction::Down || (ev.action == KeyAction::Char && ev.ch == '.');
        const bool lt = ev.action == KeyAction::Left || (ev.action == KeyAction::Char && ev.ch == ',');
        const bool rt = ev.action == KeyAction::Right || (ev.action == KeyAction::Char && ev.ch == '/');
        if (ev.action == KeyAction::Esc) gEditingManualTime = false;
        else if (lt) gManualField = (gManualField + 4) % 5;
        else if (rt) gManualField = (gManualField + 1) % 5;
        else if (up || dn) {
            const int delta = up ? 1 : -1;
            if (gManualField == 0) gManualYear = std::max(2024, std::min(2099, gManualYear + delta));
            else if (gManualField == 1) gManualMonth = ((gManualMonth - 1 + delta + 12) % 12) + 1;
            else if (gManualField == 2) gManualDay = ((gManualDay - 1 + delta + 31) % 31) + 1;
            else if (gManualField == 3) gManualHour = (gManualHour + delta + 24) % 24;
            else if (gManualField == 4) gManualMinute = (gManualMinute + delta + 60) % 60;
        } else if (ev.action == KeyAction::Enter) {
            std::tm tmSet{};
            tmSet.tm_year = gManualYear - 1900;
            tmSet.tm_mon = gManualMonth - 1;
            tmSet.tm_mday = gManualDay;
            tmSet.tm_hour = gManualHour;
            tmSet.tm_min = gManualMinute;
            tmSet.tm_isdst = -1;
            gClock.setManual(tmSet);
            gEditingManualTime = false;
        }
        return;
    }

    if (gEditingTimer) {
        const bool up = ev.action == KeyAction::Up || (ev.action == KeyAction::Char && ev.ch == ';');
        const bool dn = ev.action == KeyAction::Down || (ev.action == KeyAction::Char && ev.ch == '.');
        const bool lt = ev.action == KeyAction::Left || (ev.action == KeyAction::Char && ev.ch == ',');
        const bool rt = ev.action == KeyAction::Right || (ev.action == KeyAction::Char && ev.ch == '/');
        if (ev.action == KeyAction::Esc || ev.action == KeyAction::Enter) gEditingTimer = false;
        else if (lt) gTimerField = (gTimerField + 2) % 3;
        else if (rt) gTimerField = (gTimerField + 1) % 3;
        else if (up || dn) {
            const int delta = up ? 1 : -1;
            uint32_t h = gTimer.setHours, m = gTimer.setMinutes, s = gTimer.setSeconds;
            if (gTimerField == 0) h = (h + delta + 100) % 100;
            else if (gTimerField == 1) m = (m + delta + 60) % 60;
            else s = (s + delta + 60) % 60;
            gTimer.setDuration(h, m, s);
        }
        return;
    }

    if (gEditingAlarm) {
        const bool up = ev.action == KeyAction::Up || (ev.action == KeyAction::Char && ev.ch == ';');
        const bool dn = ev.action == KeyAction::Down || (ev.action == KeyAction::Char && ev.ch == '.');
        const bool lt = ev.action == KeyAction::Left || (ev.action == KeyAction::Char && ev.ch == ',');
        const bool rt = ev.action == KeyAction::Right || (ev.action == KeyAction::Char && ev.ch == '/');
        if (ev.action == KeyAction::Esc) gEditingAlarm = false;
        else if (lt || rt) gAlarmField = 1 - gAlarmField;
        else if (up || dn) {
            const int delta = up ? 1 : -1;
            if (gAlarmField == 0) gPrefs.alarm.hour = static_cast<uint8_t>((gPrefs.alarm.hour + delta + 24) % 24);
            else gPrefs.alarm.minute = static_cast<uint8_t>((gPrefs.alarm.minute + delta + 60) % 60);
        } else if (ev.action == KeyAction::Enter) {
            gPrefs.alarm.enabled = true;
            saveClockAppPrefs(gPrefs);
            gEditingAlarm = false;
        }
    }
}

void handleKeyEvent(const KeyEvent& ev) {
    if (ev.action == KeyAction::Tab) {
        gDisplay.toggleActiveTarget();
        gInternalNeedsRedraw = true;
        gExternalNeedsRedraw = true;
        return;
    }

    if (anyAlertRinging()) {
        if ((ev.action == KeyAction::Char && (ev.ch == ' ' || ev.ch == 's' || ev.ch == 'S')) ||
            ev.action == KeyAction::Enter) {
            stopAllAlerts();
            return;
        }
        if (gAlarmRt.ringing && ev.action == KeyAction::Char && (ev.ch == 'z' || ev.ch == 'Z')) {
            snoozeAlarm(gPrefs.alarm, gAlarmRt, time(nullptr));
            M5Cardputer.Speaker.stop();
            gInternalNeedsRedraw = true;
            gExternalNeedsRedraw = true;
            return;
        }
    }

    if (isTextOrModalInputActive()) {
        handleModalInput(ev);
        gInternalNeedsRedraw = true;
        gExternalNeedsRedraw = true;
        return;
    }

    if (ev.action == KeyAction::Char &&
        (ev.ch == 'x' || ev.ch == 'X' || ev.ch == 'v' || ev.ch == 'V')) {
        gFullScreen = !gFullScreen;
        gInternalNeedsRedraw = true;
        gExternalNeedsRedraw = true;
        return;
    }

    if (gFullScreen && ev.action == KeyAction::Esc) {
        gFullScreen = false;
        gInternalNeedsRedraw = true;
        gExternalNeedsRedraw = true;
        return;
    }

    if (ev.action == KeyAction::Esc ||
        (ev.action == KeyAction::Char && (ev.ch == 'q' || ev.ch == 'Q'))) {
        stopAllAlerts();
        gRemoteCast.stop();
        AppLifecycle::returnToLauncher();
    }

    const bool tabLeft = ev.action == KeyAction::Left || (ev.action == KeyAction::Char && ev.ch == ',');
    const bool tabRight = ev.action == KeyAction::Right || (ev.action == KeyAction::Char && ev.ch == '/');
    if (tabLeft) {
        gActiveTab = static_cast<ClockTab>((static_cast<size_t>(gActiveTab) + kTabCount - 1) % kTabCount);
        gInternalNeedsRedraw = true;
        gExternalNeedsRedraw = true;
        return;
    }
    if (tabRight) {
        gActiveTab = static_cast<ClockTab>((static_cast<size_t>(gActiveTab) + 1) % kTabCount);
        gInternalNeedsRedraw = true;
        gExternalNeedsRedraw = true;
        return;
    }
    if (ev.action == KeyAction::Char && ev.ch >= '1' && ev.ch <= '5') {
        gActiveTab = static_cast<ClockTab>(ev.ch - '1');
        gInternalNeedsRedraw = true;
        gExternalNeedsRedraw = true;
        return;
    }

    if (gActiveTab == ClockTab::Local && ev.action == KeyAction::Char) {
        if (ev.ch == 'f' || ev.ch == 'F') {
            gPrefs.use24Hour = !gPrefs.use24Hour;
            saveClockAppPrefs(gPrefs);
        } else if (ev.ch == 't' || ev.ch == 'T') {
            gFullScreen = false;
            gSelectingLocalTz = true;
            gTzSelection = 0;
            gTzScroll = 0;
        } else if (ev.ch == 'm' || ev.ch == 'M') {
            gFullScreen = false;
            beginManualTimeEditor();
        } else if ((ev.ch == 's' || ev.ch == 'S') && gNetwork.connected()) {
            gClock.setTimezone(gPrefs.localPosixTz);
        } else if (ev.ch == 'r' || ev.ch == 'R') {
            resetClockImuYaw(gImu);
        }
    } else if (gActiveTab == ClockTab::World) {
        const bool up = ev.action == KeyAction::Up || (ev.action == KeyAction::Char && ev.ch == ';');
        const bool dn = ev.action == KeyAction::Down || (ev.action == KeyAction::Char && ev.ch == '.');
        if (up && gPrefs.cityCount > 0) gCitySelection = gCitySelection == 0 ? gPrefs.cityCount - 1 : gCitySelection - 1;
        else if (dn && gPrefs.cityCount > 0) gCitySelection = (gCitySelection + 1) % gPrefs.cityCount;
        else if (ev.action == KeyAction::Char && (ev.ch == 'r' || ev.ch == 'R')) {
            resetClockImuYaw(gImu);
        } else if (ev.action == KeyAction::Char && (ev.ch == 'a' || ev.ch == 'A')) {
            gFullScreen = false;
            gSearchingCity = true;
            gSearchQueryLen = 0;
            gSearchQuery[0] = '\0';
        } else if (ev.action == KeyAction::Char && (ev.ch == 'd' || ev.ch == 'D') && gPrefs.cityCount > 0) {
            for (size_t i = gCitySelection + 1; i < gPrefs.cityCount; ++i) gPrefs.cities[i - 1] = gPrefs.cities[i];
            --gPrefs.cityCount;
            if (gCitySelection >= gPrefs.cityCount && gPrefs.cityCount > 0) gCitySelection = gPrefs.cityCount - 1;
            saveClockAppPrefs(gPrefs);
        }
    } else if (gActiveTab == ClockTab::Stopwatch) {
        if (ev.action == KeyAction::Enter || (ev.action == KeyAction::Char && ev.ch == ' ')) gStopwatch.startOrPause(millis());
        else if (ev.action == KeyAction::Char && (ev.ch == 'l' || ev.ch == 'L')) gStopwatch.recordLap(millis());
        else if (ev.action == KeyAction::Char && (ev.ch == 'r' || ev.ch == 'R')) gStopwatch.reset();
    } else if (gActiveTab == ClockTab::Timer) {
        if (ev.action == KeyAction::Enter || (ev.action == KeyAction::Char && ev.ch == ' ')) gTimer.startOrPause(millis());
        else if (ev.action == KeyAction::Char && (ev.ch == 'e' || ev.ch == 'E')) { gFullScreen = false; gEditingTimer = true; gTimerField = 0; }
        else if (ev.action == KeyAction::Char && (ev.ch == 'r' || ev.ch == 'R')) gTimer.reset();
    } else if (gActiveTab == ClockTab::Alarm && ev.action == KeyAction::Char) {
        if (ev.ch == 'e' || ev.ch == 'E') { gPrefs.alarm.enabled = !gPrefs.alarm.enabled; saveClockAppPrefs(gPrefs); }
        else if (ev.ch == 't' || ev.ch == 'T') { gFullScreen = false; gEditingAlarm = true; gAlarmField = 0; }
        else if (ev.ch == 'm' || ev.ch == 'M') {
            gPrefs.alarm.repeat = static_cast<AlarmRepeat>((static_cast<uint8_t>(gPrefs.alarm.repeat) + 1) % 4);
            saveClockAppPrefs(gPrefs);
        } else if (ev.ch == '+' || ev.ch == '=') {
            gPrefs.alarm.volume = static_cast<uint8_t>(std::min(255, static_cast<int>(gPrefs.alarm.volume) + 25));
            saveClockAppPrefs(gPrefs);
        } else if (ev.ch == '-' || ev.ch == '_') {
            gPrefs.alarm.volume = static_cast<uint8_t>(std::max(0, static_cast<int>(gPrefs.alarm.volume) - 25));
            saveClockAppPrefs(gPrefs);
        } else if (ev.ch == 'b' || ev.ch == 'B') {
            gSpeakerTestUntilMs = millis() + 1200;
        }
    }

    gInternalNeedsRedraw = true;
    gExternalNeedsRedraw = true;
}

}  // namespace

void setup() {
    AppLifecycle::commitCooperativeRecovery();

    Serial.begin(115200);
    auto cfg = M5.config();
    cfg.internal_imu = true;
    M5Cardputer.begin(cfg, true);

    gKeyboard.begin();
    gClock.begin();
    loadClockAppPrefs(gPrefs);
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
    gStorage.begin();
    gNetwork.begin(true);
    gRemoteCast.begin(gDisplay, gKeyboard);
    if (gNetwork.connected()) {
        gRemoteCast.start();
    }

    initVisualSprite();
    gImu.available = M5.Imu.isEnabled();
    gLastImuMs = millis();

    gLastClockRevision = gClock.revision();
    gLastNetworkRevision = gNetwork.revision();
}

void loop() {
    M5Cardputer.update();
    const uint32_t nowMs = millis();

    gNetwork.update();
    if (gNetwork.connected() && !gRemoteCast.running()) {
        gRemoteCast.start();
        gInternalNeedsRedraw = true;
    } else if (!gNetwork.connected() && gRemoteCast.running()) {
        gRemoteCast.stop();
        gInternalNeedsRedraw = true;
    }
    gClock.update(gNetwork.connected());

    if (gTimer.tick(nowMs)) {
        gInternalNeedsRedraw = true;
        gExternalNeedsRedraw = true;
    }

    const time_t nowUtc = time(nullptr);
    const time_t minuteEpoch = nowUtc / 60;
    if (minuteEpoch != gLastCheckedMinuteEpoch) {
        gLastCheckedMinuteEpoch = minuteEpoch;
        if (evaluateAlarmTrigger(gPrefs.alarm, gAlarmRt, nowUtc, gClock.valid(), gPrefs.localPosixTz)) {
            if (gPrefs.alarm.repeat == AlarmRepeat::Once) {
                saveClockAppPrefs(gPrefs);
            }
            gInternalNeedsRedraw = true;
            gExternalNeedsRedraw = true;
        }
    }

    updateSpeakerEngine(nowMs);

    if (gClock.revision() != gLastClockRevision) {
        gLastClockRevision = gClock.revision();
        gInternalNeedsRedraw = true;
        gExternalNeedsRedraw = true;
    }
    if (gNetwork.revision() != gLastNetworkRevision) {
        gLastNetworkRevision = gNetwork.revision();
        gInternalNeedsRedraw = true;
        gExternalNeedsRedraw = true;
    }

    // Poll BMI270 accelerometer (~30 Hz) for 3D Analogue Clock (Local) & 3D Earth (World).
    const bool on3DTab = !gFullScreen &&
        ((gActiveTab == ClockTab::Local && !gSelectingLocalTz && !gEditingManualTime) ||
         (gActiveTab == ClockTab::World && !gSearchingCity && !gShowingSearchResults));
    if (on3DTab && nowMs - gLastImuMs >= 33) {
        const float dtSec = static_cast<float>(nowMs - gLastImuMs) * 0.001f;
        gLastImuMs = nowMs;
        if (gImu.available) {
            M5.Imu.update();
            float ax = 0.0f, ay = 0.0f, az = 1.0f;
            float gx = 0.0f, gy = 0.0f, gz = 0.0f;
            M5.Imu.getAccel(&ax, &ay, &az);
            M5.Imu.getGyro(&gx, &gy, &gz);
            updateClockImu(gImu, ax, ay, az, gx, gy, gz, dtSec);
        }
        if (gActiveTab == ClockTab::World) {
            gEarthSpinDeg += dtSec * 18.0f;
            if (gEarthSpinDeg >= 360.0f) gEarthSpinDeg -= 360.0f;
        }
        gExternalVisualRedraw = true;
    }

    if (gStopwatch.running && nowMs - gLastStopwatchDrawMs >= 100) {
        gLastStopwatchDrawMs = nowMs;
        if (gActiveTab == ClockTab::Stopwatch) gExternalTickRedraw = true;
        gInternalTickRedraw = true;
    }
    if (gTimer.running && nowMs - gLastTimerDrawMs >= 200) {
        gLastTimerDrawMs = nowMs;
        if (gActiveTab == ClockTab::Timer && !gEditingTimer) gExternalTickRedraw = true;
        gInternalTickRedraw = true;
    }
    if (nowMs - gLastSecondDrawMs >= 1000) {
        gLastSecondDrawMs = nowMs;
        gInternalTickRedraw = true;
        if ((gActiveTab == ClockTab::Local && !gSelectingLocalTz && !gEditingManualTime) ||
            (gActiveTab == ClockTab::World && !gSearchingCity && !gShowingSearchResults) ||
            (gActiveTab == ClockTab::Timer && !gEditingTimer)) {
            gExternalTickRedraw = true;
        }
    }

    KeyEvent ev;
    if (gKeyboard.poll(ev)) {
        handleKeyEvent(ev);
    }

    if (gInternalNeedsRedraw || gInternalTickRedraw) drawInternal();
    if (gExternalNeedsRedraw || gExternalTickRedraw || gExternalVisualRedraw) drawExternal();
    gRemoteCast.update();
    if (gRemoteCast.clientCount() != gLastRemoteClients) {
        gLastRemoteClients = gRemoteCast.clientCount();
        gInternalNeedsRedraw = true;
    }
    delay(5);
}
