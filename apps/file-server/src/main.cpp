#include <Arduino.h>
#include <M5Cardputer.h>
#include <algorithm>
#include <cstdio>
#include <cstring>

#include "AppLifecycle.h"
#include "ClockManager.h"
#include "ConfigStore.h"
#include "DisplayManager.h"
#include "DisplayProfile.h"
#include "FileServerManager.h"
#include "FileServerPath.h"
#include "KeyboardManager.h"
#include "NetworkManager.h"
#include "StorageManager.h"

using namespace cardputer_os;

namespace {

namespace int_colour {
constexpr uint16_t Peak = 0xFE6C;
constexpr uint16_t Main = 0xFD80;
constexpr uint16_t Mid = 0xC3C3;
constexpr uint16_t Off = 0x0820;
}  // namespace int_colour

namespace ext_colour {
constexpr uint16_t Peak = 0xFC00;
constexpr uint16_t Main = 0xFB20;
constexpr uint16_t Mid = 0xCA60;
constexpr uint16_t Grid = 0x38C0;
constexpr uint16_t Off = 0x0800;
}  // namespace ext_colour

ConfigStore gConfig;
StorageManager gStorage;
DisplayManager gDisplay;
KeyboardManager gKeyboard;
NetworkManager gNetwork;
ClockManager gClock;
FileServerManager gFileServer;
DisplayProfile gProfile;

bool gInternalNeedsRedraw = true;
bool gExternalNeedsRedraw = true;
uint32_t gLastNetworkRevision = 0;
uint32_t gLastClockRevision = 0;
uint32_t gLastFileServerRevision = 0;
uint32_t gLastClockRefreshMs = 0;
char gTimeText[8] = "--:--";
uint64_t gSdUsedBytes = 0;
uint64_t gSdTotalBytes = 0;
bool gSdStatsValid = false;
uint32_t gLastStatsTransferCount = 0;

void refreshSdStats() {
    if (!gStorage.isMounted()) {
        gSdUsedBytes = 0;
        gSdTotalBytes = 0;
        gSdStatsValid = false;
        return;
    }
    SpiBusLock lock(gStorage.spiMutex(), pdMS_TO_TICKS(2000));
    if (!lock.locked()) return;
    gSdTotalBytes = gStorage.totalBytes();
    gSdUsedBytes = gStorage.usedBytes();
    gSdStatsValid = true;
}

void drawBoundedSsid(LovyanGFX& d, const char* ssid, size_t maxChars) {
    char shortened[33] = {0};
    if (ssid) {
        std::strncpy(shortened, ssid, std::min(maxChars, sizeof(shortened) - 1));
    }
    d.print(shortened);
}

void drawInternal() {
    auto& d = gDisplay.internal();
    d.startWrite();
    d.fillScreen(int_colour::Off);
    d.setTextSize(1);
    d.setTextColor(int_colour::Peak, int_colour::Off);
    d.setCursor(8, 8);
    d.print("ADV FILE SERVER");
    d.setTextColor(int_colour::Mid, int_colour::Off);
    d.setCursor(164, 8);
    d.printf("%s [%s]", gTimeText, gClock.sourceLabel());
    d.drawFastHLine(0, 20, d.width(), int_colour::Mid);

    d.setTextColor(int_colour::Main, int_colour::Off);
    d.setCursor(8, 32);
    if (!gNetwork.connected()) {
        d.print(gNetwork.state() == NetworkState::Connecting ? "WIFI: CONNECTING..."
                                                            : "WIFI: NOT CONNECTED");
        d.setTextColor(int_colour::Mid, int_colour::Off);
        d.setCursor(8, 52);
        d.print("R RETRY WIFI");
    } else if (!gStorage.isMounted()) {
        d.printf("http://%s/", gNetwork.ipAddress().c_str());
        d.setTextColor(int_colour::Peak, int_colour::Off);
        d.setCursor(8, 52);
        d.print("SD: NOT MOUNTED  (R RETRY)");
    } else {
        d.printf("http://%s/", gNetwork.ipAddress().c_str());
        d.setCursor(8, 52);
        if (gFileServer.requireAccessCode()) {
            d.setTextColor(int_colour::Peak, int_colour::Off);
            d.printf("CODE: %s", gFileServer.accessCode());
        } else {
            d.setTextColor(int_colour::Mid, int_colour::Off);
            d.print("OPEN LAN (NO CODE)");
        }
        d.setTextColor(int_colour::Mid, int_colour::Off);
        d.setCursor(8, 72);
        d.printf("LAST: %s", gFileServer.lastEvent());
    }

    d.drawFastHLine(0, 114, d.width(), int_colour::Mid);
    d.setTextColor(int_colour::Main, int_colour::Off);
    d.setCursor(8, 121);
    d.print("C CODE  O OPEN  X CANCEL  Q/ESC LAUNCHER");
    d.endWrite();
    gInternalNeedsRedraw = false;
}

void externalRenderer(LovyanGFX& d, void*) {
    d.fillScreen(ext_colour::Off);
    d.setTextSize(1);
    d.setTextColor(ext_colour::Main, ext_colour::Off);
    d.setCursor(8, 5);
    d.print("FILES / SD SERVER");
    d.setTextColor(ext_colour::Mid, ext_colour::Off);
    d.setCursor(226, 5);
    d.printf("%s [%s]", gTimeText, gClock.sourceLabel());
    d.drawFastHLine(0, 17, d.width(), ext_colour::Mid);
    d.drawRect(0, 0, d.width(), d.height(), ext_colour::Peak);

    auto drawFooter = [&d](const char* text) {
        d.drawFastHLine(0, 222, d.width(), ext_colour::Mid);
        d.fillRect(1, 223, d.width() - 2, 16, ext_colour::Off);
        d.setTextSize(1);
        d.setTextColor(ext_colour::Main, ext_colour::Off);
        d.setCursor(8, 228);
        d.print(text);
    };

    if (!gNetwork.connected()) {
        d.setTextColor(ext_colour::Peak, ext_colour::Off);
        d.setCursor(16, 48);
        d.print(gNetwork.state() == NetworkState::Connecting ? "[--] CONNECTING TO SAVED WIFI"
                                                            : "[!] WIFI NOT CONNECTED");
        d.setTextColor(ext_colour::Main, ext_colour::Off);
        d.setCursor(16, 72);
        if (gNetwork.hasSavedCredentials()) {
            drawBoundedSsid(d, gNetwork.connectedSsid(), 28);
        } else {
            d.print("CONFIGURE WIFI IN ADV CONSOLE NETWORK");
        }
        drawFooter("R RETRY  Q/ESC RETURN TO LAUNCHER");
        return;
    }

    if (!gStorage.isMounted()) {
        d.setTextColor(ext_colour::Peak, ext_colour::Off);
        d.setCursor(16, 56);
        d.print("[!] NO SD CARD MOUNTED");
        d.setTextColor(ext_colour::Mid, ext_colour::Off);
        d.setCursor(16, 78);
        d.print("INSERT MICROSD AND PRESS R TO RETRY");
        drawFooter("R RETRY SD  Q/ESC RETURN TO LAUNCHER");
        return;
    }

    const FileServerState state = gFileServer.state();
    d.setTextColor(state == FileServerState::Uploading || state == FileServerState::Downloading
                       ? ext_colour::Peak
                       : ext_colour::Main,
                   ext_colour::Off);
    d.setCursor(12, 26);
    if (state == FileServerState::Uploading) d.print("[>>] UPLOADING FILE");
    else if (state == FileServerState::Downloading) d.print("[<<] DOWNLOADING FILE");
    else if (state == FileServerState::Error) d.print("[ERR] SERVER ERROR");
    else d.print("[OK] SERVER LISTENING");

    d.setTextColor(ext_colour::Mid, ext_colour::Off);
    d.setCursor(172, 26);
    drawBoundedSsid(d, gNetwork.connectedSsid(), 17);

    d.drawRect(12, 40, 296, 36, ext_colour::Mid);
    char url[48] = {0};
    std::snprintf(url, sizeof(url), "http://%s/", gNetwork.ipAddress().c_str());
    d.setTextSize(2);
    d.setTextColor(ext_colour::Peak, ext_colour::Off);
    d.setCursor(20, 50);
    d.print(url);

    d.drawRect(12, 82, 296, 26, ext_colour::Mid);
    d.setTextSize(1);
    d.setCursor(20, 91);
    if (gFileServer.requireAccessCode()) {
        d.setTextColor(ext_colour::Main, ext_colour::Off);
        d.print("ACCESS CODE  ");
        d.setTextColor(ext_colour::Peak, ext_colour::Off);
        d.print(gFileServer.accessCode());
    } else {
        d.setTextColor(ext_colour::Mid, ext_colour::Off);
        d.print("ACCESS       OPEN LAN (NO CODE)");
    }

    char usedBuf[20] = {0};
    char totalBuf[20] = {0};
    if (gSdStatsValid) {
        formatByteSize(gSdUsedBytes, usedBuf, sizeof(usedBuf));
        formatByteSize(gSdTotalBytes, totalBuf, sizeof(totalBuf));
    } else {
        std::strncpy(usedBuf, "--", sizeof(usedBuf) - 1);
        std::strncpy(totalBuf, "--", sizeof(totalBuf) - 1);
    }
    d.setTextColor(ext_colour::Mid, ext_colour::Off);
    d.setCursor(12, 116);
    d.printf("SD %s / %s", usedBuf, totalBuf);
    d.setCursor(228, 116);
    d.printf("XFER %lu", static_cast<unsigned long>(gFileServer.transferCount()));

    d.drawRect(12, 132, 296, 78, ext_colour::Grid);
    if (state == FileServerState::Uploading || state == FileServerState::Downloading) {
        d.setTextColor(ext_colour::Main, ext_colour::Off);
        d.setCursor(20, 142);
        char shortName[38] = {0};
        std::strncpy(shortName, gFileServer.activeFile(), sizeof(shortName) - 1);
        d.print(shortName);

        char doneBuf[20] = {0};
        formatByteSize(gFileServer.transferDone(), doneBuf, sizeof(doneBuf));
        d.setTextColor(ext_colour::Peak, ext_colour::Off);
        d.setCursor(20, 160);
        if (gFileServer.transferTotal() > 0) {
            char totBuf[20] = {0};
            formatByteSize(gFileServer.transferTotal(), totBuf, sizeof(totBuf));
            const uint64_t pct = (gFileServer.transferDone() * 100ULL) / gFileServer.transferTotal();
            d.printf("%s / %s (%llu%%)", doneBuf, totBuf, static_cast<unsigned long long>(pct));
            d.drawRect(20, 176, 280, 12, ext_colour::Mid);
            const int fillW = static_cast<int>((276ULL * gFileServer.transferDone()) / gFileServer.transferTotal());
            if (fillW > 0) d.fillRect(22, 178, std::min(276, fillW), 8, ext_colour::Main);
        } else {
            d.printf("TRANSFERRED: %s", doneBuf);
            d.drawRect(20, 176, 280, 12, ext_colour::Mid);
            d.fillRect(22, 178, 84, 8, ext_colour::Main);
        }
        d.setTextColor(ext_colour::Mid, ext_colour::Off);
        d.setCursor(20, 194);
        d.print("PRESS X TO CANCEL TRANSFER");
    } else {
        d.setTextColor(ext_colour::Main, ext_colour::Off);
        d.setCursor(20, 144);
        char shortEv[42] = {0};
        std::strncpy(shortEv, gFileServer.lastEvent(), sizeof(shortEv) - 1);
        d.printf("LAST: %s", shortEv);
        d.setTextColor(ext_colour::Mid, ext_colour::Off);
        d.setCursor(20, 166);
        d.print("C NEW ACCESS CODE   O TOGGLE OPEN LAN");
        d.setCursor(20, 184);
        d.print("HTTP LAN SERVER FOR TRUSTED NETWORKS");
    }

    drawFooter("C CODE  O OPEN  X CANCEL  Q/ESC LAUNCHER");
}

void drawExternal() {
    if (gDisplay.isExternalReady()) gDisplay.renderExternal(externalRenderer, nullptr);
    gExternalNeedsRedraw = false;
}

bool startFileServerWithDiagnostics() {
    if (!gFileServer.start()) {
        Serial.printf("[files] start failed: %s\n", gFileServer.lastError());
        return false;
    }
    Serial.printf("[files] listening url=http://%s/ auth=%s code=%s\n",
                  gNetwork.ipAddress().c_str(),
                  gFileServer.requireAccessCode() ? "required" : "open",
                  gFileServer.accessCode());
    return true;
}

}  // namespace

