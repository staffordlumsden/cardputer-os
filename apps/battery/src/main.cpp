#include <Arduino.h>
#include <M5Cardputer.h>

#include <cstdio>

#include "AppLifecycle.h"
#include "BatteryMath.h"
#include "BatteryRenderer.h"
#include "BatteryTypes.h"
#include "ConfigStore.h"
#include "DisplayManager.h"
#include "DisplayProfile.h"
#include "KeyboardManager.h"
#include "NetworkManager.h"
#include "RemoteCastServer.h"
#include "StorageManager.h"

using namespace cardputer_os;
using namespace cardputer_os::battery_app;

namespace {

ConfigStore gConfig;
StorageManager gStorage;
DisplayManager gDisplay;
KeyboardManager gKeyboard;
NetworkManager gNetwork;
RemoteCastServer gRemoteCast;
DisplayProfile gProfile;

BatteryModel gModel;
BatteryRenderer gRenderer;

uint32_t gLastImuMs = 0;
uint32_t gLastBatteryMs = 0;
uint32_t gLastIntDrawMs = 0;
bool gNeedExtDraw = true;
bool gNeedIntDraw = true;

void sampleBatteryTelemetry(uint32_t nowMs) {
    gLastBatteryMs = nowMs;

    uint16_t rawSamples[kAdcBurstSamples] = {0};
    for (size_t i = 0; i < kAdcBurstSamples; ++i) {
        rawSamples[i] = static_cast<uint16_t>(analogReadMilliVolts(kBatteryAdcPin));
    }
    const uint16_t rawInstMv = rawSamples[kAdcBurstSamples - 1];
    const uint16_t rawAvgMv = computeAveragedAdcMv(rawSamples, kAdcBurstSamples);
    const int32_t apiMv = static_cast<int32_t>(M5Cardputer.Power.getBatteryVoltage());
    const int32_t apiPct = static_cast<int32_t>(M5Cardputer.Power.getBatteryLevel());

    updateBatteryTelemetry(gModel.telemetry, rawInstMv, rawAvgMv, apiMv, apiPct);
    gNeedExtDraw = true;
    gNeedIntDraw = true;
}

void pollImu(uint32_t nowMs) {
    const float dtSec = static_cast<float>(nowMs - gLastImuMs) * 0.001f;
    gLastImuMs = nowMs;
    if (!gModel.imu.available) return;

    M5.Imu.update();
    float ax = 0.0f;
    float ay = 0.0f;
    float az = 1.0f;
    float gx = 0.0f;
    float gy = 0.0f;
    float gz = 0.0f;
    M5.Imu.getAccel(&ax, &ay, &az);
    M5.Imu.getGyro(&gx, &gy, &gz);
    updateTiltFromImu(gModel.imu, ax, ay, az, gx, gy, gz, dtSec);
    gNeedExtDraw = true;
    if (nowMs - gLastIntDrawMs >= 150u) {
        gNeedIntDraw = true;
    }
}

void externalRenderThunk(LovyanGFX& d, void* ctx) {
    if (!ctx) return;
    const BatteryModel* m = static_cast<const BatteryModel*>(ctx);
    gRenderer.renderExternal(d, *m);
}

void handleKeys() {
    KeyEvent ev;
    if (!gKeyboard.poll(ev)) return;
    if (ev.action == KeyAction::None || ev.isRepeat) return;

    if (ev.action == KeyAction::Esc ||
        (!ev.ctrl && ev.action == KeyAction::Char && (ev.ch == 'q' || ev.ch == 'Q'))) {
        gRemoteCast.stop();
        AppLifecycle::returnToLauncher();
        return;
    }

    if (!ev.ctrl && ev.action == KeyAction::Char) {
        if (ev.ch == 'r' || ev.ch == 'R') {
            resetTiltYaw(gModel.imu);
            gNeedExtDraw = true;
            gNeedIntDraw = true;
        } else if (ev.ch == 'c' || ev.ch == 'C') {
            resetTelemetryMinMax(gModel.telemetry);
            gNeedExtDraw = true;
            gNeedIntDraw = true;
        }
    }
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
    gModel.externalReady = gDisplay.isExternalReady();
    gDisplay.setActiveTarget(gModel.externalReady ? DisplayTarget::External
                                                  : DisplayTarget::Internal);

    gRenderer.begin();
    gNetwork.begin(true);
    gRemoteCast.begin(gDisplay, gKeyboard);
    if (gNetwork.connected()) gRemoteCast.start();

    gModel.imu.available = M5.Imu.isEnabled();

    const uint32_t now = millis();
    gLastImuMs = now;
    gLastIntDrawMs = now;
    sampleBatteryTelemetry(now);
    if (gModel.imu.available) {
        pollImu(now);
    }

    Serial.printf("[battery] ready ext=%d imu=%d mv=%ld pct=%ld heap=%lu\n",
                  gModel.externalReady ? 1 : 0,
                  gModel.imu.available ? 1 : 0,
                  static_cast<long>(gModel.telemetry.apiVoltageMv),
                  static_cast<long>(gModel.telemetry.apiLevelPct),
                  static_cast<unsigned long>(ESP.getFreeHeap()));
}

void loop() {
    const uint32_t now = millis();
    M5Cardputer.update();
    gNetwork.update();
    if (gNetwork.connected() && !gRemoteCast.running()) {
        gRemoteCast.start();
        gNeedIntDraw = true;
    } else if (!gNetwork.connected() && gRemoteCast.running()) {
        gRemoteCast.stop();
        gNeedIntDraw = true;
    }

    // Hold side G0 button for 1.5s to return cleanly to ADV Console.
    if (M5Cardputer.BtnA.pressedFor(1500)) {
        gRemoteCast.stop();
        AppLifecycle::returnToLauncher();
        return;
    }
    // Short click G0 zeros yaw.
    if (M5Cardputer.BtnA.wasClicked()) {
        resetTiltYaw(gModel.imu);
        gNeedExtDraw = true;
    }

    handleKeys();

    // Poll BMI270 accelerometer/gyro at ~30 Hz for smooth 3D battery rotation.
    if (now - gLastImuMs >= 33u) {
        pollImu(now);
    }

    // Poll GPIO10 ADC + M5Cardputer.Power APIs at 2 Hz.
    if (now - gLastBatteryMs >= 500u) {
        sampleBatteryTelemetry(now);
    }

    if (gNeedIntDraw) {
        auto& intDisp = gDisplay.internal();
        intDisp.startWrite();
        gRenderer.renderInternal(intDisp, gModel);
        {
            char castBuf[22] = "CAST:OFF";
            if (gRemoteCast.running()) {
                std::snprintf(castBuf, sizeof(castBuf), "http://%s",
                              gNetwork.ipAddress().c_str());
            }
            intDisp.setFont(&fonts::Font0);
            intDisp.setTextWrap(false);
            intDisp.setTextSize(1);
            intDisp.setTextColor(
                gRemoteCast.running()
                    ? (gRemoteCast.clientCount() > 0 ? 0xFE6C : 0xFD80)
                    : 0xC3C3,
                0x0820);
            intDisp.fillRect(114, 3, 122, 9, 0x0820);
            intDisp.setCursor(114, 3);
            intDisp.printf("%-20.20s", castBuf);
        }
        intDisp.endWrite();
        gNeedIntDraw = false;
        gLastIntDrawMs = now;
    }

    if (gNeedExtDraw) {
        gDisplay.renderExternal(externalRenderThunk, &gModel);
        gNeedExtDraw = false;
    }

    gRemoteCast.update();
    delay(5);
}
