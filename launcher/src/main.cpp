#include <Arduino.h>
#include <M5Cardputer.h>
#include <esp_sleep.h>
#include <algorithm>
#include <cstdio>
#include <cstring>

#include "AppInstaller.h"
#include "AppManifest.h"
#include "BleKeyboardManager.h"
#include "CardputerModel3D.h"
#include "ClockManager.h"
#include "ConfigStore.h"
#include "DisplayManager.h"
#include "DisplayProfile.h"
#include "KeyboardManager.h"
#include "NetworkManager.h"
#include "PhosphorUi.h"
#include "PowerDialogState.h"
#include "StorageManager.h"
#include "UsbMassStorageManager.h"

using namespace cardputer_os;
using namespace adv_console_ui;

namespace {

// The external panel needs a warmer calibration than the internal ST7789.
// These are orange-only RGB565 values; the internal phosphor palette is unchanged.
namespace ext_colour {
constexpr uint16_t Peak = 0xFC00;
constexpr uint16_t Main = 0xFB20;
constexpr uint16_t Mid = 0xCA60;
constexpr uint16_t Dim = 0x7980;
constexpr uint16_t Grid = 0x38C0;
constexpr uint16_t Off = 0x0800;
constexpr uint16_t Black = 0x0000;
}  // namespace ext_colour

enum class ActiveTool : uint8_t { Launcher = 0, Network, Usb, Apps, Bluetooth, Power };

ConfigStore gConfig;
StorageManager gStorage;
DisplayManager gDisplay;
KeyboardManager gKeyboard;
NetworkManager gNetwork;
ClockManager gClock;
UsbMassStorageManager gUsb;
AppInstaller gInstaller;
DisplayProfile gProfile;

ActiveTool gActiveTool = ActiveTool::Launcher;
PowerDialogState gPowerDialog;
int gSelectedIcon = 0;
size_t gNetworkSelection = 0;
size_t gNetworkScroll = 0;
size_t gAppSelection = 0;
size_t gAppScroll = 0;
size_t gBleSelection = 0;
size_t gBleScroll = 0;
InstallPhase gInstallPhase = InstallPhase::Idle;
char gInstallAppName[49] = {0};
char gDirectLaunchError[80] = {0};
uint32_t gInstallDoneBytes = 0;
uint32_t gInstallTotalBytes = 0;
bool gEnteringPassword = false;
char gPendingSsid[33] = {0};
char gPassword[NetworkManager::kMaxPasswordLength + 1] = {0};
size_t gPasswordLength = 0;

bool gInternalHeaderNeedsRedraw = true;
bool gInternalBodyNeedsRedraw = true;
bool gExternalNeedsRedraw = true;
bool gExternalStandbyAnimRedraw = false;
uint32_t gLastNetworkRevision = 0;
uint32_t gLastClockRevision = 0;
uint32_t gLastUsbRevision = 0;
uint32_t gLastBleRevision = 0;
bool gLastBleHeaderActive = false;
uint32_t gLastStatusRefreshMs = 0;
uint32_t gLastImuMs = 0;
int gBatteryLevel = -1;
int gBatterySegments = -1;
char gTimeText[8] = "--:--";
bool gUsbExitWarning = false;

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

LGFX_Sprite gStandbySprite{};
bool gStandbySpriteReady = false;
LauncherImuState gLauncherImu{};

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

void copySsid(char* destination, size_t capacity, const char* source) {
    if (!destination || capacity == 0) return;
    if (!source) {
        destination[0] = '\0';
        return;
    }
    std::strncpy(destination, source, capacity - 1);
    destination[capacity - 1] = '\0';
}

const char* signalBars(int32_t rssi) {
    if (rssi >= -55) return "||||";
    if (rssi >= -67) return "||| ";
    if (rssi >= -75) return "||  ";
    return "|   ";
}

void formatStorageSize(uint64_t bytes, char* out, size_t capacity) {
    if (!out || capacity == 0) return;
    if (bytes < 1024ULL) {
        std::snprintf(out, capacity, "%llu B", static_cast<unsigned long long>(bytes));
    } else if (bytes < 1024ULL * 1024ULL) {
        std::snprintf(out, capacity, "%.1f KB", static_cast<double>(bytes) / 1024.0);
    } else {
        std::snprintf(out, capacity, "%.1f MB",
                      static_cast<double>(bytes) / (1024.0 * 1024.0));
    }
}

void markFocusForRedraw() {
    gInternalBodyNeedsRedraw = true;
    gExternalNeedsRedraw = true;
}

void drawInternal() {
    auto& d = gDisplay.internal();
    d.startWrite();
    if (gInternalHeaderNeedsRedraw) {
        auto& ble = BleKeyboardManager::instance();
        const bool btActive = ble.isConnected() || ble.isEnabled();
        drawInternalHeader(d, gTimeText, gBatteryLevel, gNetwork.radioEnabled(), btActive);
        gLastBleHeaderActive = btActive;
        gInternalHeaderNeedsRedraw = false;
    }
    if (gInternalBodyNeedsRedraw) {
        if (gActiveTool == ActiveTool::Power) {
            drawInternalPowerDialog(d, gPowerDialog.isYesSelected());
        } else if (!gDisplay.isExternalReady() && gActiveTool == ActiveTool::Apps) {
            d.fillRect(0, 49, d.width(), d.height() - 49, colour::Off);
            d.setTextSize(1);
            d.setTextColor(colour::Peak, colour::Off);
            d.setCursor(8, 56);
            d.print("APPS / SD INSTALLER");
            d.setTextColor(colour::Main, colour::Off);
            d.setCursor(8, 72);
            if (gInstallPhase == InstallPhase::ErasingAndWriting ||
                gInstallPhase == InstallPhase::VerifyingReadback) {
                d.print(gInstallPhase == InstallPhase::VerifyingReadback
                            ? "VERIFYING OTA_0..."
                            : "WRITING OTA_0...");
                d.setCursor(8, 88);
                if (gInstallTotalBytes > 0) {
                    d.printf("%lu%%", static_cast<unsigned long>((static_cast<uint64_t>(gInstallDoneBytes) * 100ULL) / gInstallTotalBytes));
                }
            } else if (gDirectLaunchError[0] != '\0') {
                d.print("[ERR] DIRECT LAUNCH");
                char shortError[36] = {0};
                std::strncpy(shortError, gDirectLaunchError, sizeof(shortError) - 1);
                d.setCursor(8, 88);
                d.print(shortError);
            } else if (!gStorage.isMounted()) {
                d.print("SD: NOT MOUNTED");
            } else if (gInstaller.count() == 0) {
                d.print("NO PACKAGES IN /apps/");
            } else {
                const CatalogueEntry* entry = gInstaller.entryAt(gAppSelection);
                if (entry) {
                    char shortName[28] = {0};
                    std::strncpy(shortName, entry->manifest.name, sizeof(shortName) - 1);
                    d.print(shortName);
                    d.setCursor(8, 88);
                    d.printf("%s  [%s]", entry->manifest.version, entry->valid ? (entry->installedInOta0 ? "RUN" : "OK") : "ERR");
                }
            }
            d.setTextColor(colour::Mid, colour::Off);
            d.setCursor(8, 116);
            d.print("UP/DN SEL  ENT INST  ESC HOME");
        } else if (!gDisplay.isExternalReady() && gActiveTool == ActiveTool::Bluetooth) {
            auto& ble = BleKeyboardManager::instance();
            const BleKeyboardState st = ble.state();
            d.fillRect(0, 49, d.width(), d.height() - 49, colour::Off);
            d.setTextSize(1);
            d.setTextColor(colour::Peak, colour::Off);
            d.setCursor(8, 56);
            d.print("BLUETOOTH / KEYBOARD");
            d.setTextColor(colour::Main, colour::Off);
            d.setCursor(8, 72);
            if (st == BleKeyboardState::Scanning) {
                d.printf("SCANNING... (%u FOUND)", static_cast<unsigned>(ble.deviceCount()));
            } else if (st == BleKeyboardState::PairingPin) {
                d.printf("TYPE PIN: %06lu + ENT",
                         static_cast<unsigned long>(ble.activePasskey()));
            } else if (st == BleKeyboardState::Connecting) {
                d.print("CONNECTING...");
            } else if (ble.isConnected()) {
                char name[33] = {0};
                ble.copyConnectedName(name, sizeof(name));
                d.printf("OK: %.24s", name);
            } else if (ble.deviceCount() > 0) {
                BleScannedDevice dev;
                if (ble.copyDeviceAt(gBleSelection, dev)) {
                    d.printf("> %.26s", dev.name);
                    d.setCursor(8, 88);
                    d.setTextColor(colour::Mid, colour::Off);
                    d.print(dev.address);
                }
            } else {
                d.print("NO BLE KEYBOARDS FOUND");
            }
            d.setTextColor(colour::Mid, colour::Off);
            d.setCursor(8, 116);
            d.print("UP/DN SEL  ENT PAIR  R SCAN  ESC");
        } else {
            drawLauncherCarousel(d, gSelectedIcon,
                                 gDisplay.activeTarget() == DisplayTarget::Internal);
        }
        gInternalBodyNeedsRedraw = false;
    }
    d.endWrite();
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
    d.drawRect(0, 0, d.width(), d.height(),
               gDisplay.activeTarget() == DisplayTarget::External
                   ? ext_colour::Peak : ext_colour::Grid);
}

void drawExternalFooter(LovyanGFX& d, const char* text) {
    d.drawFastHLine(0, 222, d.width(), ext_colour::Mid);
    d.fillRect(1, 223, d.width() - 2, 16, ext_colour::Off);
    d.setTextSize(1);
    d.setTextColor(ext_colour::Main, ext_colour::Off);
    d.setCursor(8, 228);
    d.print(text);
}

void drawBoundedSsid(LovyanGFX& d, const char* ssid, size_t maxCharacters) {
    char shortened[33] = {0};
    if (ssid) {
        std::strncpy(shortened, ssid, std::min(maxCharacters, sizeof(shortened) - 1));
    }
    d.print(shortened);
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
    projectCardputerAdv3D(gLauncherImu.pitchDeg,
                          gLauncherImu.rollDeg,
                          gLauncherImu.yawDeg,
                          gLauncherImu.swayX,
                          gLauncherImu.swayY,
                          ox + 166,
                          oy + 110,
                          68.0f,
                          model);

    for (size_t i = 0; i < model.count; ++i) {
        const ModelSegment& s = model.segments[i];
        d.drawLine(s.a.x, s.a.y, s.b.x, s.b.y, col(static_cast<StandbyPalIdx>(s.tone)));
    }

    // Standby title & hints pinned cleanly to the top-left corner.
    d.fillRect(ox + 2, oy + 2, 168, 54, col(kSbOff));
    d.setTextSize(2);
    d.setTextColor(col(kSbPeak), col(kSbOff));
    d.setCursor(ox + 4, oy + 3);
    d.print("ADV CONSOLE");

    d.setTextSize(1);
    d.setTextColor(col(kSbMid), col(kSbOff));
    d.setCursor(ox + 4, oy + 23);
    d.print("SELECT A TOOL ON THE");
    d.setCursor(ox + 4, oy + 33);
    d.print("INTERNAL DISPLAY");
    d.setTextColor(col(kSbMain), col(kSbOff));
    d.setCursor(ox + 4, oy + 45);
    d.print("TAB SWITCHES KEYBOARD FOCUS");

    // Compact bottom-right hardware tag.
    d.setTextSize(1);
    d.setTextColor(col(kSbDim), col(kSbOff));
    d.setCursor(ox + w - 106, oy + h - 13);
    d.print(gLauncherImu.available ? "CARDPUTER ADV 3D" : "ADV 3D [NO IMU]");
}

void pushStandbySprite(LovyanGFX& d) {
    if (gStandbySpriteReady) {
        drawStandbyContent(gStandbySprite, true);
        gStandbySprite.pushSprite(&d, kStandbySpriteX, kStandbySpriteY);
    } else {
        drawStandbyContent(d, false);
    }
}

void drawExternalLauncher(LovyanGFX& d) {
    drawExternalFrame(d, "ADV CONSOLE");
    pushStandbySprite(d);
    drawExternalFooter(d, "TAB INTERNAL   R ZERO YAW");
}

void drawComputerGlyph(LovyanGFX& d, int x, int y, uint16_t color) {
    d.drawRect(x, y, 72, 48, color);
    d.drawRect(x + 5, y + 5, 62, 35, color);
    d.drawFastVLine(x + 30, y + 48, 10, color);
    d.drawFastVLine(x + 42, y + 48, 10, color);
    d.drawFastHLine(x + 22, y + 58, 28, color);
}

void drawUsbTool(LovyanGFX& d) {
    drawExternalFrame(d, "USB / SD CARD");

    const UsbStorageState state = gUsb.state();
    const bool processing = state == UsbStorageState::WaitingForHost;
    const bool connected = state == UsbStorageState::Connected;
    drawUsbGlyph(d, 28, 67, 2, connected ? ext_colour::Peak : ext_colour::Main);
    drawComputerGlyph(d, 220, 70, connected ? ext_colour::Peak : ext_colour::Main);

    constexpr int kDashCount = 8;
    constexpr int kDashWidth = 9;
    constexpr int kDashGap = 5;
    constexpr int kDashStartX = 94;
    constexpr int kDashY = 101;
    for (int i = 0; i < kDashCount; ++i) {
        uint16_t color = connected ? ext_colour::Main : ext_colour::Dim;
        if (processing && i == gUsb.animationPhase()) color = ext_colour::Peak;
        d.drawFastHLine(kDashStartX + i * (kDashWidth + kDashGap), kDashY,
                        kDashWidth, color);
    }

    d.setTextSize(2);
    d.setTextColor(state == UsbStorageState::Error ? ext_colour::Peak
                                                   : ext_colour::Main,
                   ext_colour::Off);
    const char* status = gUsb.statusText();
    const int statusWidth = static_cast<int>(std::strlen(status)) * 12;
    d.setCursor((d.width() - statusWidth) / 2, 154);
    d.print(status);

    d.setTextSize(1);
    d.setTextColor(ext_colour::Mid, ext_colour::Off);
    if (state == UsbStorageState::Error) {
        d.setCursor(16, 184);
        d.print(gUsb.lastError());
    } else if (gUsbExitWarning && connected) {
        d.setTextColor(ext_colour::Peak, ext_colour::Off);
        d.setCursor(49, 184);
        d.print("EJECT ADV CONSOLE SD ON THE MAC FIRST");
    } else if (connected) {
        d.setCursor(58, 184);
        d.print("SD CARD IS OWNED BY THE CONNECTED MAC");
    } else if (processing) {
        d.setCursor(64, 184);
        d.print("WAITING FOR THE MAC TO MOUNT THE CARD");
    } else if (state == UsbStorageState::Ejected) {
        d.setCursor(61, 184);
        d.print("SAFE TO DISCONNECT OR RETURN HOME");
    }

    if (connected) drawExternalFooter(d, "EJECT ON MAC BEFORE ESC  TAB INTERNAL");
    else if (state == UsbStorageState::Ejected)
        drawExternalFooter(d, "ENTER RECONNECT  ESC HOME  TAB INTERNAL");
    else if (state == UsbStorageState::Error)
        drawExternalFooter(d, "ENTER RETRY  ESC HOME  TAB INTERNAL");
    else drawExternalFooter(d, "ESC HOME  TAB INTERNAL");
}

void drawPasswordEditor(LovyanGFX& d) {
    drawExternalFrame(d, "NETWORK / PASSWORD");
    d.setTextColor(ext_colour::Main, ext_colour::Off);
    d.setCursor(12, 32);
    d.print("SSID");
    d.setTextColor(ext_colour::Peak, ext_colour::Off);
    d.setCursor(76, 32);
    d.print(gPendingSsid);
    d.setTextColor(ext_colour::Main, ext_colour::Off);
    d.setCursor(12, 58);
    d.print("PASSWORD");
    d.drawRect(12, 72, 296, 28, ext_colour::Mid);
    d.setCursor(19, 82);
    const size_t first = gPasswordLength > 42 ? gPasswordLength - 42 : 0;
    for (size_t i = first; i < gPasswordLength; ++i) d.print('*');
    const int cursorX = 19 + static_cast<int>(gPasswordLength - first) * 6;
    d.fillRect(cursorX, 81, 5, 9, ext_colour::Peak);
    d.setTextColor(ext_colour::Mid, ext_colour::Off);
    d.setCursor(12, 116);
    d.printf("%u / %u CHARACTERS", static_cast<unsigned>(gPasswordLength),
             static_cast<unsigned>(NetworkManager::kMaxPasswordLength));
    d.setCursor(12, 136);
    d.print("PASSWORD IS SAVED IN DEVICE NVS");
    drawExternalFooter(d, "TYPE  ENTER CONNECT  DEL ERASE  ESC BACK");
}

void drawNetworkList(LovyanGFX& d) {
    drawExternalFrame(d, "NETWORK / AVAILABLE WIFI");
    const NetworkState state = gNetwork.state();
    if (state == NetworkState::Scanning) {
        d.setTextSize(2);
        d.setTextColor(ext_colour::Main, ext_colour::Off);
        d.setCursor(76, 92);
        d.print("SCANNING...");
        d.setTextSize(1);
        d.setTextColor(ext_colour::Mid, ext_colour::Off);
        d.setCursor(76, 118);
        d.print("RADIO ACTIVE");
        drawExternalFooter(d, "ESC BACK  TAB INTERNAL");
        return;
    }
    if (state == NetworkState::Connecting) {
        d.setTextColor(ext_colour::Main, ext_colour::Off);
        d.setCursor(16, 52);
        d.print("CONNECTING TO");
        d.setTextSize(2);
        d.setCursor(16, 72);
        drawBoundedSsid(d, gNetwork.connectedSsid(), 24);
        d.setTextSize(1);
        drawExternalFooter(d, "ESC BACK  TAB INTERNAL");
        return;
    }
    if (gNetwork.connected() && state != NetworkState::ScanReady) {
        d.setTextColor(ext_colour::Main, ext_colour::Off);
        d.setCursor(16, 42);
        d.print("[OK] CONNECTED");
        d.setTextSize(2);
        d.setCursor(16, 62);
        drawBoundedSsid(d, gNetwork.connectedSsid(), 24);
        d.setTextSize(1);
        d.setTextColor(ext_colour::Mid, ext_colour::Off);
        d.setCursor(16, 94);
        d.printf("IP ADDRESS  %s", gNetwork.ipAddress().c_str());
        d.setCursor(16, 112);
        d.printf("CLOCK       [%s]", gClock.sourceLabel());
        d.setCursor(16, 130);
        d.print("S SCAN AGAIN   F FORGET NETWORK");
        drawExternalFooter(d, "S SCAN  F FORGET  ESC BACK  TAB INT");
        return;
    }
    if (state == NetworkState::Failed) {
        d.setTextColor(ext_colour::Peak, ext_colour::Off);
        d.setCursor(16, 52);
        d.print("[ERR] NETWORK OPERATION FAILED");
        d.setTextColor(ext_colour::Main, ext_colour::Off);
        d.setCursor(16, 76);
        d.print(gNetwork.lastError());
        d.setTextColor(ext_colour::Mid, ext_colour::Off);
        d.setCursor(16, 104);
        d.print("PRESS ENTER TO SCAN AGAIN");
        drawExternalFooter(d, "ENTER RETRY  ESC BACK  TAB INTERNAL");
        return;
    }

    const size_t count = gNetwork.networkCount();
    if (count == 0) {
        d.setTextColor(ext_colour::Main, ext_colour::Off);
        d.setCursor(16, 60);
        d.print("[--] NO NETWORKS FOUND");
        d.setTextColor(ext_colour::Mid, ext_colour::Off);
        d.setCursor(16, 82);
        d.print("PRESS R TO RESCAN");
        drawExternalFooter(d, "R RESCAN  ESC BACK  TAB INTERNAL");
        return;
    }

    constexpr size_t kVisibleRows = 11;
    if (gNetworkSelection < gNetworkScroll) gNetworkScroll = gNetworkSelection;
    else if (gNetworkSelection >= gNetworkScroll + kVisibleRows)
        gNetworkScroll = gNetworkSelection - kVisibleRows + 1;

    d.setTextColor(ext_colour::Mid, ext_colour::Off);
    d.setCursor(12, 24);
    d.print("  SSID                         SIG  SEC");
    for (size_t row = 0; row < kVisibleRows; ++row) {
        const size_t index = gNetworkScroll + row;
        if (index >= count) break;
        const WifiNetworkInfo* item = gNetwork.networkAt(index);
        if (!item) continue;
        const int y = 38 + static_cast<int>(row) * 16;
        const bool selected = index == gNetworkSelection;
        if (selected) d.fillRect(8, y - 3, 304, 15, ext_colour::Main);
        d.setTextColor(selected ? ext_colour::Black : ext_colour::Main,
                       selected ? ext_colour::Main : ext_colour::Off);
        d.setCursor(12, y);
        char shortened[25] = {0};
        std::strncpy(shortened, item->ssid, sizeof(shortened) - 1);
        d.printf("%c %-24s %s %s", selected ? '>' : ' ', shortened,
                 signalBars(item->rssi), item->secure ? "LOCK" : "OPEN");
    }
    drawExternalFooter(d, "UP/DN SELECT  ENTER JOIN  R SCAN  ESC");
}

void drawAppsTool(LovyanGFX& d) {
    drawExternalFrame(d, "APPS / SD INSTALLER");

    if (gInstallPhase == InstallPhase::ErasingAndWriting ||
        gInstallPhase == InstallPhase::VerifyingReadback) {
        d.setTextSize(1);
        d.setTextColor(ext_colour::Peak, ext_colour::Off);
        d.setCursor(16, 46);
        d.print(gInstallPhase == InstallPhase::VerifyingReadback
                    ? "[>>] VERIFYING OTA_0 READBACK SHA-256"
                    : "[>>] WRITING PACKAGE TO OTA_0 (0x210000)");
        d.setTextSize(2);
        d.setTextColor(ext_colour::Main, ext_colour::Off);
        d.setCursor(16, 68);
        char shortName[24] = {0};
        std::strncpy(shortName, gInstallAppName, sizeof(shortName) - 1);
        d.print(shortName);

        d.setTextSize(1);
        char doneBuf[20] = {0};
        char totBuf[20] = {0};
        formatStorageSize(gInstallDoneBytes, doneBuf, sizeof(doneBuf));
        formatStorageSize(gInstallTotalBytes, totBuf, sizeof(totBuf));
        const uint64_t pct = gInstallTotalBytes > 0
                                 ? (static_cast<uint64_t>(gInstallDoneBytes) * 100ULL) / gInstallTotalBytes
                                 : 0;
        d.setTextColor(ext_colour::Peak, ext_colour::Off);
        d.setCursor(16, 102);
        d.printf("%s / %s (%llu%%)", doneBuf, totBuf, static_cast<unsigned long long>(pct));
        d.drawRect(16, 120, 288, 16, ext_colour::Mid);
        if (gInstallTotalBytes > 0) {
            const int fillW = static_cast<int>((284ULL * gInstallDoneBytes) / gInstallTotalBytes);
            if (fillW > 0) d.fillRect(18, 122, std::min(284, fillW), 12, ext_colour::Main);
        }
        d.setTextColor(ext_colour::Mid, ext_colour::Off);
        d.setCursor(16, 152);
        d.print("DO NOT POWER OFF DURING FLASH WRITE");
        drawExternalFooter(d, "INSTALLING TO OTA_0...");
        return;
    }

    if (gDirectLaunchError[0] != '\0') {
        d.setTextSize(1);
        d.setTextColor(ext_colour::Peak, ext_colour::Off);
        d.setCursor(16, 52);
        d.print("[ERR] DIRECT APP LAUNCH FAILED");
        d.setTextColor(ext_colour::Main, ext_colour::Off);
        d.setCursor(16, 78);
        d.print(gDirectLaunchError);
        d.setTextColor(ext_colour::Mid, ext_colour::Off);
        d.setCursor(16, 108);
        d.print("CHECK SD:/apps/<id>/ AND ITS MANIFEST");
        drawExternalFooter(d, "R RESCAN APPS  ESC HOME  TAB INTERNAL");
        return;
    }

    if (!gStorage.isMounted()) {
        d.setTextSize(1);
        d.setTextColor(ext_colour::Peak, ext_colour::Off);
        d.setCursor(16, 52);
        d.print("[!] NO SD CARD MOUNTED");
        d.setTextColor(ext_colour::Main, ext_colour::Off);
        d.setCursor(16, 74);
        d.print("INSERT MICROSD WITH /apps/<id>/");
        if (gInstaller.hasInstalledApp()) {
            d.setTextColor(ext_colour::Mid, ext_colour::Off);
            d.setCursor(16, 104);
            d.printf("OTA_0: %s (%s)", gInstaller.installedName(), gInstaller.installedVersion());
            d.setCursor(16, 122);
            d.print("PRESS B TO BOOT INSTALLED OTA_0 APP");
        }
        drawExternalFooter(d, "R RETRY SD  B BOOT OTA_0  ESC HOME");
        return;
    }

    d.setTextSize(1);
    d.setTextColor(ext_colour::Mid, ext_colour::Off);
    d.setCursor(12, 24);
    if (gInstaller.hasInstalledApp()) {
        char inst[26] = {0};
        std::strncpy(inst, gInstaller.installedId(), sizeof(inst) - 1);
        d.printf("OTA_0: %s (%s)", inst, gInstaller.installedVersion());
    } else {
        d.print("OTA_0: EMPTY");
    }
    d.setCursor(246, 24);
    d.printf("APPS: %u", static_cast<unsigned>(gInstaller.count()));

    if (gInstaller.count() == 0) {
        d.setTextColor(ext_colour::Main, ext_colour::Off);
        d.setCursor(16, 62);
        d.print("[--] NO SD PACKAGES FOUND");
        d.setTextColor(ext_colour::Mid, ext_colour::Off);
        d.setCursor(16, 84);
        d.print("PACKAGE APPS WITH tools/package_app.py");
        d.setCursor(16, 102);
        d.print("INTO SD:/apps/<id>/manifest.json");
        drawExternalFooter(d, "R RESCAN  B BOOT OTA_0  ESC HOME");
        return;
    }

    constexpr size_t kVisibleRows = 6;
    if (gAppSelection < gAppScroll) gAppScroll = gAppSelection;
    else if (gAppSelection >= gAppScroll + kVisibleRows) {
        gAppScroll = gAppSelection - kVisibleRows + 1;
    }

    for (size_t row = 0; row < kVisibleRows; ++row) {
        const size_t idx = gAppScroll + row;
        if (idx >= gInstaller.count()) break;
        const CatalogueEntry* item = gInstaller.entryAt(idx);
        if (!item) continue;
        const int y = 40 + static_cast<int>(row) * 17;
        const bool selected = idx == gAppSelection;
        if (selected) d.fillRect(8, y - 2, 304, 15, ext_colour::Main);
        d.setTextColor(selected ? ext_colour::Black : ext_colour::Main,
                       selected ? ext_colour::Main : ext_colour::Off);
        d.setCursor(12, y);
        char shortName[23] = {0};
        std::strncpy(shortName, item->manifest.name, sizeof(shortName) - 1);
        char shortVer[9] = {0};
        std::strncpy(shortVer, item->manifest.version, sizeof(shortVer) - 1);
        const char* tag = !item->valid ? "ERR" : (item->installedInOta0 ? "RUN" : "OK ");
        d.printf("%c %-22s %-8s [%s]", selected ? '>' : ' ', shortName, shortVer, tag);
    }

    d.drawRect(8, 146, 304, 68, ext_colour::Grid);
    const CatalogueEntry* sel = gInstaller.entryAt(gAppSelection);
    if (sel) {
        d.setTextColor(ext_colour::Peak, ext_colour::Off);
        d.setCursor(14, 152);
        char szBuf[20] = {0};
        formatStorageSize(sel->manifest.size, szBuf, sizeof(szBuf));
        d.printf("ID: %-18s %s", sel->manifest.id, sel->valid ? szBuf : "");

        d.setTextColor(ext_colour::Main, ext_colour::Off);
        d.setCursor(14, 168);
        if (sel->valid) {
            char shortSha[17] = {0};
            std::strncpy(shortSha, sel->manifest.sha256, sizeof(shortSha) - 1);
            d.printf("SHA256: %s...", shortSha);
        } else {
            d.printf("[ERR] %s", sel->statusReason);
        }

        d.setTextColor(ext_colour::Mid, ext_colour::Off);
        d.setCursor(14, 186);
        if (gInstaller.lastError()[0] != '\0') {
            d.setTextColor(ext_colour::Peak, ext_colour::Off);
            d.print(gInstaller.lastError());
        } else if (sel->valid && sel->installedInOta0) {
            d.print("ENTER LAUNCH OTA_0   I REINSTALL FROM SD");
        } else if (sel->valid) {
            d.print("ENTER INSTALL TO OTA_0 & LAUNCH");
        } else {
            d.print("FIX PACKAGE ON SD AND PRESS R TO RESCAN");
        }
    }
    drawExternalFooter(d, "UP/DN SEL  ENTER BOOT/INST  R SCAN  ESC");
}

void drawBluetoothTool(LovyanGFX& d) {
    drawExternalFrame(d, "BLUETOOTH / KEYBOARD");
    auto& ble = BleKeyboardManager::instance();
    const BleKeyboardState state = ble.state();

    if (state == BleKeyboardState::Scanning) {
        d.setTextSize(2);
        d.setTextColor(ext_colour::Main, ext_colour::Off);
        d.setCursor(76, 86);
        d.print("SCANNING...");
        d.setTextSize(1);
        d.setTextColor(ext_colour::Mid, ext_colour::Off);
        d.setCursor(76, 114);
        d.printf("BLE HID DEVICES FOUND: %u", static_cast<unsigned>(ble.deviceCount()));
        d.setCursor(76, 130);
        d.print("PUT KEYBOARD IN PAIRING MODE");
        drawExternalFooter(d, "ESC BACK  TAB INTERNAL");
        return;
    }

    if (state == BleKeyboardState::PairingPin) {
        char name[33] = {0};
        char mac[18] = {0};
        ble.copyConnectedName(name, sizeof(name));
        ble.copyConnectedAddress(mac, sizeof(mac));
        d.setTextColor(ext_colour::Main, ext_colour::Off);
        d.setCursor(16, 36);
        d.print("PAIRING WITH KEYBOARD");
        d.setTextSize(2);
        d.setTextColor(ext_colour::Peak, ext_colour::Off);
        d.setCursor(16, 54);
        drawBoundedSsid(d, name, 22);
        d.setTextSize(1);
        d.setTextColor(ext_colour::Mid, ext_colour::Off);
        d.setCursor(16, 78);
        d.print(mac);

        d.drawRect(16, 98, 288, 66, ext_colour::Peak);
        d.setTextColor(ext_colour::Main, ext_colour::Off);
        d.setCursor(28, 108);
        d.print("IF PROMPTED, TYPE PIN ON KEYBOARD + ENTER");
        d.setTextSize(3);
        d.setTextColor(ext_colour::Peak, ext_colour::Off);
        d.setCursor(98, 126);
        d.printf("%06lu", static_cast<unsigned long>(ble.activePasskey()));
        d.setTextSize(1);
        d.setTextColor(ext_colour::Mid, ext_colour::Off);
        d.setCursor(16, 178);
        d.print("AUTO-PAIRS IF KEYBOARD USES JUST-WORKS");
        drawExternalFooter(d, "ESC CANCEL  TAB INTERNAL");
        return;
    }

    if (state == BleKeyboardState::Connecting) {
        char name[33] = {0};
        char mac[18] = {0};
        ble.copyConnectedName(name, sizeof(name));
        ble.copyConnectedAddress(mac, sizeof(mac));
        d.setTextColor(ext_colour::Main, ext_colour::Off);
        d.setCursor(16, 52);
        d.print("CONNECTING TO");
        d.setTextSize(2);
        d.setTextColor(ext_colour::Peak, ext_colour::Off);
        d.setCursor(16, 72);
        drawBoundedSsid(d, name, 22);
        d.setTextSize(1);
        d.setTextColor(ext_colour::Mid, ext_colour::Off);
        d.setCursor(16, 102);
        d.print(mac);
        drawExternalFooter(d, "ESC BACK  TAB INTERNAL");
        return;
    }

    if (ble.isConnected() && state != BleKeyboardState::ScanReady) {
        char name[33] = {0};
        char mac[18] = {0};
        ble.copyConnectedName(name, sizeof(name));
        ble.copyConnectedAddress(mac, sizeof(mac));
        d.setTextColor(ext_colour::Main, ext_colour::Off);
        d.setCursor(16, 38);
        d.print("[OK] KEYBOARD CONNECTED");
        d.setTextSize(2);
        d.setTextColor(ext_colour::Peak, ext_colour::Off);
        d.setCursor(16, 58);
        drawBoundedSsid(d, name, 22);
        d.setTextSize(1);
        d.setTextColor(ext_colour::Mid, ext_colour::Off);
        d.setCursor(16, 90);
        d.printf("BT ADDRESS  %s", mac);
        d.setCursor(16, 108);
        d.print("BOND SAVED IN NVS (PERSISTS ACROSS APPS)");
        d.setCursor(16, 128);
        d.print("ACTIVE IN CONSOLE, EDITOR & TERMINAL");
        d.setCursor(16, 152);
        d.print("S SCAN AGAIN   F FORGET KEYBOARD");
        drawExternalFooter(d, "S SCAN  F FORGET  ESC BACK  TAB INT");
        return;
    }

    if (state == BleKeyboardState::Failed) {
        char err[80] = {0};
        ble.copyLastError(err, sizeof(err));
        d.setTextColor(ext_colour::Peak, ext_colour::Off);
        d.setCursor(16, 52);
        d.print("[ERR] BLUETOOTH PAIRING FAILED");
        d.setTextColor(ext_colour::Main, ext_colour::Off);
        d.setCursor(16, 76);
        d.print(err[0] ? err : "UNABLE TO CONNECT");
        d.setTextColor(ext_colour::Mid, ext_colour::Off);
        d.setCursor(16, 104);
        d.print("PRESS ENTER OR R TO SCAN AGAIN");
        drawExternalFooter(d, "ENTER RETRY  R SCAN  ESC BACK  TAB INT");
        return;
    }

    const size_t count = ble.deviceCount();
    if (count == 0) {
        d.setTextColor(ext_colour::Main, ext_colour::Off);
        d.setCursor(16, 52);
        d.print("[--] NO BLE DEVICES FOUND");
        if (ble.hasSavedDevice()) {
            char savedName[33] = {0};
            char savedMac[18] = {0};
            ble.copySavedName(savedName, sizeof(savedName));
            ble.copySavedAddress(savedMac, sizeof(savedMac));
            d.setTextColor(ext_colour::Mid, ext_colour::Off);
            d.setCursor(16, 78);
            d.printf("SAVED: %.22s (%s)", savedName, savedMac);
            d.setCursor(16, 96);
            d.print("PRESS C TO RECONNECT OR F TO FORGET");
        }
        d.setTextColor(ext_colour::Mid, ext_colour::Off);
        d.setCursor(16, 122);
        d.print("PUT KEYBOARD IN PAIRING MODE & PRESS R");
        drawExternalFooter(d, ble.hasSavedDevice()
                                  ? "R RESCAN  C CONNECT  F FORGET  ESC BACK"
                                  : "R RESCAN  ESC BACK  TAB INTERNAL");
        return;
    }

    constexpr size_t kVisibleRows = 9;
    if (gBleSelection >= count) gBleSelection = count - 1;
    if (gBleSelection < gBleScroll) gBleScroll = gBleSelection;
    else if (gBleSelection >= gBleScroll + kVisibleRows)
        gBleScroll = gBleSelection - kVisibleRows + 1;

    d.setTextColor(ext_colour::Mid, ext_colour::Off);
    d.setCursor(12, 23);
    d.print("DEVICE NAME                     TYPE SIG");
    d.drawFastHLine(8, 33, d.width() - 16, ext_colour::Dim);

    for (size_t row = 0; row < kVisibleRows && (gBleScroll + row) < count; ++row) {
        const size_t index = gBleScroll + row;
        BleScannedDevice dev;
        if (!ble.copyDeviceAt(index, dev)) continue;
        const bool selected = (index == gBleSelection);
        const int y = 38 + static_cast<int>(row) * 16;
        const uint16_t fg = selected ? ext_colour::Off : ext_colour::Main;
        const uint16_t bg = selected ? ext_colour::Main : ext_colour::Off;
        if (selected) d.fillRect(8, y - 2, d.width() - 16, 14, ext_colour::Main);
        d.setTextColor(fg, bg);
        d.setCursor(12, y);
        d.print(selected ? ">" : " ");
        d.setCursor(22, y);
        drawBoundedSsid(d, dev.name, 26);
        d.setCursor(204, y);
        d.print(dev.isHid ? "[HID]" : " BLE ");
        d.setCursor(246, y);
        d.print(signalBars(dev.rssi));
    }

    // Selected device details bar (shows full BT address + RSSI below the name list).
    d.drawFastHLine(8, 186, d.width() - 16, ext_colour::Dim);
    BleScannedDevice sel;
    if (ble.copyDeviceAt(gBleSelection, sel)) {
        d.setTextColor(ext_colour::Mid, ext_colour::Off);
        d.setCursor(12, 192);
        d.printf("ADDR: %s   RSSI: %ld dBm", sel.address, static_cast<long>(sel.rssi));
    }
    if (ble.hasSavedDevice()) {
        char savedName[33] = {0};
        ble.copySavedName(savedName, sizeof(savedName));
        d.setTextColor(ext_colour::Dim, ext_colour::Off);
        d.setCursor(12, 206);
        d.printf("PAIRED: %.24s  (C:RECON F:FORGET)", savedName);
    } else {
        d.setTextColor(ext_colour::Dim, ext_colour::Off);
        d.setCursor(12, 206);
        d.print("PRESS ENTER TO PAIR & SAVE TO NVS");
    }

    drawExternalFooter(d, "UP/DN SEL  ENTER PAIR  R SCAN  ESC BACK");
}

void drawPowerTool(LovyanGFX& d) {
    drawExternalFrame(d, "POWER / SHUTDOWN");

    d.drawRect(24, 54, 272, 128, ext_colour::Peak);
    d.fillRect(24, 54, 272, 18, ext_colour::Main);
    d.setTextSize(1);
    d.setTextColor(ext_colour::Black, ext_colour::Main);
    d.setCursor(32, 59);
    d.print("[!] CONFIRM SHUTDOWN");

    constexpr const char* kPrompt = "Shut down Cardputer ADV?";
    const int promptWidth = static_cast<int>(std::strlen(kPrompt)) * 6;
    d.setTextSize(1);
    d.setTextColor(ext_colour::Peak, ext_colour::Off);
    d.setCursor((d.width() - promptWidth) / 2, 92);
    d.print(kPrompt);

    auto drawButton = [&d](int x, int y, int w, int h, const char* label, bool focused) {
        const uint16_t fill = focused ? ext_colour::Main : ext_colour::Off;
        const uint16_t border = focused ? ext_colour::Peak : ext_colour::Mid;
        const uint16_t fg = focused ? ext_colour::Black : ext_colour::Main;
        d.fillRect(x, y, w, h, fill);
        d.drawRect(x, y, w, h, border);
        const int labelWidth = static_cast<int>(std::strlen(label)) * 12;
        d.setTextSize(2);
        d.setTextColor(fg, fill);
        d.setCursor(x + (w - labelWidth) / 2, y + (h - 14) / 2);
        d.print(label);
    };

    drawButton(56, 126, 92, 30, "[Yes]", gPowerDialog.isYesSelected());
    drawButton(172, 126, 92, 30, "[No]", gPowerDialog.isNoSelected());

    drawExternalFooter(d, "LEFT/RIGHT SEL  ENTER OK  ESC CANCEL");
}

void externalRenderer(LovyanGFX& d, void*) {
    if (gActiveTool == ActiveTool::Network) {
        if (gEnteringPassword) drawPasswordEditor(d);
        else drawNetworkList(d);
    } else if (gActiveTool == ActiveTool::Usb) {
        drawUsbTool(d);
    } else if (gActiveTool == ActiveTool::Apps) {
        drawAppsTool(d);
    } else if (gActiveTool == ActiveTool::Bluetooth) {
        drawBluetoothTool(d);
    } else if (gActiveTool == ActiveTool::Power) {
        drawPowerTool(d);
    } else {
        drawExternalLauncher(d);
    }
}

void externalStandbyAnimRenderer(LovyanGFX& d, void*) {
    if (gActiveTool == ActiveTool::Launcher) {
        pushStandbySprite(d);
    }
}

void drawExternal() {
    if (gDisplay.isExternalReady()) {
        if (gExternalNeedsRedraw) {
            gDisplay.renderExternal(externalRenderer, nullptr);
        } else if (gExternalStandbyAnimRedraw) {
            gDisplay.renderExternal(externalStandbyAnimRenderer, nullptr);
        }
    }
    gExternalNeedsRedraw = false;
    gExternalStandbyAnimRedraw = false;
}

void closePowerTool() {
    gPowerDialog.reset();
    gActiveTool = ActiveTool::Launcher;
    gDisplay.setActiveTarget(DisplayTarget::Internal);
    markFocusForRedraw();
}

void openPowerTool() {
    gActiveTool = ActiveTool::Power;
    gPowerDialog.reset();
    markFocusForRedraw();
}

void performShutdown() {
    Serial.println("[power] shutting down Cardputer ADV");
    Serial.flush();

    auto& ble = BleKeyboardManager::instance();
    ble.stopScan();
    ble.disconnect(false);
    gNetwork.setRadioEnabled(false);

    if (gUsb.active()) {
        gUsb.deactivate();
    }

    gDisplay.powerOffExternal();

    auto& internal = gDisplay.internal();
    internal.startWrite();
    internal.fillScreen(TFT_BLACK);
    internal.endWrite();
    M5Cardputer.Display.setBrightness(0);
    M5Cardputer.Display.sleep();
    M5Cardputer.Display.waitDisplay();
    delay(20);

    // Allow waking from deep sleep via the side G0 button (active-low) in
    // addition to Reset or toggling the hardware power switch.
    esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_ALL);
    esp_sleep_enable_ext0_wakeup(GPIO_NUM_0, 0);

