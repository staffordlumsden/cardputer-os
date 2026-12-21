#include <Arduino.h>
#include <M5Cardputer.h>
#include <cstdio>
#include <cstring>

#include "AppLifecycle.h"
#include "ClockManager.h"
#include "ConfigStore.h"
#include "DisplayManager.h"
#include "DisplayProfile.h"
#include "KeyboardManager.h"
#include "LibSshTransport.h"
#include "NetworkManager.h"
#include "RemoteCastServer.h"
#include "StorageManager.h"
#include "TerminalController.h"
#include "TerminalRenderer.h"
#include "TerminalStorage.h"

using namespace cardputer_os;
using namespace terminal_app;

namespace {

ConfigStore gConfig;
StorageManager gStorage;
DisplayManager gDisplay;
KeyboardManager gKeyboard;
NetworkManager gNetwork;
RemoteCastServer gRemoteCast;
ClockManager gClock;
DisplayProfile gProfile;

LibSshTransport gTransport;
TerminalStorage gTermStorage;
TerminalController gController(gTransport);
TerminalRenderer gRenderer;

uint32_t gLastNetworkRevision = 0;
uint32_t gLastClockRefreshMs = 0;
uint32_t gLastConnectingAnimMs = 0;
uint32_t gLastBellCount = 0;
char gTimeText[8] = "--:--";

struct ExternalDrawJob {
    const TerminalController* ctrl;
    RenderContextInfo info;
    uint32_t dirtyRows;
    bool fullRedraw;
};

void externalRenderThunk(LovyanGFX& d, void* ctx) {
    if (!ctx) return;
    const ExternalDrawJob* job = static_cast<const ExternalDrawJob*>(ctx);
    gRenderer.renderExternal(d, *job->ctrl, job->info, job->dirtyRows, job->fullRedraw);
}

TerminalKeyInput convertKeyEvent(const KeyEvent& ev) {
    TerminalKeyInput out{};
    out.ch = ev.ch;
    out.fn = ev.fn;
    out.ctrl = ev.ctrl;
    out.shift = ev.shift;
    out.isRepeat = ev.isRepeat;
    switch (ev.action) {
        case KeyAction::Char: out.action = KeyInputAction::Char; break;
        case KeyAction::Up: out.action = KeyInputAction::Up; break;
        case KeyAction::Down: out.action = KeyInputAction::Down; break;
        case KeyAction::Left: out.action = KeyInputAction::Left; break;
        case KeyAction::Right: out.action = KeyInputAction::Right; break;
        case KeyAction::Enter: out.action = KeyInputAction::Enter; break;
        case KeyAction::Back: out.action = KeyInputAction::Back; break;
        case KeyAction::Esc: out.action = KeyInputAction::Esc; break;
        case KeyAction::Tab: out.action = KeyInputAction::Tab; break;
        case KeyAction::None:
        default: out.action = KeyInputAction::None; break;
    }
    return out;
}

void triggerVisualOrAudioBell() {
    // Brief subtle tone on bell without blocking render loop.
    M5Cardputer.Speaker.setVolume(40);
    M5Cardputer.Speaker.tone(1800.0f, 35);
}

}  // namespace

