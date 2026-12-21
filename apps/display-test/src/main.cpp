#include <Arduino.h>
#include <M5Cardputer.h>

#include "AppLifecycle.h"
#include "ConfigStore.h"
#include "DisplayManager.h"
#include "DisplayProfile.h"
#include "KeyboardManager.h"
#include "StorageManager.h"

using namespace cardputer_os;

namespace {

ConfigStore gConfig;
StorageManager gStorage;
DisplayManager gDisplay;
KeyboardManager gKeyboard;
DisplayProfile gProfile;
uint32_t gFrameCount = 0;

void drawInternalStatus() {
    auto& d = gDisplay.internal();
    d.fillScreen(TFT_BLACK);
    d.setTextSize(2);
    d.setTextColor(TFT_WHITE, TFT_DARKGREEN);
    d.fillRect(0, 0, d.width(), 20, TFT_DARKGREEN);
    d.setCursor(2, 2);
    d.print("Display test");
    d.setTextColor(TFT_WHITE, TFT_BLACK);
    d.setCursor(2, 26);
    d.print(gDisplay.isExternalReady() ? "Panel initialised" : "External off");
    d.setCursor(2, 48);
    d.print("R: Rotate");
    d.setCursor(2, 70);
    d.print("T: Test colours");
    d.setTextColor(TFT_YELLOW, TFT_BLACK);
    d.setCursor(2, 96);
    d.print("Q: Return");
}

}  // namespace

void setup() {
    // Cooperative recovery prototype: arm factory as next boot target early.
    // Note: does not protect against crashes before setup() runs.
    AppLifecycle::commitCooperativeRecovery();

    auto cfg = M5.config();
    M5Cardputer.begin(cfg, true);

    gKeyboard.begin();
    gConfig.loadFromNvs(gProfile);
    gProfile.external.enabled = true;
    gProfile.external.frequency = 40000000;
    gProfile.external.pins.dc = 6;
    gProfile.external.pins.rst = 3;
    gProfile.mode = DisplayMode::Independent;
    gProfile.internalRole = InternalDisplayRole::Status;
    gStorage.beginBus();
    gDisplay.begin(gProfile, gStorage.spiMutex());
    gStorage.begin();

    drawInternalStatus();
    if (gDisplay.isExternalReady()) {
        gDisplay.renderExternalTestPattern();
    }
}

void loop() {
    M5Cardputer.update();

    KeyEvent ev;
    if (gKeyboard.poll(ev)) {
        if (ev.action == KeyAction::Esc ||
            (ev.action == KeyAction::Char && (ev.ch == 'q' || ev.ch == 'Q'))) {
            AppLifecycle::returnToLauncher();
        } else if (ev.action == KeyAction::Char && (ev.ch == 'r' || ev.ch == 'R')) {
            if (gDisplay.isExternalReady()) {
                uint8_t nextRot = (gProfile.external.rotation + 1) % 8;
                gProfile.external.rotation = nextRot;
                gDisplay.setExternalRotation(nextRot);
                gDisplay.renderExternalTestPattern();
                drawInternalStatus();
            }
        } else if (ev.action == KeyAction::Char && (ev.ch == 't' || ev.ch == 'T')) {
            if (gDisplay.isExternalReady()) {
                gDisplay.renderExternalTestPattern();
            }
        }
    }

    ++gFrameCount;
    delay(15);
}