    M5Cardputer.Power.powerOff();
    esp_deep_sleep_start();
}

void handlePowerInput(const KeyEvent& event) {
    const PowerDialogAction action = gPowerDialog.handleKey(event);
    if (action == PowerDialogAction::Cancel) {
        closePowerTool();
    } else if (action == PowerDialogAction::ConfirmShutdown) {
        performShutdown();
    } else if (action == PowerDialogAction::Changed) {
        markFocusForRedraw();
    }
}

void closeNetworkTool() {
    gActiveTool = ActiveTool::Launcher;
    gEnteringPassword = false;
    gPasswordLength = 0;
    std::memset(gPassword, 0, sizeof(gPassword));
    gDisplay.setActiveTarget(DisplayTarget::Internal);
    markFocusForRedraw();
}

void closeBluetoothTool() {
    BleKeyboardManager::instance().stopScan();
    gActiveTool = ActiveTool::Launcher;
    gDisplay.setActiveTarget(DisplayTarget::Internal);
    markFocusForRedraw();
}

void openBluetoothTool() {
    gActiveTool = ActiveTool::Bluetooth;
    gBleSelection = 0;
    gBleScroll = 0;
    if (gDisplay.isExternalReady()) gDisplay.setActiveTarget(DisplayTarget::External);
    auto& ble = BleKeyboardManager::instance();
    if (!ble.isConnected()) {
        ble.startScan(6);
    }
    markFocusForRedraw();
}

