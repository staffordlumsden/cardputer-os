#include <Arduino.h>
#include <M5Cardputer.h>

#include <cstdio>
#include <cstring>

#include "AppLifecycle.h"
#include "CardputerModel3D.h"
#include "ClockManager.h"
#include "ConfigStore.h"
#include "DisplayManager.h"
#include "DisplayProfile.h"
#include "KeyboardManager.h"
#include "NetworkManager.h"
#include "RemoteCastServer.h"
#include "StorageManager.h"

using namespace cardputer_os;
using namespace adv_console_ui;

namespace {

// Matches the ADV Console external ILI9341 orange-only PHOSPHOR/83 calibration.
namespace ext_colour {
constexpr uint16_t Peak = 0xFC00;
constexpr uint16_t Main = 0xFB20;
constexpr uint16_t Mid = 0xCA60;
constexpr uint16_t Dim = 0x7980;
constexpr uint16_t Grid = 0x38C0;
constexpr uint16_t Off = 0x0800;
constexpr uint16_t Black = 0x0000;
}  // namespace ext_colour

// Internal ST7789 PHOSPHOR/83 palette.
namespace int_colour {
constexpr uint16_t Peak = 0xFE6C;
constexpr uint16_t Main = 0xFD80;
constexpr uint16_t Mid = 0xC3C3;
constexpr uint16_t Dim = 0x7261;
constexpr uint16_t Grid = 0x3140;
constexpr uint16_t Off = 0x0820;
}  // namespace int_colour

enum StandbyPalIdx : uint8_t {
    kSbOff = 0,
    kSbGrid = 1,
    kSbDim = 2,
    kSbMid = 3,
    kSbMain = 4,
    kSbPeak = 5,
    kSbBlack = 6,
};

constexpr int kStandbySpriteX = 5;
constexpr int kStandbySpriteY = 20;
constexpr int kStandbySpriteW = 310;
constexpr int kStandbySpriteH = 200;
constexpr uint32_t kImuFrameIntervalMs = 33;  // ~30 FPS matching ADV Console

ConfigStore gConfig;
StorageManager gStorage;
DisplayManager gDisplay;
KeyboardManager gKeyboard;
ClockManager gClock;
NetworkManager gNetwork;
RemoteCastServer gRemoteCast;
DisplayProfile gProfile;

LGFX_Sprite gStandbySprite{};
bool gStandbySpriteReady = false;
LauncherImuState gImu{};

bool gExternalReady = false;
bool gFullExternalRedraw = true;
bool gAnimExternalRedraw = false;
bool gInternalHeaderRedraw = true;
bool gInternalBodyRedraw = true;

uint32_t gLastImuMs = 0;
uint32_t gLastClockRefreshMs = 0;
uint32_t gLastInternalImuMs = 0;
char gTimeText[8] = "--:--";

void initStandbySprite() {
    if (gStandbySpriteReady) return;
    gStandbySprite.setColorDepth(4);
    if (gStandbySprite.createSprite(kStandbySpriteW, kStandbySpriteH) != nullptr) {
        gStandbySprite.setPaletteColor(kSbOff, ext_colour::Off);
        gStandbySprite.setPaletteColor(kSbGrid, ext_colour::Grid);
        gStandbySprite.setPaletteColor(kSbDim, ext_colour::Dim);
        gStandbySprite.setPaletteColor(kSbMid, ext_colour::Mid);
        gStandbySprite.setPaletteColor(kSbMain, ext_colour::Main);
        gStandbySprite.setPaletteColor(kSbPeak, ext_colour::Peak);
        gStandbySprite.setPaletteColor(kSbBlack, ext_colour::Black);
        gStandbySpriteReady = true;
    }
}

void drawExternalFrame(LovyanGFX& d, const char* title) {
    d.fillScreen(ext_colour::Off);
    d.setTextSize(1);
    d.setTextColor(ext_colour::Main, ext_colour::Off);
    d.setCursor(8, 5);
    d.print(title);
    d.setTextColor(ext_colour::Mid, ext_colour::Off);
    d.setCursor(226, 5);
    d.printf("%s [%s]", gTimeText, gClock.sourceLabel());
    d.drawFastHLine(0, 17, d.width(), ext_colour::Mid);
    d.drawRect(0, 0, d.width(), d.height(), ext_colour::Peak);
}

void drawExternalFooter(LovyanGFX& d, const char* text) {
    d.drawFastHLine(0, 222, d.width(), ext_colour::Mid);
    d.fillRect(1, 223, d.width() - 2, 16, ext_colour::Off);
    d.setTextSize(1);
    d.setTextColor(ext_colour::Main, ext_colour::Off);
    d.setCursor(8, 228);
    d.print(text);
}

void drawStandbyContent(LovyanGFX& d, bool paletted) {
    auto col = [paletted](StandbyPalIdx idx) -> uint32_t {
        if (paletted) return static_cast<uint32_t>(idx);
        switch (idx) {
            case kSbOff:   return ext_colour::Off;
            case kSbGrid:  return ext_colour::Grid;
            case kSbDim:   return ext_colour::Dim;
            case kSbMid:   return ext_colour::Mid;
            case kSbMain:  return ext_colour::Main;
            case kSbPeak:  return ext_colour::Peak;
            case kSbBlack: return ext_colour::Black;
            default:       return ext_colour::Off;
        }
    };

    const int ox = paletted ? 0 : kStandbySpriteX;
    const int oy = paletted ? 0 : kStandbySpriteY;
    const int w = kStandbySpriteW;
    const int h = kStandbySpriteH;

    d.fillRect(ox, oy, w, h, col(kSbOff));

    // Faint horizon/reticle reference lines in the 3D stage area.
    d.drawFastHLine(ox + w - 12, oy + 4, 8, col(kSbDim));
    d.drawFastVLine(ox + w - 5, oy + 4, 8, col(kSbDim));
    d.drawFastHLine(ox + 4, oy + h - 5, 8, col(kSbDim));
    d.drawFastVLine(ox + 4, oy + h - 12, 8, col(kSbDim));
    d.drawFastHLine(ox + w - 12, oy + h - 5, 8, col(kSbDim));
    d.drawFastVLine(ox + w - 5, oy + h - 12, 8, col(kSbDim));

    // 3D accelerometer-linked wireframe Cardputer ADV across the main stage.
    ProjectedCardputer3D model{};
    projectCardputerAdv3D(gImu.pitchDeg,
                          gImu.rollDeg,
                          gImu.yawDeg,
                          gImu.swayX,
                          gImu.swayY,
                          ox + 166,
                          oy + 110,
                          68.0f,
                          model);

    for (size_t i = 0; i < model.count; ++i) {
        const ModelSegment& s = model.segments[i];
        d.drawLine(s.a.x, s.a.y, s.b.x, s.b.y, col(static_cast<StandbyPalIdx>(s.tone)));
    }

    // Top-left title & telemetry hint pinned cleanly to the corner.
    d.fillRect(ox + 2, oy + 2, 168, 54, col(kSbOff));
    d.setTextSize(2);
    d.setTextColor(col(kSbPeak), col(kSbOff));
    d.setCursor(ox + 4, oy + 3);
    d.print("CARDPUTER 3D");

    d.setTextSize(1);
    d.setTextColor(col(kSbMid), col(kSbOff));
    d.setCursor(ox + 4, oy + 23);
    d.print("6-AXIS IMU WIREFRAME");
    d.setCursor(ox + 4, oy + 33);
    d.print("TILT DEVICE TO ROTATE");
    d.setTextColor(col(kSbMain), col(kSbOff));
    d.setCursor(ox + 4, oy + 45);
    d.printf("P:%+04d R:%+04d Y:%+04d",
             static_cast<int>(gImu.pitchDeg),
             static_cast<int>(gImu.rollDeg),
             static_cast<int>(gImu.yawDeg));

    // Compact bottom-right hardware tag.
    d.setTextSize(1);
    d.setTextColor(col(kSbDim), col(kSbOff));
    d.setCursor(ox + w - 106, oy + h - 13);
    d.print(gImu.available ? "CARDPUTER ADV 3D" : "ADV 3D [NO IMU]");
}

void pushStandbySprite(LovyanGFX& d) {
    if (gStandbySpriteReady) {
        drawStandbyContent(gStandbySprite, true);
        gStandbySprite.pushSprite(&d, kStandbySpriteX, kStandbySpriteY);
    } else {
        drawStandbyContent(d, false);
    }
}

void externalFullRenderer(LovyanGFX& d, void*) {
    drawExternalFrame(d, "CARDPUTER 3D");
    pushStandbySprite(d);
    drawExternalFooter(d, "R ZERO YAW   ESC/DEL CONSOLE");
}

void externalAnimRenderer(LovyanGFX& d, void*) {
    pushStandbySprite(d);
}

void formatCastStatus(char* buf, size_t cap, uint16_t& outColor) {
    if (gRemoteCast.running()) {
        std::snprintf(buf, cap, "http://%s", gNetwork.ipAddress().c_str());
        outColor = gRemoteCast.clientCount() > 0 ? int_colour::Peak : int_colour::Main;
    } else if (gNetwork.state() == NetworkState::Connecting ||
               gNetwork.state() == NetworkState::Scanning) {
        std::snprintf(buf, cap, "WIFI...");
        outColor = int_colour::Mid;
    } else if (gNetwork.connected()) {
        std::snprintf(buf, cap, "CAST:ERR");
        outColor = int_colour::Peak;
    } else {
        std::snprintf(buf, cap, "NO WIFI");
        outColor = int_colour::Dim;
    }
}

void drawInternal() {
    auto& d = gDisplay.internal();
    d.startWrite();
    if (gInternalHeaderRedraw) {
        d.fillRect(0, 0, d.width(), 22, int_colour::Off);
        d.drawFastHLine(0, 22, d.width(), int_colour::Mid);
        d.setFont(&fonts::Font0);
        d.setTextWrap(false);
        d.setTextSize(1);
        d.setTextColor(int_colour::Peak, int_colour::Off);
        d.setCursor(8, 7);
        d.print("CARDPUTER 3D");

        char castBuf[24] = {0};
        uint16_t castColor = int_colour::Dim;
        formatCastStatus(castBuf, sizeof(castBuf), castColor);
        d.setTextColor(castColor, int_colour::Off);
        d.setCursor(102, 7);
        d.printf("%21.21s", castBuf);
        gInternalHeaderRedraw = false;
    }

    if (gInternalBodyRedraw) {
        d.fillRect(0, 23, d.width(), d.height() - 23, int_colour::Off);
        d.drawRect(6, 30, d.width() - 12, 74, int_colour::Grid);

        d.setTextSize(1);
        d.setTextColor(gImu.available ? int_colour::Main : int_colour::Peak, int_colour::Off);
        d.setCursor(14, 38);
        d.print(gImu.available ? "IMU: 6-AXIS ACTIVE (30 FPS)" : "IMU: NOT DETECTED");

        d.setTextColor(int_colour::Peak, int_colour::Off);
        d.setCursor(14, 56);
        d.printf("PITCH %+6.1f  ROLL %+6.1f", gImu.pitchDeg, gImu.rollDeg);
        d.setCursor(14, 72);
        d.printf("YAW   %+6.1f", gImu.yawDeg);

        d.setTextColor(int_colour::Dim, int_colour::Off);
        d.setCursor(14, 88);
        d.printf("EXT:%s  CAST:%u",
                 gExternalReady ? "OK" : "MIRROR",
                 static_cast<unsigned>(gRemoteCast.clientCount()));

        d.drawFastHLine(0, 114, d.width(), int_colour::Grid);
        d.setTextColor(int_colour::Mid, int_colour::Off);
        d.setCursor(8, 121);
        d.print("R: ZERO YAW    ESC/DEL: CONSOLE");
        gInternalBodyRedraw = false;
    }
    d.endWrite();
}

void returnToConsole() {
    Serial.println("[cardputer-3d] returning to ADV Console");
    Serial.flush();
    gRemoteCast.stop();
    gNetwork.setRadioEnabled(false);
    gKeyboard.end();
    AppLifecycle::returnToLauncher();
}

}  // namespace

