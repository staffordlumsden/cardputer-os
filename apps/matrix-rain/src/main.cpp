#include <Arduino.h>
#include <M5Cardputer.h>
#include <esp_system.h>

#include <cstdio>
#include <cstring>

#include "AppLifecycle.h"
#include "ClockManager.h"
#include "ConfigStore.h"
#include "DisplayManager.h"
#include "DisplayProfile.h"
#include "KeyboardManager.h"
#include "MatrixLockModel.h"
#include "MatrixRenderer.h"
#include "NetworkManager.h"
#include "RemoteCastServer.h"
#include "StorageManager.h"

using namespace cardputer_os;
using namespace cardputer_os::matrix_rain_app;

namespace {

// Matches CYD Matrix Rain / Tab 5 Matrix Clock ~12 fps animation cadence.
constexpr uint32_t kFrameIntervalMs = 83;

ConfigStore gConfig;
StorageManager gStorage;
DisplayManager gDisplay;
KeyboardManager gKeyboard;
ClockManager gClock;
NetworkManager gNetwork;
RemoteCastServer gRemoteCast;
DisplayProfile gProfile;

MatrixRainState gRain;
PinLockState gPin;
MatrixRenderer gRenderer;

bool gExternalReady = false;
uint32_t gNextFrameMs = 0;
uint32_t gLastClockRefreshMs = 0;
bool gForceExternalRedraw = true;
bool gForceInternalRedraw = true;
char gTimeText[8] = "--:--";
char gDateText[24] = "CLOCK NOT SET";

void refreshClockStrings() {
    gClock.formatTime(gTimeText, sizeof(gTimeText));
    if (gClock.valid()) {
        gClock.formatDate(gDateText, sizeof(gDateText));
    } else {
        std::strncpy(gDateText, "CLOCK NOT SET", sizeof(gDateText) - 1);
        gDateText[sizeof(gDateText) - 1] = '\0';
    }
}

void externalRenderThunk(LovyanGFX& d, void* ctx) {
    if (!ctx) return;
    const MatrixRenderContext* renderCtx = static_cast<const MatrixRenderContext*>(ctx);
    gRenderer.renderExternal(d, *renderCtx);
}

void drawInternal(const MatrixRenderContext& ctx, bool force) {
    auto& internal = gDisplay.internal();
    internal.startWrite();
    gRenderer.renderInternalPinPrompt(internal, ctx, force);
    {
        char castBuf[22] = "CAST:OFF";
        if (gRemoteCast.running()) {
            std::snprintf(castBuf, sizeof(castBuf), "http://%s",
                          gNetwork.ipAddress().c_str());
        }
        internal.setFont(&fonts::Font0);
        internal.setTextWrap(false);
        internal.setTextSize(1);
        internal.setTextColor(
            gRemoteCast.running()
                ? (gRemoteCast.clientCount() > 0 ? 0xFE6C : 0xFD80)
                : 0xC3C3,
            0x0820);
        internal.fillRect(114, 3, 122, 9, 0x0820);
        internal.setCursor(114, 3);
        internal.printf("%-20.20s", castBuf);
    }
    internal.endWrite();
}

void unlockAndReturnToConsole(uint32_t nowMs) {
    Serial.println("[matrix-rain] PIN accepted -> unlocking to ADV Console");
    Serial.flush();

    MatrixRenderContext ctx;
    ctx.rain = &gRain;
    ctx.pin = &gPin;
    ctx.timeText = gTimeText;
    ctx.dateText = gDateText;
    ctx.nowMs = nowMs;

    // Briefly display [****] / [OK] UNLOCKED before returning to ADV Console.
    drawInternal(ctx, false);
    if (gExternalReady) {
        gDisplay.renderExternal(externalRenderThunk, &ctx);
    }

    gRemoteCast.stop();
    gNetwork.setRadioEnabled(false);
    delay(150);
    AppLifecycle::returnToLauncher();
}

}  // namespace

void setup() {
    AppLifecycle::commitCooperativeRecovery();

    Serial.begin(115200);
    auto cfg = M5.config();
    cfg.internal_imu = false;
    cfg.internal_mic = false;
    cfg.internal_spk = false;
    M5Cardputer.begin(cfg, true);

    gKeyboard.begin();
    gClock.begin();

    // Preserve physically validated Cardputer ADV XL external ILI9341 wiring invariants.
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
    gExternalReady = gDisplay.isExternalReady();
    gDisplay.setActiveTarget(DisplayTarget::Internal);

    // Silent background Wi-Fi reconnect so NTP can populate the lock screen clock.
    gNetwork.begin(true);
    gRemoteCast.begin(gDisplay, gKeyboard);
    if (gNetwork.connected()) gRemoteCast.start();

    gRenderer.begin();
    const int cols = gExternalReady ? (gDisplay.externalWidth() / kCellW) : kMaxCols;
    const int rows = gExternalReady ? (gDisplay.externalHeight() / kCellH) : kMaxRows;
    gRain.reset(cols, rows, esp_random());
    gPin.reset();

    refreshClockStrings();
    const uint32_t now = millis();
    gNextFrameMs = now;
    gLastClockRefreshMs = now;
    gForceExternalRedraw = true;
    gForceInternalRedraw = true;

    Serial.printf("[matrix-rain] locked ext=%d heap=%lu\n",
                  gExternalReady ? 1 : 0,
                  static_cast<unsigned long>(ESP.getFreeHeap()));
}

void loop() {
    const uint32_t now = millis();
    M5Cardputer.update();
    gNetwork.update();
    if (gNetwork.connected() && !gRemoteCast.running()) {
        gRemoteCast.start();
        gForceInternalRedraw = true;
    } else if (!gNetwork.connected() && gRemoteCast.running()) {
        gRemoteCast.stop();
        gForceInternalRedraw = true;
    }
    gClock.update(gNetwork.connected());

    // Poll keyboard every iteration so fast 0000 typing is never dropped.
    KeyEvent ev;
    if (gKeyboard.poll(ev)) {
        const PinEventResult res = gPin.handleKey(ev, now);
        if (res == PinEventResult::Unlocked) {
            unlockAndReturnToConsole(now);
            return;
        }
        if (res == PinEventResult::Updated || res == PinEventResult::WrongPin) {
            gForceExternalRedraw = true;
            gForceInternalRedraw = true;
        }
    }

    if (gPin.update(now)) {
        gForceExternalRedraw = true;
        gForceInternalRedraw = true;
    }

    if (now - gLastClockRefreshMs >= 1000u) {
        gLastClockRefreshMs = now;
        refreshClockStrings();
        gForceInternalRedraw = true;
    }

    MatrixRenderContext ctx;
    ctx.rain = &gRain;
    ctx.pin = &gPin;
    ctx.timeText = gTimeText;
    ctx.dateText = gDateText;
    ctx.nowMs = now;

    if (gForceInternalRedraw) {
        drawInternal(ctx, false);
        gForceInternalRedraw = false;
    }

    const bool frameDue = static_cast<int32_t>(now - gNextFrameMs) >= 0;
    if (gExternalReady && (frameDue || gForceExternalRedraw)) {
        const int cols = gDisplay.externalWidth() / kCellW;
        const int rows = gDisplay.externalHeight() / kCellH;
        if (frameDue) {
            gRain.tick(cols, rows);
            gNextFrameMs = now + kFrameIntervalMs;
        }
        gForceExternalRedraw = false;
        gDisplay.renderExternal(externalRenderThunk, &ctx);
    }

    gRemoteCast.update();
    delay(5);
}