void openNetworkTool() {
    gActiveTool = ActiveTool::Network;
    gEnteringPassword = false;
    gNetworkSelection = 0;
    gNetworkScroll = 0;
    if (gDisplay.isExternalReady()) gDisplay.setActiveTarget(DisplayTarget::External);
    if (!gNetwork.connected()) gNetwork.startScan();
    markFocusForRedraw();
}

void closeUsbTool() {
    if (!gUsb.deactivate()) {
        gUsbExitWarning = true;
        gExternalNeedsRedraw = true;
        return;
    }
    gUsbExitWarning = false;
    gActiveTool = ActiveTool::Launcher;
    gDisplay.setActiveTarget(DisplayTarget::Internal);
    markFocusForRedraw();
}

void openUsbTool() {
    gActiveTool = ActiveTool::Usb;
    gUsbExitWarning = false;
    if (gDisplay.isExternalReady()) gDisplay.setActiveTarget(DisplayTarget::External);
    gUsb.activate();
    markFocusForRedraw();
}

void installProgressCallback(InstallPhase phase,
                             const char* appName,
                             uint32_t doneBytes,
                             uint32_t totalBytes,
                             void*) {
    gInstallPhase = phase;
    if (appName) {
        std::strncpy(gInstallAppName, appName, sizeof(gInstallAppName) - 1);
        gInstallAppName[sizeof(gInstallAppName) - 1] = '\0';
    }
    gInstallDoneBytes = doneBytes;
    gInstallTotalBytes = totalBytes;
    if (gDisplay.isExternalReady()) {
        drawExternal();
    } else {
        gInternalBodyNeedsRedraw = true;
        drawInternal();
    }
}