void setup() {
    AppLifecycle::commitCooperativeRecovery();

    Serial.begin(115200);
    auto cfg = M5.config();
    M5Cardputer.begin(cfg, true);

    gKeyboard.begin();
    gKeyboard.setRepeatTimings(350, 70);
    gClock.begin();

    gConfig.loadFromNvs(gProfile);
    gProfile.external.enabled = true;
    gProfile.external.frequency = 40000000;
    gProfile.external.pins.miso = -1;
    gProfile.external.pins.dc = 6;
    gProfile.external.pins.rst = 3;
    gProfile.mode = DisplayMode::Independent;
    gProfile.internalRole = InternalDisplayRole::Status;

    // Configure shared SPI3 bus mutex without blocking boot on SD availability.
    gStorage.beginBus();
    gDisplay.begin(gProfile, gStorage.spiMutex());
    gDisplay.enableMirror(true);
    if (gDisplay.isExternalReady()) {
        gDisplay.setActiveTarget(DisplayTarget::External);
    } else {
        gDisplay.setActiveTarget(DisplayTarget::Internal);
    }

    gNetwork.begin(true);
    gRemoteCast.begin(gDisplay, gKeyboard);
    if (gNetwork.connected()) {
        gRemoteCast.start();
    }
    gTransport.begin();

    gTermStorage.load(gController.profiles(), gController.settings());
    gController.setExternalDisplayReady(gDisplay.isExternalReady());
    gController.setWifiConnected(gNetwork.connected());

    gClock.formatTime(gTimeText, sizeof(gTimeText));
    gLastNetworkRevision = gNetwork.revision();
    gRenderer.invalidateAll();
    gController.markUiDirty();

    Serial.printf("[terminal] ready ext=%d free_heap=%lu\n",
                  gDisplay.isExternalReady() ? 1 : 0,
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
    gClock.update(gNetwork.connected());

    bool forceChromeRedraw = false;

    if (gNetwork.revision() != gLastNetworkRevision) {
        gLastNetworkRevision = gNetwork.revision();
        gController.setWifiConnected(gNetwork.connected());
        forceChromeRedraw = true;
    }

    if (now - gLastClockRefreshMs >= 1000u) {
        gLastClockRefreshMs = now;
        char nextTime[8] = {};
        gClock.formatTime(nextTime, sizeof(nextTime));
        if (std::strcmp(nextTime, gTimeText) != 0) {
            copyBounded(gTimeText, sizeof(gTimeText), nextTime);
            forceChromeRedraw = true;
        }
    }

    if (gController.screen() == TerminalScreen::Connecting &&
        now - gLastConnectingAnimMs >= 250u) {
        gLastConnectingAnimMs = now;
        gController.markUiDirty();
    }

    KeyEvent rawEv;
    if (gKeyboard.poll(rawEv)) {
        const TerminalKeyInput keyIn = convertKeyEvent(rawEv);
        gController.handleKey(keyIn, now);
    }

    gController.tick(now);

    if (gController.consumeToggleFocusRequested()) {
        gDisplay.toggleActiveTarget();
        forceChromeRedraw = true;
    }

    if (gController.consumePersistenceDirty()) {
        gTermStorage.save(gController.profiles(), gController.settings());
    }

    if (gController.consumeExitToLauncherRequested()) {
        gRemoteCast.stop();
        gTransport.requestDisconnect();
        gTransport.clearSecrets();
        gKeyboard.end();
        delay(60);
        AppLifecycle::returnToLauncher();
    }

    const uint32_t bellNow = gController.terminalBuffer().bellCount();
    if (bellNow != gLastBellCount) {
        gLastBellCount = bellNow;
        triggerVisualOrAudioBell();
    }

    TerminalBuffer& tb = gController.terminalBuffer();
    const bool uiDirty = gController.consumeUiDirty();
    const bool termDirty = (gController.screen() == TerminalScreen::Terminal) && tb.hasAnyDirty();

    if (uiDirty || termDirty || forceChromeRedraw) {
        const uint32_t dirtyRows = tb.dirtyRowMask();
        const bool fullRedraw =
            (gController.screen() != TerminalScreen::Terminal) || tb.isFullDirty();

        RenderContextInfo intInfo{};
        intInfo.timeText = gTimeText;
        intInfo.wifiConnected = gNetwork.connected();
        intInfo.externalReady = gDisplay.isExternalReady();
        intInfo.hasFocus = (gDisplay.activeTarget() == DisplayTarget::Internal) ||
                           !gDisplay.isExternalReady();
        intInfo.nowMs = now;

        auto& internalDisp = gDisplay.internal();
        internalDisp.startWrite();
        gRenderer.renderInternal(internalDisp, gController, intInfo, dirtyRows, fullRedraw);
        {
            char castBuf[22] = "CAST:OFF";
            if (gRemoteCast.running()) {
                std::snprintf(castBuf, sizeof(castBuf), "http://%s",
                              gNetwork.ipAddress().c_str());
            }
            internalDisp.setFont(&fonts::Font0);
            internalDisp.setTextWrap(false);
            internalDisp.setTextSize(1);
            internalDisp.setTextColor(
                gRemoteCast.running()
                    ? (gRemoteCast.clientCount() > 0 ? 0xFE6C : 0xFD80)
                    : 0xC3C3,
                0x0820);
            internalDisp.fillRect(114, 3, 122, 9, 0x0820);
            internalDisp.setCursor(114, 3);
            internalDisp.printf("%-20.20s", castBuf);
        }
        internalDisp.endWrite();

        if (gDisplay.isExternalReady()) {
            ExternalDrawJob job{};
            job.ctrl = &gController;
            job.info.timeText = gTimeText;
            job.info.wifiConnected = gNetwork.connected();
            job.info.externalReady = true;
            job.info.hasFocus = (gDisplay.activeTarget() == DisplayTarget::External);
            job.info.nowMs = now;
            job.dirtyRows = dirtyRows;
            job.fullRedraw = fullRedraw;
            gDisplay.renderExternal(externalRenderThunk, &job);
        }

        if (gController.screen() == TerminalScreen::Terminal) {
            tb.clearDirty();
        }
    }

    gRemoteCast.update();
    delay(5);
}