void setup() {
    AppLifecycle::commitCooperativeRecovery();

    Serial.begin(115200);
    auto cfg = M5.config();
    M5Cardputer.begin(cfg, true);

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
    gStorage.begin();
    refreshSdStats();
    gFileServer.begin(gStorage);
    gNetwork.begin(true);

    gClock.formatTime(gTimeText, sizeof(gTimeText));
    gLastNetworkRevision = gNetwork.revision();
    gLastClockRevision = gClock.revision();
    gLastFileServerRevision = gFileServer.revision();
}

void loop() {
    M5Cardputer.update();
    gNetwork.update();
    gClock.update(gNetwork.connected());

    if (gNetwork.connected() && gStorage.isMounted() && !gFileServer.running()) {
        startFileServerWithDiagnostics();
        gInternalNeedsRedraw = true;
        gExternalNeedsRedraw = true;
    } else if (!gNetwork.connected() && gFileServer.running()) {
        gFileServer.stop();
        gInternalNeedsRedraw = true;
        gExternalNeedsRedraw = true;
    }
    gFileServer.update();

    if (gNetwork.revision() != gLastNetworkRevision) {
        gLastNetworkRevision = gNetwork.revision();
        gInternalNeedsRedraw = true;
        gExternalNeedsRedraw = true;
    }
    if (gClock.revision() != gLastClockRevision) {
        gLastClockRevision = gClock.revision();
        gExternalNeedsRedraw = true;
    }
    if (gStorage.isMounted() && !gSdStatsValid) {
        refreshSdStats();
        gExternalNeedsRedraw = true;
    }
    if (gFileServer.transferCount() != gLastStatsTransferCount) {
        gLastStatsTransferCount = gFileServer.transferCount();
        refreshSdStats();
        gExternalNeedsRedraw = true;
    }
    if (gFileServer.revision() != gLastFileServerRevision) {
        gLastFileServerRevision = gFileServer.revision();
        gInternalNeedsRedraw = true;
        gExternalNeedsRedraw = true;
    }

    const uint32_t now = millis();
    if (now - gLastClockRefreshMs >= 1000) {
        gLastClockRefreshMs = now;
        char nextTime[8] = {0};
        gClock.formatTime(nextTime, sizeof(nextTime));
        if (std::strcmp(nextTime, gTimeText) != 0) {
            std::strncpy(gTimeText, nextTime, sizeof(gTimeText) - 1);
            gTimeText[sizeof(gTimeText) - 1] = '\0';
            gInternalNeedsRedraw = true;
            gExternalNeedsRedraw = true;
        }
    }

    KeyEvent ev;
    if (gKeyboard.poll(ev)) {
        if (ev.action == KeyAction::Esc ||
            (ev.action == KeyAction::Char && (ev.ch == 'q' || ev.ch == 'Q'))) {
            gFileServer.stop();
            AppLifecycle::returnToLauncher();
        } else if (ev.action == KeyAction::Char) {
            if (ev.ch == 'c' || ev.ch == 'C') {
                gFileServer.regenerateAccessCode();
            } else if (ev.ch == 'o' || ev.ch == 'O') {
                gFileServer.setRequireAccessCode(!gFileServer.requireAccessCode());
            } else if (ev.ch == 'x' || ev.ch == 'X') {
                gFileServer.requestCancel();
            } else if (ev.ch == 'r' || ev.ch == 'R') {
                if (!gNetwork.connected() && gNetwork.hasSavedCredentials()) gNetwork.begin(true);
                if (!gStorage.isMounted()) gStorage.begin();
            }
            gInternalNeedsRedraw = true;
            gExternalNeedsRedraw = true;
        }
    }

    if (gInternalNeedsRedraw) drawInternal();
    if (gExternalNeedsRedraw) drawExternal();
    delay(10);
}