void closeAppsTool() {
    gInstallPhase = InstallPhase::Idle;
    gDirectLaunchError[0] = '\0';
    gActiveTool = ActiveTool::Launcher;
    gDisplay.setActiveTarget(DisplayTarget::Internal);
    markFocusForRedraw();
}

void openAppsTool() {
    gActiveTool = ActiveTool::Apps;
    gAppSelection = 0;
    gAppScroll = 0;
    gInstallPhase = InstallPhase::Idle;
    gDirectLaunchError[0] = '\0';
    if (gDisplay.isExternalReady()) gDisplay.setActiveTarget(DisplayTarget::External);
    if (!gStorage.isMounted()) {
        gStorage.begin();
    }
    if (gStorage.isMounted()) {
        const bool scanned = gInstaller.scanCatalogue();
        Serial.printf("[apps] scan=%s count=%u error=%s\n",
                      scanned ? "ok" : "failed",
                      static_cast<unsigned>(gInstaller.count()),
                      gInstaller.lastError());
    }
    markFocusForRedraw();
}

void setDirectLaunchError(const char* message) {
    std::strncpy(gDirectLaunchError, message ? message : "Direct launch failed",
                 sizeof(gDirectLaunchError) - 1);
    gDirectLaunchError[sizeof(gDirectLaunchError) - 1] = '\0';
    gInstallPhase = InstallPhase::Failed;
    gInternalBodyNeedsRedraw = true;
    gExternalNeedsRedraw = true;
}

