#include <Arduino.h>
#include <M5Cardputer.h>
#include <SD.h>

#include <cstdio>
#include <ctime>

#include "AppLifecycle.h"
#include "ConfigStore.h"
#include "DisplayManager.h"
#include "DisplayProfile.h"
#include "KeyboardManager.h"
#include "NetworkManager.h"
#include "RemoteCastServer.h"
#include "StorageManager.h"
#include "TamaEngine.h"
#include "TamaRenderer.h"
#include "TamaTypes.h"

using namespace cardputer_os;
using namespace cardputer_os::tamagotchi_app;

namespace {

constexpr const char* kAppId = "tamagotchi";
constexpr const char* kSaveFileName = "save.json";
constexpr uint32_t kAutoSaveIntervalMs = 30000u;

ConfigStore gConfig;
StorageManager gStorage;
DisplayManager gDisplay;
KeyboardManager gKeyboard;
NetworkManager gNetwork;
RemoteCastServer gRemoteCast;
DisplayProfile gProfile;

TamaState gState;
TamaRenderer gRenderer;

uint32_t gLastTickMs = 0;
uint32_t gLastImuMs = 0;
uint32_t gLastDrawMs = 0;
uint32_t gLastAutoSaveMs = 0;

bool saveToSd(bool quiet = false) {
    if (!gStorage.isMounted()) {
        if (!quiet) {
            setStatusMessage(gState, "NO SD CARD MOUNTED");
        }
        return false;
    }

    String dir;
    if (!gStorage.ensureAppDataDir(kAppId, dir)) {
        if (!quiet) {
            setStatusMessage(gState, "SD DIR CREATE FAILED");
        }
        return false;
    }

    const time_t nowEpoch = time(nullptr);
    if (nowEpoch > 1700000000) {
        gState.stats.lastSavedEpoch = static_cast<int64_t>(nowEpoch);
    }

    char jsonBuf[768];
    const size_t len = serializeSaveJson(gState, jsonBuf, sizeof(jsonBuf));
    if (len == 0) return false;

    const String path = dir + "/" + kSaveFileName;
    const String tmpPath = dir + "/save.tmp";

    bool ok = false;
    {
        SpiBusLock lock(gStorage.spiMutex(), pdMS_TO_TICKS(1000));
        if (lock.locked()) {
            File f = SD.open(tmpPath.c_str(), FILE_WRITE);
            if (f) {
                const size_t written = f.write(reinterpret_cast<const uint8_t*>(jsonBuf), len);
                f.close();
                if (written == len) {
                    if (SD.exists(path.c_str())) {
                        SD.remove(path.c_str());
                    }
                    ok = SD.rename(tmpPath.c_str(), path.c_str());
                }
            }
        }
    }

    if (ok) {
        gState.sdDirty = false;
        gLastAutoSaveMs = millis();
        if (!quiet) {
            setStatusMessage(gState, "SAVED TO SD");
        }
    } else if (!quiet) {
        setStatusMessage(gState, "SD WRITE ERROR");
    }
    return ok;
}

bool loadFromSd() {
    if (!gStorage.isMounted()) return false;

    String dir;
    if (!gStorage.ensureAppDataDir(kAppId, dir)) return false;

    const String path = dir + "/" + kSaveFileName;
    char jsonBuf[768] = {0};
    size_t readLen = 0;

    {
        SpiBusLock lock(gStorage.spiMutex(), pdMS_TO_TICKS(1000));
        if (!lock.locked() || !SD.exists(path.c_str())) {
            return false;
        }
        File f = SD.open(path.c_str(), FILE_READ);
        if (!f) return false;
        readLen = f.readBytes(jsonBuf, sizeof(jsonBuf) - 1);
        jsonBuf[readLen] = '\0';
        f.close();
    }

    if (readLen == 0) return false;
    if (!deserializeSaveJson(jsonBuf, gState)) return false;

    const time_t nowEpoch = time(nullptr);
    if (nowEpoch > 1700000000 && gState.stats.lastSavedEpoch > 1700000000) {
        const int64_t elapsed = static_cast<int64_t>(nowEpoch) - gState.stats.lastSavedEpoch;
        if (elapsed > 5) {
            applyOfflineElapsed(gState, elapsed);
        }
    }
    return true;
}

void playToneIfEnabled(float freqHz, uint32_t durMs) {
    if (gState.stats.muted) return;
    M5Cardputer.Speaker.setVolume(96);
    M5Cardputer.Speaker.tone(freqHz, durMs);
}

void pollImu(uint32_t nowMs) {
    const float dtSec = static_cast<float>(nowMs - gLastImuMs) * 0.001f;
    gLastImuMs = nowMs;
    if (!gState.imu.available) return;

    M5.Imu.update();
    float ax = 0.0f, ay = 0.0f, az = 1.0f;
    float gx = 0.0f, gy = 0.0f, gz = 0.0f;
    M5.Imu.getAccel(&ax, &ay, &az);
    M5.Imu.getGyro(&gx, &gy, &gz);
    updateTamaImu(gState.imu, ax, ay, az, gx, gy, gz, dtSec);
}

void externalRenderThunk(LovyanGFX& d, void* ctx) {
    if (!ctx) return;
    const TamaState* s = static_cast<const TamaState*>(ctx);
    gRenderer.renderExternal(d, *s);
}

void exitToLauncher() {
    saveToSd(true);
    gRemoteCast.stop();
    AppLifecycle::returnToLauncher();
}

void handleKeys() {
    KeyEvent ev;
    if (!gKeyboard.poll(ev)) return;
    if (ev.action == KeyAction::None) return;

    if (ev.action == KeyAction::Tab && !ev.isRepeat) {
        gDisplay.toggleActiveTarget();
        return;
    }

    if (gState.miniGame.active) {
        if (ev.action == KeyAction::Esc && !ev.isRepeat) {
            exitMiniGame(gState, false);
            saveToSd(true);
            return;
        }
        const bool left = ev.action == KeyAction::Left ||
                          (ev.action == KeyAction::Char && ev.ch == ',');
        const bool right = ev.action == KeyAction::Right ||
                           (ev.action == KeyAction::Char && ev.ch == '/');
        if (left) steerMiniGame(gState, -0.18f);
        if (right) steerMiniGame(gState, 0.18f);
        return;
    }

    if (ev.isRepeat) return;

    if (!ev.ctrl && ev.action == KeyAction::Char && (ev.ch == 'q' || ev.ch == 'Q')) {
        exitToLauncher();
        return;
    }

    if (gState.viewMode == TamaViewMode::Help) {
        if (ev.action == KeyAction::Esc ||
            (!ev.ctrl && ev.action == KeyAction::Char &&
             (ev.ch == 'h' || ev.ch == 'H' || ev.ch == '?'))) {
            gState.viewMode = TamaViewMode::Normal;
            playToneIfEnabled(1200.0f, 25);
            return;
        }
        if (!ev.ctrl && ev.action == KeyAction::Char && (ev.ch == 'f' || ev.ch == 'F' || ev.ch == 'x' || ev.ch == 'X')) {
            gState.viewMode = TamaViewMode::FullScreen3D;
            playToneIfEnabled(1500.0f, 25);
            return;
        }
        const bool prevPage = ev.action == KeyAction::Left ||
                              (!ev.ctrl && ev.action == KeyAction::Char && ev.ch == ',');
        const bool nextPage = ev.action == KeyAction::Right ||
                              ev.action == KeyAction::Enter ||
                              (!ev.ctrl && ev.action == KeyAction::Char && (ev.ch == '/' || ev.ch == ' '));
        if (prevPage) {
            gState.helpPage = static_cast<uint8_t>((gState.helpPage + 2) % 3);
            playToneIfEnabled(1300.0f, 20);
        } else if (nextPage) {
            gState.helpPage = static_cast<uint8_t>((gState.helpPage + 1) % 3);
            playToneIfEnabled(1450.0f, 20);
        }
        return;
    }

    if (ev.action == KeyAction::Esc) {
        if (gState.viewMode != TamaViewMode::Normal) {
            gState.viewMode = TamaViewMode::Normal;
            playToneIfEnabled(1200.0f, 25);
        } else {
            exitToLauncher();
        }
        return;
    }

    if (!ev.ctrl && ev.action == KeyAction::Char) {
        if (ev.ch == 'f' || ev.ch == 'F' || ev.ch == 'x' || ev.ch == 'X') {
            gState.viewMode = (gState.viewMode == TamaViewMode::FullScreen3D)
                                  ? TamaViewMode::Normal
                                  : TamaViewMode::FullScreen3D;
            playToneIfEnabled(1500.0f, 30);
            return;
        }
        if (ev.ch == 'h' || ev.ch == 'H' || ev.ch == '?') {
            gState.viewMode = TamaViewMode::Help;
            playToneIfEnabled(1600.0f, 30);
            return;
        }
    }

    const bool navLeft = ev.action == KeyAction::Left ||
                         (!ev.ctrl && ev.action == KeyAction::Char && ev.ch == ',');
    const bool navRight = ev.action == KeyAction::Right ||
                          (!ev.ctrl && ev.action == KeyAction::Char && ev.ch == '/');

    if (navLeft) {
        const uint8_t cur = static_cast<uint8_t>(gState.selectedAction);
        const uint8_t nxt = (cur == 0) ? (static_cast<uint8_t>(TamaAction::Count) - 1) : (cur - 1);
        gState.selectedAction = static_cast<TamaAction>(nxt);
        playToneIfEnabled(1200.0f, 20);
        return;
    }
    if (navRight) {
        const uint8_t cur = static_cast<uint8_t>(gState.selectedAction);
        const uint8_t nxt = (cur + 1) % static_cast<uint8_t>(TamaAction::Count);
        gState.selectedAction = static_cast<TamaAction>(nxt);
        playToneIfEnabled(1400.0f, 20);
        return;
    }

    if (ev.action == KeyAction::Enter ||
        (!ev.ctrl && ev.action == KeyAction::Char && ev.ch == ' ')) {
        if (performAction(gState, gState.selectedAction)) {
            playToneIfEnabled(1800.0f, 45);
            if (!gState.miniGame.active) saveToSd(true);
        } else {
            playToneIfEnabled(600.0f, 50);
        }
        return;
    }

    if (!ev.ctrl && ev.action == KeyAction::Char) {
        if (ev.ch >= '1' && ev.ch <= '6') {
            const TamaAction act = static_cast<TamaAction>(ev.ch - '1');
            gState.selectedAction = act;
            if (performAction(gState, act)) {
                playToneIfEnabled(1800.0f, 45);
                if (!gState.miniGame.active) saveToSd(true);
            } else {
                playToneIfEnabled(600.0f, 50);
            }
        } else if (ev.ch == 's' || ev.ch == 'S') {
            saveToSd(false);
            playToneIfEnabled(2000.0f, 40);
        } else if (ev.ch == 'm' || ev.ch == 'M') {
            gState.stats.muted = !gState.stats.muted;
            gState.sdDirty = true;
            setStatusMessage(gState, gState.stats.muted ? "SOUND MUTED" : "SOUND ENABLED");
            if (!gState.stats.muted) playToneIfEnabled(1600.0f, 40);
        } else if (ev.ch == 'r' || ev.ch == 'R') {
            if (gState.stage == TamaStage::Dead) {
                rebirthPet(gState);
                saveToSd(true);
                playToneIfEnabled(2200.0f, 80);
            } else {
                resetTamaImuYaw(gState.imu);
                setStatusMessage(gState, "IMU YAW ZEROED");
            }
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
    cfg.internal_spk = true;
    M5Cardputer.begin(cfg, true);

    gKeyboard.begin();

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
    gState.sdMounted = gStorage.begin();
    gNetwork.begin(true);
    gRemoteCast.begin(gDisplay, gKeyboard);
    if (gNetwork.connected()) {
        gRemoteCast.start();
    }
    gState.externalReady = gDisplay.isExternalReady();
    gDisplay.setActiveTarget(gState.externalReady ? DisplayTarget::External
                                                : DisplayTarget::Internal);

    gRenderer.begin();
    gState.imu.available = M5.Imu.isEnabled();

    if (!loadFromSd()) {
        initNewGame(gState, 1, 0, false);
        if (gState.sdMounted) {
            saveToSd(true);
        }
    }

    const uint32_t now = millis();
    gLastTickMs = now;
    gLastImuMs = now;
    gLastDrawMs = now;
    gLastAutoSaveMs = now;

    Serial.printf("[tamagotchi] ready ext=%d sd=%d loaded=%d imu=%d stage=%s heap=%lu\n",
                  gState.externalReady ? 1 : 0,
                  gState.sdMounted ? 1 : 0,
                  gState.sdLoaded ? 1 : 0,
                  gState.imu.available ? 1 : 0,
                  stageLabel(gState.stage),
                  static_cast<unsigned long>(ESP.getFreeHeap()));
}

void loop() {
    const uint32_t now = millis();
    M5Cardputer.update();
    gNetwork.update();
    if (gNetwork.connected() && !gRemoteCast.running()) {
        gRemoteCast.start();
    } else if (!gNetwork.connected() && gRemoteCast.running()) {
        gRemoteCast.stop();
    }

    if (M5Cardputer.BtnA.pressedFor(1500)) {
        exitToLauncher();
        return;
    }
    if (M5Cardputer.BtnA.wasClicked()) {
        resetTamaImuYaw(gState.imu);
    }

    handleKeys();

    if (now - gLastImuMs >= 33u) {
        pollImu(now);
    }

    const float dtSec = static_cast<float>(now - gLastTickMs) * 0.001f;
    gLastTickMs = now;
    tickSimulation(gState, dtSec);

    if (gState.audioAlertPending) {
        gState.audioAlertPending = false;
        playToneIfEnabled(2100.0f, 65);
    }

    if (gState.sdDirty && gState.sdMounted && (now - gLastAutoSaveMs >= kAutoSaveIntervalMs)) {
        saveToSd(true);
    }

    const uint32_t drawIntervalMs = gState.miniGame.active ? 33u : 50u;
    if (now - gLastDrawMs >= drawIntervalMs) {
        gLastDrawMs = now;

        auto& intDisp = gDisplay.internal();
        intDisp.startWrite();
        gRenderer.renderInternal(intDisp, gState);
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
                    ? (gRemoteCast.clientCount() > 0 ? phosphor::Peak : phosphor::Main)
                    : phosphor::Dim,
                phosphor::Black);
            intDisp.fillRect(114, 3, 122, 9, phosphor::Black);
            intDisp.setCursor(114, 3);
            intDisp.printf("%-20.20s", castBuf);
        }
        intDisp.endWrite();

        gDisplay.renderExternal(externalRenderThunk, &gState);
    }

    gRemoteCast.update();
    delay(5);
}
