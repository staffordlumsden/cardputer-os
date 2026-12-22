#include <Arduino.h>
#include <ArduinoJson.h>
#include <M5Cardputer.h>
#include <SD.h>

#include <cstdio>

#include "AppLifecycle.h"
#include "ConfigStore.h"
#include "DisplayManager.h"
#include "DisplayProfile.h"
#include "GameEngine.h"
#include "GameRenderer.h"
#include "GameTypes.h"
#include "SoundEngine.h"
#include "StorageManager.h"

using namespace cardputer_os;
using namespace yssy;

namespace {

constexpr const char* kAppId = "yssy-freight";
constexpr const char* kSaveFileName = "save.json";

ConfigStore gConfig;
StorageManager gStorage;
DisplayManager gDisplay;
DisplayProfile gProfile;

GameState gState;
GameRenderer gRenderer;
SoundEngine gSound;

uint32_t gLastTickMs = 0;
uint32_t gLastIntDrawMs = 0;
bool gPrevFireHeld = false;
bool gPrevPauseHeld = false;
bool gPrevMuteHeld = false;
bool gPrevEscHeld = false;

void loadHighScore() {
    if (!gStorage.isMounted()) return;
    String dir;
    if (!gStorage.ensureAppDataDir(kAppId, dir)) return;
    const String path = dir + "/" + kSaveFileName;

    char buf[256] = {0};
    size_t n = 0;
    {
        SpiBusLock lock(gStorage.spiMutex(), pdMS_TO_TICKS(800));
        if (!lock.locked() || !SD.exists(path.c_str())) return;
        File f = SD.open(path.c_str(), FILE_READ);
        if (!f) return;
        n = f.readBytes(buf, sizeof(buf) - 1);
        buf[n] = '\0';
        f.close();
    }
    if (n == 0) return;

    JsonDocument doc;
    if (deserializeJson(doc, buf) == DeserializationError::Ok) {
        gState.highScore = doc["high_score"] | 0u;
        gState.bestSector = doc["best_sector"] | 1u;
        gState.muted = doc["muted"] | false;
        gSound.setMuted(gState.muted);
    }
}

void saveHighScore() {
    if (!gStorage.isMounted()) return;
    String dir;
    if (!gStorage.ensureAppDataDir(kAppId, dir)) return;

    JsonDocument doc;
    doc["high_score"] = gState.highScore;
    doc["best_sector"] = gState.bestSector;
    doc["muted"] = gState.muted;

    char buf[256];
    const size_t len = serializeJson(doc, buf, sizeof(buf));
    if (len == 0) return;

    const String path = dir + "/" + kSaveFileName;
    const String tmpPath = dir + "/save.tmp";
    {
        SpiBusLock lock(gStorage.spiMutex(), pdMS_TO_TICKS(800));
        if (!lock.locked()) return;
        File f = SD.open(tmpPath.c_str(), FILE_WRITE);
        if (!f) return;
        const size_t written = f.write(reinterpret_cast<const uint8_t*>(buf), len);
        f.close();
        if (written == len) {
            if (SD.exists(path.c_str())) SD.remove(path.c_str());
            SD.rename(tmpPath.c_str(), path.c_str());
            gState.highScoreDirty = false;
        }
    }
}

void externalRenderThunk(LovyanGFX& d, void* ctx) {
    if (!ctx) return;
    gRenderer.renderExternal(d, *static_cast<const GameState*>(ctx));
}

void exitToLauncher() {
    if (gState.highScoreDirty) {
        saveHighScore();
    }
    M5Cardputer.Speaker.stop();
    AppLifecycle::returnToLauncher();
}

InputState pollArcadeInput() {
    // Always call isChange() so M5Cardputer tracks release-to-zero cleanly.
    (void)M5Cardputer.Keyboard.isChange();
    const auto& ks = M5Cardputer.Keyboard.keysState();

    InputState in;
    bool fireHeld = ks.enter;
    bool pauseHeld = false;
    bool muteHeld = false;
    bool escHeld = false;

    // Check held character keys for zero-latency multi-key flight!
    for (char c : ks.word) {
        switch (c) {
            case ',': case 'a': case 'A': in.left = true; break;
            case '/': case 'd': case 'D': in.right = true; break;
            case ';': case 'w': case 'W': in.up = true; break;
            case '.': case 's': case 'S': in.down = true; break;
            case ' ': fireHeld = true; break;
            case 'p': case 'P': pauseHeld = true; break;
            case 'm': case 'M': muteHeld = true; break;
            case 'q': case 'Q': case '`': case 0x1B: escHeld = true; break;
            default: break;
        }
    }

    // Also support Fn+Escape / hardware ESC keycode if pressed
    if (ks.fn && ks.del) {
        escHeld = true;
    }

    // Edge-trigger discrete actions
    in.firePressed  = fireHeld && !gPrevFireHeld;
    in.pausePressed = pauseHeld && !gPrevPauseHeld;
    in.mutePressed  = muteHeld && !gPrevMuteHeld;
    in.exitPressed  = escHeld && !gPrevEscHeld;

    gPrevFireHeld  = fireHeld;
    gPrevPauseHeld = pauseHeld;
    gPrevMuteHeld  = muteHeld;
    gPrevEscHeld   = escHeld;

    return in;
}

} // namespace