bool launchSdAppById(const char* appId) {
    openAppsTool();
    if (!appId || appId[0] == '\0') {
        setDirectLaunchError("Invalid app ID");
        return false;
    }
    if (!gStorage.isMounted()) {
        setDirectLaunchError("SD card is not mounted");
        return false;
    }

    for (size_t index = 0; index < gInstaller.count(); ++index) {
        const CatalogueEntry* entry = gInstaller.entryAt(index);
        if (!entry || std::strcmp(entry->manifest.id, appId) != 0) continue;

        gAppSelection = index;
        gAppScroll = 0;
        if (!entry->valid) {
            char message[80] = {0};
            std::snprintf(message, sizeof(message), "%s package: %s",
                          appId, entry->statusReason);
            setDirectLaunchError(message);
            return false;
        }

        bool launched = false;
        BleKeyboardManager::instance().disconnect(false);
        if (entry->installedInOta0) {
            launched = gInstaller.launchInstalled();
        } else {
            launched = gInstaller.install(index, true, installProgressCallback, nullptr);
        }
        if (!launched) {
            setDirectLaunchError(gInstaller.lastError());
        }
        return launched;
    }

    char message[80] = {0};
    std::snprintf(message, sizeof(message), "SD package not found: %s", appId);
    setDirectLaunchError(message);
    return false;
}