void setup() {
    AppLifecycle::commitCooperativeRecovery();

    Serial.begin(115200);
    auto cfg = M5.config();
    cfg.internal_imu = true;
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
    gDisplay.setActiveTarget(DisplayTarget::External);

    initStandbySprite();
    gImu.available = M5.Imu.isEnabled();

    gNetwork.begin(true);
    gRemoteCast.begin(gDisplay, gKeyboard);
    if (gNetwork.connected()) gRemoteCast.start();

    gClock.formatTime(gTimeText, sizeof(gTimeText));
    const uint32_t now = millis();
    gLastImuMs = now;
    gLastClockRefreshMs = now;
    gLastInternalImuMs = now;
    gFullExternalRedraw = true;
    gInternalHeaderRedraw = true;
    gInternalBodyRedraw = true;

    Serial.printf("[cardputer-3d] started ext=%d imu=%d heap=%lu\n",
                  gExternalReady ? 1 : 0,
                  gImu.available ? 1 : 0,
                  static_cast<unsigned long>(ESP.getFreeHeap()));
}

void loop() {
    const uint32_t now = millis();
    M5Cardputer.update();

    gNetwork.update();
    if (gNetwork.connected() && !gRemoteCast.running()) {
        gRemoteCast.start();
        gInternalHeaderRedraw = true;
    } else if (!gNetwork.connected() && gRemoteCast.running()) {
        gRemoteCast.stop();
        gInternalHeaderRedraw = true;
    }
    gClock.update(gNetwork.connected());

    KeyEvent ev;
    if (gKeyboard.poll(ev)) {
        if (ev.action == KeyAction::Esc || ev.action == KeyAction::Back) {
            returnToConsole();
            return;
        }
        if (ev.action == KeyAction::Char && (ev.ch == 'r' || ev.ch == 'R')) {
            resetLauncherImuYaw(gImu);
            gAnimExternalRedraw = true;
            gInternalBodyRedraw = true;
        }
    }

    if (now - gLastImuMs >= kImuFrameIntervalMs) {
        const float dtSec = static_cast<float>(now - gLastImuMs) * 0.001f;
        gLastImuMs = now;
        if (gImu.available) {
            M5.Imu.update();
            float ax = 0.0f, ay = 0.0f, az = 1.0f;
            float gx = 0.0f, gy = 0.0f, gz = 0.0f;
            M5.Imu.getAccel(&ax, &ay, &az);
            M5.Imu.getGyro(&gx, &gy, &gz);
            updateLauncherImu(gImu, ax, ay, az, gx, gy, gz, dtSec);
            gAnimExternalRedraw = true;
        }
    }

    if (now - gLastInternalImuMs >= 100u) {
        gLastInternalImuMs = now;
        gInternalBodyRedraw = true;
    }

    if (now - gLastClockRefreshMs >= 1000u) {
        gLastClockRefreshMs = now;
        char nextTime[8] = {0};
        gClock.formatTime(nextTime, sizeof(nextTime));
        if (std::strcmp(nextTime, gTimeText) != 0) {
            std::strncpy(gTimeText, nextTime, sizeof(gTimeText) - 1);
            gTimeText[sizeof(gTimeText) - 1] = '\0';
            gFullExternalRedraw = true;
        }
        gInternalHeaderRedraw = true;
    }

    if (gInternalHeaderRedraw || gInternalBodyRedraw) {
        drawInternal();
    }

    if (gFullExternalRedraw) {
        gDisplay.renderExternal(externalFullRenderer, nullptr);
        gFullExternalRedraw = false;
        gAnimExternalRedraw = false;
    } else if (gAnimExternalRedraw) {
        gDisplay.renderExternal(externalAnimRenderer, nullptr);
        gAnimExternalRedraw = false;
    }

    gRemoteCast.update();
    delay(5);
}