void setup() {
    AppLifecycle::commitCooperativeRecovery();

    Serial.begin(115200);
    auto cfg = M5.config();
    cfg.internal_imu = false;
    cfg.internal_mic = false;
    cfg.internal_spk = true;
    M5Cardputer.begin(cfg, true);

    gSound.begin();

    // Preserve physically validated Cardputer ADV XL external ILI9341 invariants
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
    gState.sdMounted = gStorage.begin();
    gState.externalReady = gDisplay.isExternalReady();
    gDisplay.setActiveTarget(gState.externalReady ? DisplayTarget::External
                                                  : DisplayTarget::Internal);

    gRenderer.begin();
    loadHighScore();

    gState.rngState = static_cast<uint32_t>(esp_random() ^ 0x748F341Cu);
    gLastTickMs = millis();
    gLastIntDrawMs = gLastTickMs;

    Serial.printf("[yssy-freight] ready ext=%d sd=%d hi=%lu heap=%lu\n",
                  gState.externalReady ? 1 : 0,
                  gState.sdMounted ? 1 : 0,
                  static_cast<unsigned long>(gState.highScore),
                  static_cast<unsigned long>(ESP.getFreeHeap()));
}

void loop() {
    const uint32_t now = millis();
    M5Cardputer.update();

    if (M5Cardputer.BtnA.pressedFor(1500)) {
        exitToLauncher();
        return;
    }

    const InputState in = pollArcadeInput();
    if (in.exitPressed) {
        exitToLauncher();
        return;
    }

    const float dt = static_cast<float>(now - gLastTickMs) * 0.001f;
    gLastTickMs = now;

    const bool prevMuted = gState.muted;
    updateGame(gState, in, dt);
    if (gState.muted != prevMuted) {
        gSound.setMuted(gState.muted);
        gState.highScoreDirty = true;
    }

    // Consume pending non-blocking audio event
    if (gState.pendingSfx != GameState::SfxNone) {
        gSound.play(gState.pendingSfx, gState.pendingSfxArg);
        gState.pendingSfx = GameState::SfxNone;
    }
    gSound.update(now);

    // Save high score quietly when returning to GameOver or SectorClear
    if (gState.highScoreDirty && gState.sdMounted &&
        (gState.mode == GameMode::GameOver || gState.mode == GameMode::SectorClear)) {
        saveHighScore();
    }

    // Full-colour 16-bit external display render (5 seamless 320x48 DMA bands)
    if (gState.externalReady) {
        gDisplay.renderExternal(externalRenderThunk, &gState);
    }

    // Internal 240x135 cockpit instrument panel & live Botany Bay radar (~20 FPS)
    if (now - gLastIntDrawMs >= 50u) {
        gLastIntDrawMs = now;
        gRenderer.renderInternal(gDisplay.internal(), gState);
    }

    delay(1);
}