void handleUsbInput(const KeyEvent& event) {
    if (event.action == KeyAction::Esc || event.action == KeyAction::Back) {
        closeUsbTool();
        return;
    }
    if (event.action == KeyAction::Enter &&
        (gUsb.state() == UsbStorageState::Error ||
         gUsb.state() == UsbStorageState::Ejected)) {
        if (gUsb.active()) gUsb.deactivate();
        gUsbExitWarning = false;
        gUsb.activate();
        gExternalNeedsRedraw = true;
    }
}

void beginSelectedNetwork() {
    const WifiNetworkInfo* item = gNetwork.networkAt(gNetworkSelection);
    if (!item) return;
    copySsid(gPendingSsid, sizeof(gPendingSsid), item->ssid);
    gPasswordLength = 0;
    gPassword[0] = '\0';
    if (item->secure) gEnteringPassword = true;
    else gNetwork.connectTo(gPendingSsid, "", true);
    gExternalNeedsRedraw = true;
}

void handlePasswordInput(const KeyEvent& event) {
    if (event.action == KeyAction::Esc) {
        gEnteringPassword = false;
        gPasswordLength = 0;
        std::memset(gPassword, 0, sizeof(gPassword));
    } else if (event.action == KeyAction::Back) {
        if (gPasswordLength > 0) gPassword[--gPasswordLength] = '\0';
    } else if (event.action == KeyAction::Enter) {
        gEnteringPassword = false;
        gNetwork.connectTo(gPendingSsid, gPassword, true);
        gPasswordLength = 0;
        std::memset(gPassword, 0, sizeof(gPassword));
    } else if (event.action == KeyAction::Char && event.ch >= 32 && event.ch <= 126 &&
               gPasswordLength < NetworkManager::kMaxPasswordLength) {
        gPassword[gPasswordLength++] = event.ch;
        gPassword[gPasswordLength] = '\0';
    }
    gExternalNeedsRedraw = true;
}

void handleExternalNetworkInput(const KeyEvent& event) {
    if (gEnteringPassword) {
        handlePasswordInput(event);
        return;
    }
    if (event.action == KeyAction::Esc || event.action == KeyAction::Back) {
        closeNetworkTool();
        return;
    }
    const NetworkState state = gNetwork.state();
    if (state == NetworkState::ScanReady && gNetwork.networkCount() > 0) {
        const bool moveUp = event.action == KeyAction::Up ||
                            (event.action == KeyAction::Char && event.ch == ';');
        const bool moveDown = event.action == KeyAction::Down ||
                              (event.action == KeyAction::Char && event.ch == '.');
        if (moveUp) {
            gNetworkSelection = gNetworkSelection == 0 ? gNetwork.networkCount() - 1
                                                       : gNetworkSelection - 1;
        } else if (moveDown) {
            gNetworkSelection = (gNetworkSelection + 1) % gNetwork.networkCount();
        } else if (event.action == KeyAction::Enter) {
            beginSelectedNetwork();
        }
    } else if (state == NetworkState::Failed && event.action == KeyAction::Enter) {
        gNetwork.startScan();
    }
    if (event.action == KeyAction::Char) {
        if (event.ch == 'r' || event.ch == 'R' || event.ch == 's' || event.ch == 'S') {
            gNetworkSelection = 0;
            gNetworkScroll = 0;
            gNetwork.startScan();
        } else if ((event.ch == 'f' || event.ch == 'F') && gNetwork.connected()) {
            gNetwork.disconnect(true);
            gNetwork.startScan();
        }
    }
    gExternalNeedsRedraw = true;
}

void handleExternalBluetoothInput(const KeyEvent& event) {
    auto& ble = BleKeyboardManager::instance();
    if (event.action == KeyAction::Esc || event.action == KeyAction::Back) {
        if (ble.state() == BleKeyboardState::PairingPin ||
            ble.state() == BleKeyboardState::Connecting) {
            ble.disconnect(false);
        }
        closeBluetoothTool();
        return;
    }

    const BleKeyboardState state = ble.state();
    const size_t count = ble.deviceCount();
    if (state == BleKeyboardState::ScanReady && count > 0) {
        const bool moveUp = event.action == KeyAction::Up ||
                            (event.action == KeyAction::Char && event.ch == ';');
        const bool moveDown = event.action == KeyAction::Down ||
                              (event.action == KeyAction::Char && event.ch == '.');
        if (moveUp) {
            gBleSelection = (gBleSelection == 0) ? (count - 1) : (gBleSelection - 1);
        } else if (moveDown) {
            gBleSelection = (gBleSelection + 1) % count;
        } else if (event.action == KeyAction::Enter) {
            ble.connectToScanned(gBleSelection);
        }
    } else if (state == BleKeyboardState::Failed && event.action == KeyAction::Enter) {
        gBleSelection = 0;
        gBleScroll = 0;
        ble.startScan(6);
    }

    if (event.action == KeyAction::Char) {
        if (event.ch == 'r' || event.ch == 'R' || event.ch == 's' || event.ch == 'S') {
            gBleSelection = 0;
            gBleScroll = 0;
            ble.startScan(6);
        } else if ((event.ch == 'f' || event.ch == 'F') &&
                   (ble.isConnected() || ble.hasSavedDevice())) {
            ble.disconnect(true);
            gBleSelection = 0;
            gBleScroll = 0;
            ble.startScan(6);
        } else if ((event.ch == 'c' || event.ch == 'C') &&
                   !ble.isConnected() && ble.hasSavedDevice()) {
            ble.reconnectSaved();
        }
    }
    gExternalNeedsRedraw = true;
    gInternalBodyNeedsRedraw = true;
}

void handleInternalInput(const KeyEvent& event) {
    const bool moveLeft = event.action == KeyAction::Left ||
                          (event.action == KeyAction::Char && event.ch == ',');
    const bool moveRight = event.action == KeyAction::Right ||
                           (event.action == KeyAction::Char && event.ch == '/');
    if (moveLeft) {
        gSelectedIcon = (gSelectedIcon - 1 + static_cast<int>(kConsoleIconCount)) %
                        static_cast<int>(kConsoleIconCount);
    } else if (moveRight) {
        gSelectedIcon = (gSelectedIcon + 1) % static_cast<int>(kConsoleIconCount);
    } else if (event.action == KeyAction::Enter) {
        const ConsoleIcon selected = static_cast<ConsoleIcon>(gSelectedIcon);
        if (selected == ConsoleIcon::Network) {
            openNetworkTool();
            return;
        }
        if (selected == ConsoleIcon::Usb) {
            openUsbTool();
            return;
        }
        if (selected == ConsoleIcon::Apps) {
            openAppsTool();
            return;
        }
        if (selected == ConsoleIcon::Bluetooth) {
            openBluetoothTool();
            return;
        }
        if (selected == ConsoleIcon::Terminal) {
            launchSdAppById("terminal");
            return;
        }
        if (selected == ConsoleIcon::Editor) {
            launchSdAppById("markdown-editor");
            return;
        }
        if (selected == ConsoleIcon::Hardware) {
            launchSdAppById("sensors");
            return;
        }
        if (selected == ConsoleIcon::Clock) {
            launchSdAppById("clock");
            return;
        }
        if (selected == ConsoleIcon::Radar) {
            launchSdAppById("radar");
            return;
        }
        if (selected == ConsoleIcon::Battery) {
            launchSdAppById("battery");
            return;
        }
        if (selected == ConsoleIcon::Power) {
            openPowerTool();
            return;
        }
    }
    gInternalBodyNeedsRedraw = true;
}

void handleAppsInput(const KeyEvent& event) {
    if (event.action == KeyAction::Esc || event.action == KeyAction::Back) {
        closeAppsTool();
        return;
    }
    if (gDirectLaunchError[0] != '\0') {
        if (event.action == KeyAction::Char &&
            (event.ch == 'r' || event.ch == 'R')) {
            openAppsTool();
        }
        return;
    }
    const size_t count = gInstaller.count();
    const bool moveUp = event.action == KeyAction::Up ||
                        (event.action == KeyAction::Char && event.ch == ';');
    const bool moveDown = event.action == KeyAction::Down ||
                          (event.action == KeyAction::Char && event.ch == '.');
    if (moveUp && count > 0) {
        gAppSelection = gAppSelection == 0 ? count - 1 : gAppSelection - 1;
        gExternalNeedsRedraw = true;
        gInternalBodyNeedsRedraw = true;
        return;
    }
    if (moveDown && count > 0) {
        gAppSelection = (gAppSelection + 1) % count;
        gExternalNeedsRedraw = true;
        gInternalBodyNeedsRedraw = true;
        return;
    }
    if (event.action == KeyAction::Enter && count > 0) {
        const CatalogueEntry* sel = gInstaller.entryAt(gAppSelection);
        if (sel && sel->valid) {
            if (sel->installedInOta0) {
                if (!gInstaller.launchInstalled()) {
                    Serial.printf("[apps] launch failed: %s\n", gInstaller.lastError());
                }
            } else {
                if (!gInstaller.install(gAppSelection, true, installProgressCallback, nullptr)) {
                    Serial.printf("[apps] install failed: %s\n", gInstaller.lastError());
                }
                gInstallPhase = InstallPhase::Idle;
            }
            gExternalNeedsRedraw = true;
            gInternalBodyNeedsRedraw = true;
        }
        return;
    }
    if (event.action == KeyAction::Char) {
        if ((event.ch == 'i' || event.ch == 'I') && count > 0) {
            const CatalogueEntry* sel = gInstaller.entryAt(gAppSelection);
            if (sel && sel->valid) {
                if (!gInstaller.install(gAppSelection, true, installProgressCallback, nullptr)) {
                    Serial.printf("[apps] install failed: %s\n", gInstaller.lastError());
                }
                gInstallPhase = InstallPhase::Idle;
                gExternalNeedsRedraw = true;
                gInternalBodyNeedsRedraw = true;
            }
        } else if (event.ch == 'b' || event.ch == 'B') {
            if (!gInstaller.launchInstalled()) {
                Serial.printf("[apps] launch failed: %s\n", gInstaller.lastError());
            }
            gExternalNeedsRedraw = true;
        } else if (event.ch == 'r' || event.ch == 'R') {
            if (!gStorage.isMounted()) gStorage.begin();
            if (gStorage.isMounted()) {
                const bool scanned = gInstaller.scanCatalogue();
                Serial.printf("[apps] scan=%s count=%u error=%s\n",
                              scanned ? "ok" : "failed",
                              static_cast<unsigned>(gInstaller.count()),
                              gInstaller.lastError());
            }
            gAppSelection = 0;
            gAppScroll = 0;
            gExternalNeedsRedraw = true;
            gInternalBodyNeedsRedraw = true;
        }
    }
}

void handleKeyEvent(const KeyEvent& event) {
    if (event.action == KeyAction::Tab) {
        if (gActiveTool == ActiveTool::Power) {
            return;
        }
        gDisplay.toggleActiveTarget();
        Serial.printf("Keyboard focus: %s\n",
                      gDisplay.activeTarget() == DisplayTarget::Internal
                          ? "internal" : "external");
        markFocusForRedraw();
        return;
    }
    if (gActiveTool == ActiveTool::Power) {
        handlePowerInput(event);
        return;
    }
    if (gActiveTool == ActiveTool::Usb) handleUsbInput(event);
    else if (gActiveTool == ActiveTool::Apps && !gDisplay.isExternalReady()) handleAppsInput(event);
    else if (gActiveTool == ActiveTool::Bluetooth && !gDisplay.isExternalReady()) handleExternalBluetoothInput(event);
    else if (gDisplay.activeTarget() == DisplayTarget::Internal) handleInternalInput(event);
    else if (gActiveTool == ActiveTool::Network) handleExternalNetworkInput(event);
    else if (gActiveTool == ActiveTool::Apps) handleAppsInput(event);
    else if (gActiveTool == ActiveTool::Bluetooth) handleExternalBluetoothInput(event);
    else if (gActiveTool == ActiveTool::Launcher &&
             event.action == KeyAction::Char &&
             (event.ch == 'r' || event.ch == 'R')) {
        resetLauncherImuYaw(gLauncherImu);
        gExternalStandbyAnimRedraw = true;
    } else if (event.action == KeyAction::Esc || event.action == KeyAction::Back) {
        gDisplay.setActiveTarget(DisplayTarget::Internal);
        markFocusForRedraw();
    }
}

void updateServices() {
    gNetwork.update();
    gClock.update(gNetwork.connected());
    gUsb.update();
    auto& ble = BleKeyboardManager::instance();
    ble.update();
    if (gNetwork.revision() != gLastNetworkRevision) {
        gLastNetworkRevision = gNetwork.revision();
        gExternalNeedsRedraw = true;
    }
    if (gClock.revision() != gLastClockRevision) {
        gLastClockRevision = gClock.revision();
        gExternalNeedsRedraw = true;
    }
    if (gUsb.revision() != gLastUsbRevision) {
        gLastUsbRevision = gUsb.revision();
        gExternalNeedsRedraw = true;
    }
    if (ble.revision() != gLastBleRevision) {
        gLastBleRevision = ble.revision();
        if (gActiveTool == ActiveTool::Bluetooth) {
            gExternalNeedsRedraw = true;
            if (!gDisplay.isExternalReady()) gInternalBodyNeedsRedraw = true;
        }
        const bool btActive = ble.isConnected() || ble.isEnabled();
        if (btActive != gLastBleHeaderActive) {
            gInternalHeaderNeedsRedraw = true;
        }
    }
    const uint32_t now = millis();
    if (gActiveTool == ActiveTool::Launcher && gDisplay.isExternalReady() &&
        now - gLastImuMs >= 33) {
        const float dtSec = static_cast<float>(now - gLastImuMs) * 0.001f;
        gLastImuMs = now;
        if (gLauncherImu.available) {
            M5.Imu.update();
            float ax = 0.0f, ay = 0.0f, az = 1.0f;
            float gx = 0.0f, gy = 0.0f, gz = 0.0f;
            M5.Imu.getAccel(&ax, &ay, &az);
            M5.Imu.getGyro(&gx, &gy, &gz);
            updateLauncherImu(gLauncherImu, ax, ay, az, gx, gy, gz, dtSec);
            gExternalStandbyAnimRedraw = true;
        }
    }
    if (now - gLastStatusRefreshMs >= 1000) {
        gLastStatusRefreshMs = now;
        char nextTime[8] = {0};
        gClock.formatTime(nextTime, sizeof(nextTime));
        const int nextBattery = static_cast<int>(M5Cardputer.Power.getBatteryLevel());
        const int nextSegments = nextBattery < 0 ? 0 : std::min(10, (nextBattery + 9) / 10);
        if (std::strcmp(nextTime, gTimeText) != 0) {
            std::strncpy(gTimeText, nextTime, sizeof(gTimeText) - 1);
            gTimeText[sizeof(gTimeText) - 1] = '\0';
            gInternalHeaderNeedsRedraw = true;
            gExternalNeedsRedraw = true;
        }
        if (nextSegments != gBatterySegments) {
            gBatterySegments = nextSegments;
            gBatteryLevel = nextBattery;
            gInternalHeaderNeedsRedraw = true;
        }
    }
}

}  // namespace

void setup() {
    Serial.begin(115200);
    auto cfg = M5.config();
    cfg.internal_imu = true;
    M5Cardputer.begin(cfg, true);
    gKeyboard.begin();
    gClock.begin();
    gConfig.loadFromNvs(gProfile);
    gProfile.external.pins.miso = -1;
    gProfile.external.pins.rst = 3;
    gProfile.external.pins.dc = 6;

#if CARDPUTER_OS_EXTERNAL_SCREEN_ATTACHED
    gProfile.external.enabled = true;
    gProfile.external.frequency = 40000000;
    gProfile.mode = DisplayMode::Independent;
    gProfile.internalRole = InternalDisplayRole::Status;
#endif

    gStorage.beginBus();
    gDisplay.begin(gProfile, gStorage.spiMutex());
    initStandbySprite();
    gLauncherImu.available = M5.Imu.isEnabled();
    gLastImuMs = millis();
    Serial.printf("External ILI9341: %s (IMU=%d)\n",
                  gDisplay.isExternalReady() ? "ready" : gDisplay.lastError(),
                  gLauncherImu.available ? 1 : 0);
    const bool sdMounted = gStorage.begin();
    Serial.printf("SD mount after display init: %s\n", sdMounted ? "ok" : "not mounted");
    gUsb.begin(gStorage);
    gInstaller.begin(gStorage);

    gNetwork.begin(true);
    gClock.formatTime(gTimeText, sizeof(gTimeText));
    gBatteryLevel = static_cast<int>(M5Cardputer.Power.getBatteryLevel());
    gBatterySegments = gBatteryLevel < 0 ? 0 : std::min(10, (gBatteryLevel + 9) / 10);
    gLastNetworkRevision = gNetwork.revision();
    gLastClockRevision = gClock.revision();
    gLastUsbRevision = gUsb.revision();
    gLastBleRevision = BleKeyboardManager::instance().revision();
    gInternalHeaderNeedsRedraw = true;
    gInternalBodyNeedsRedraw = true;
    gExternalNeedsRedraw = true;
}

void loop() {
    M5Cardputer.update();
    updateServices();
    KeyEvent event;
    if (gKeyboard.poll(event)) handleKeyEvent(event);
    if (gInternalHeaderNeedsRedraw || gInternalBodyNeedsRedraw) drawInternal();
    if (gExternalNeedsRedraw || gExternalStandbyAnimRedraw) drawExternal();
    delay(10);
}
