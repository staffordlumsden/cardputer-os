#include <Arduino.h>
#include <M5Cardputer.h>
#include <SD.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "AppLifecycle.h"
#include "BleKeyboardManager.h"
#include "ClockManager.h"
#include "ConfigStore.h"
#include "DisplayManager.h"
#include "DisplayProfile.h"
#include "EditorPrefs.h"
#include "EditorRenderer.h"
#include "EditorSession.h"
#include "KeyboardManager.h"
#include "NetworkManager.h"
#include "RemoteCastServer.h"
#include "SdFileSystem.h"
#include "StorageManager.h"

using namespace cardputer_os;
using namespace cardputer_os::markdown_editor;

namespace {

namespace ext_pal {
constexpr uint16_t Peak = 0xFC00;
constexpr uint16_t Main = 0xFB20;
constexpr uint16_t Mid = 0xCA60;
constexpr uint16_t Dim = 0x7980;
constexpr uint16_t Off = 0x0800;
constexpr uint16_t Black = 0x0000;
}  // namespace ext_pal

namespace int_pal {
constexpr uint16_t Peak = 0xFE6C;
constexpr uint16_t Main = 0xFD80;
constexpr uint16_t Mid = 0xC3C3;
constexpr uint16_t Off = 0x0820;
constexpr uint16_t Black = 0x0000;
}  // namespace int_pal

constexpr const char* kAppId = "markdown-editor";
constexpr const char* kBleSaveFile = "ble_keyboard.json";

ConfigStore gConfig;
StorageManager gStorage;
DisplayManager gDisplay;
KeyboardManager gKeyboard;
NetworkManager gNetwork;
RemoteCastServer gRemoteCast;
ClockManager gClock;
DisplayProfile gProfile;

SdFileSystem gSdFs(gStorage);
EditorSession gSession;
EditorPrefs gPrefs;
char gTimeText[8] = "--:--";
uint32_t gLastClockCheckMs = 0;

bool gBleOverlayOpen = false;
bool gBleNeedsRedraw = false;
size_t gBleSelection = 0;
size_t gBleScroll = 0;
uint32_t gLastBleRevision = 0;
bool gLastBtConnected = false;
char gLastSavedBleAddr[18] = {0};
uint32_t gLastCastClientCount = 0;
uint32_t gLastCastAttemptMs = 0;
bool gCastStartFailed = false;
NetworkState gLastNetState = NetworkState::Disabled;

bool extractJsonStringField(const char* json, const char* key, char* out, size_t cap) {
    if (!json || !key || !out || cap == 0) return false;
    out[0] = '\0';
    char pat[32];
    std::snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char* p = std::strstr(json, pat);
    if (!p) return false;
    p += std::strlen(pat);
    while (*p == ' ' || *p == '\t' || *p == ':') ++p;
    if (*p != '"') return false;
    ++p;
    size_t i = 0;
    while (*p && *p != '"' && i + 1 < cap) {
        if (*p == '\\' && p[1] != '\0') ++p;
        out[i++] = *p++;
    }
    out[i] = '\0';
    return i > 0;
}

bool extractJsonIntField(const char* json, const char* key, int& outVal) {
    if (!json || !key) return false;
    char pat[32];
    std::snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char* p = std::strstr(json, pat);
    if (!p) return false;
    p += std::strlen(pat);
    while (*p == ' ' || *p == '\t' || *p == ':') ++p;
    if (*p < '0' || *p > '9') return false;
    outVal = std::atoi(p);
    return true;
}

void saveBlePairingToSd() {
    if (!gStorage.isMounted() || gStorage.isUsbOwned()) return;
    auto& ble = BleKeyboardManager::instance();
    if (!ble.hasSavedDevice()) return;

    char addr[18] = {0};
    char name[33] = {0};
    ble.copySavedAddress(addr, sizeof(addr));
    ble.copySavedName(name, sizeof(name));
    if (addr[0] == '\0') return;
    const uint8_t addrType = ble.savedAddressType();

    String dir;
    if (!gStorage.ensureAppDataDir(kAppId, dir)) return;
    const String path = dir + "/" + kBleSaveFile;
    const String tmpPath = dir + "/ble_keyboard.tmp";

    char cleanName[33] = {0};
    size_t j = 0;
    for (size_t i = 0; name[i] != '\0' && j + 1 < sizeof(cleanName); ++i) {
        char c = name[i];
        if (c == '"' || c == '\\') c = '_';
        cleanName[j++] = c;
    }
    cleanName[j] = '\0';

    char buf[192];
    const int n = std::snprintf(
        buf, sizeof(buf),
        "{\"name\":\"%s\",\"address\":\"%s\",\"address_type\":%u}\n",
        cleanName, addr, static_cast<unsigned>(addrType));
    if (n <= 0 || n >= static_cast<int>(sizeof(buf))) return;

    SpiBusLock lock(gStorage.spiMutex(), pdMS_TO_TICKS(1000));
    if (!lock.locked()) return;
    File f = SD.open(tmpPath.c_str(), FILE_WRITE);
    if (!f) return;
    const size_t written = f.write(reinterpret_cast<const uint8_t*>(buf), static_cast<size_t>(n));
    f.close();
    if (written == static_cast<size_t>(n)) {
        if (SD.exists(path.c_str())) {
            SD.remove(path.c_str());
        }
        if (SD.rename(tmpPath.c_str(), path.c_str())) {
            std::strncpy(gLastSavedBleAddr, addr, sizeof(gLastSavedBleAddr) - 1);
            gLastSavedBleAddr[sizeof(gLastSavedBleAddr) - 1] = '\0';
        }
    }
}

void removeBlePairingFromSd() {
    gLastSavedBleAddr[0] = '\0';
    if (!gStorage.isMounted() || gStorage.isUsbOwned()) return;
    String dir;
    if (!gStorage.ensureAppDataDir(kAppId, dir)) return;
    const String path = dir + "/" + kBleSaveFile;
    SpiBusLock lock(gStorage.spiMutex(), pdMS_TO_TICKS(1000));
    if (lock.locked() && SD.exists(path.c_str())) {
        SD.remove(path.c_str());
    }
}

void loadBlePairingFromSd() {
    if (!gStorage.isMounted() || gStorage.isUsbOwned()) return;
    auto& ble = BleKeyboardManager::instance();

    String dir;
    if (!gStorage.ensureAppDataDir(kAppId, dir)) return;
    const String path = dir + "/" + kBleSaveFile;

    char buf[256] = {0};
    size_t readLen = 0;
    {
        SpiBusLock lock(gStorage.spiMutex(), pdMS_TO_TICKS(1000));
        if (!lock.locked() || !SD.exists(path.c_str())) {
            return;
        }
        File f = SD.open(path.c_str(), FILE_READ);
        if (!f) return;
        readLen = f.readBytes(buf, sizeof(buf) - 1);
        buf[readLen] = '\0';
        f.close();
    }
    if (readLen == 0) return;

    char addr[18] = {0};
    char name[33] = {0};
    int addrType = 0;
    if (!extractJsonStringField(buf, "address", addr, sizeof(addr))) return;
    extractJsonStringField(buf, "name", name, sizeof(name));
    extractJsonIntField(buf, "address_type", addrType);

    std::strncpy(gLastSavedBleAddr, addr, sizeof(gLastSavedBleAddr) - 1);
    gLastSavedBleAddr[sizeof(gLastSavedBleAddr) - 1] = '\0';

    if (!ble.hasSavedDevice()) {
        ble.restoreSavedDevice(addr, static_cast<uint8_t>(addrType), name, true);
    }
}

const char* bleSignalBars(int32_t rssi) {
    if (rssi >= -55) return "||||";
    if (rssi >= -67) return "||| ";
    if (rssi >= -75) return "||  ";
    return "|   ";
}

void drawBleBounded(LovyanGFX& d, const char* s, size_t maxChars) {
    char buf[34] = {0};
    if (s) {
        std::strncpy(buf, s, std::min(maxChars, sizeof(buf) - 1));
    }
    d.print(buf);
}

void renderBleExternalCallback(LovyanGFX& d, void*) {
    auto& ble = BleKeyboardManager::instance();
    const BleKeyboardState state = ble.state();
    const int w = d.width();
    const int h = d.height();

    d.fillScreen(ext_pal::Off);
    d.drawRect(0, 0, w, h, ext_pal::Peak);
    d.fillRect(1, 1, w - 2, 15, ext_pal::Main);
    d.setFont(&fonts::Font0);
    d.setTextWrap(false);
    d.setTextSize(1);
    d.setTextColor(ext_pal::Black, ext_pal::Main);
    d.setCursor(8, 5);
    d.print("BLUETOOTH KEYBOARD PAIRING");
    d.setCursor(w - 54, 5);
    d.print(gStorage.isMounted() ? "[SD:OK]" : "[SD:--]");

    auto drawFooter = [&](const char* msg) {
        d.drawFastHLine(1, h - 17, w - 2, ext_pal::Mid);
        d.fillRect(1, h - 16, w - 2, 15, ext_pal::Off);
        d.setTextSize(1);
        d.setTextColor(ext_pal::Main, ext_pal::Off);
        d.setCursor(8, h - 12);
        d.print(msg);
    };

    if (state == BleKeyboardState::Scanning) {
        d.setTextSize(2);
        d.setTextColor(ext_pal::Main, ext_pal::Off);
        d.setCursor(76, 86);
        d.print("SCANNING...");
        d.setTextSize(1);
        d.setTextColor(ext_pal::Mid, ext_pal::Off);
        d.setCursor(68, 114);
        d.printf("BLE HID DEVICES FOUND: %u", static_cast<unsigned>(ble.deviceCount()));
        d.setCursor(68, 130);
        d.print("PUT KEYBOARD IN PAIRING MODE");
        drawFooter("ESC:BACK TO EDITOR");
        return;
    }

    if (state == BleKeyboardState::PairingPin) {
        char name[33] = {0};
        char mac[18] = {0};
        ble.copyConnectedName(name, sizeof(name));
        ble.copyConnectedAddress(mac, sizeof(mac));
        d.setTextColor(ext_pal::Main, ext_pal::Off);
        d.setCursor(16, 34);
        d.print("PAIRING WITH KEYBOARD");
        d.setTextSize(2);
        d.setTextColor(ext_pal::Peak, ext_pal::Off);
        d.setCursor(16, 52);
        drawBleBounded(d, name, 22);
        d.setTextSize(1);
        d.setTextColor(ext_pal::Mid, ext_pal::Off);
        d.setCursor(16, 76);
        d.print(mac);

        d.drawRect(16, 96, 288, 66, ext_pal::Peak);
        d.setTextColor(ext_pal::Main, ext_pal::Off);
        d.setCursor(28, 106);
        d.print("IF PROMPTED, TYPE PIN ON KEYBOARD + ENTER");
        d.setTextSize(3);
        d.setTextColor(ext_pal::Peak, ext_pal::Off);
        d.setCursor(98, 124);
        d.printf("%06lu", static_cast<unsigned long>(ble.activePasskey()));
        d.setTextSize(1);
        d.setTextColor(ext_pal::Mid, ext_pal::Off);
        d.setCursor(16, 176);
        d.print("AUTO-PAIRS IF KEYBOARD USES JUST-WORKS");
        drawFooter("ESC:CANCEL");
        return;
    }

    if (state == BleKeyboardState::Connecting) {
        char name[33] = {0};
        char mac[18] = {0};
        ble.copyConnectedName(name, sizeof(name));
        ble.copyConnectedAddress(mac, sizeof(mac));
        d.setTextColor(ext_pal::Main, ext_pal::Off);
        d.setCursor(16, 52);
        d.print("CONNECTING TO");
        d.setTextSize(2);
        d.setTextColor(ext_pal::Peak, ext_pal::Off);
        d.setCursor(16, 72);
        drawBleBounded(d, name, 22);
        d.setTextSize(1);
        d.setTextColor(ext_pal::Mid, ext_pal::Off);
        d.setCursor(16, 102);
        d.print(mac);
        drawFooter("ESC:CANCEL");
        return;
    }

    if (ble.isConnected() && state != BleKeyboardState::ScanReady) {
        char name[33] = {0};
        char mac[18] = {0};
        ble.copyConnectedName(name, sizeof(name));
        ble.copyConnectedAddress(mac, sizeof(mac));
        d.setTextColor(ext_pal::Main, ext_pal::Off);
        d.setCursor(16, 38);
        d.print("[OK] BLUETOOTH KEYBOARD CONNECTED");
        d.setTextSize(2);
        d.setTextColor(ext_pal::Peak, ext_pal::Off);
        d.setCursor(16, 58);
        drawBleBounded(d, name, 22);
        d.setTextSize(1);
        d.setTextColor(ext_pal::Mid, ext_pal::Off);
        d.setCursor(16, 90);
        d.printf("BT ADDRESS  %s", mac);
        d.setCursor(16, 108);
        d.print("SAVED TO NVS + SD (/apps/markdown-editor)");
        d.setCursor(16, 132);
        d.print("S:SCAN AGAIN   F:FORGET KEYBOARD");
        drawFooter("S:SCAN  F:FORGET  ESC:BACK TO EDITOR");
        return;
    }

    if (state == BleKeyboardState::Failed) {
        char err[80] = {0};
        ble.copyLastError(err, sizeof(err));
        d.setTextColor(ext_pal::Peak, ext_pal::Off);
        d.setCursor(16, 52);
        d.print("[ERR] BLUETOOTH PAIRING FAILED");
        d.setTextColor(ext_pal::Main, ext_pal::Off);
        d.setCursor(16, 76);
        d.print(err[0] ? err : "UNABLE TO CONNECT");
        d.setTextColor(ext_pal::Mid, ext_pal::Off);
        d.setCursor(16, 104);
        d.print("PRESS ENTER OR R TO SCAN AGAIN");
        drawFooter("ENTER:RETRY  R:SCAN  ESC:BACK");
        return;
    }

    const size_t count = ble.deviceCount();
    if (count == 0) {
        d.setTextColor(ext_pal::Main, ext_pal::Off);
        d.setCursor(16, 52);
        d.print("[--] NO BLE DEVICES FOUND");
        if (ble.hasSavedDevice()) {
            char savedName[33] = {0};
            char savedMac[18] = {0};
            ble.copySavedName(savedName, sizeof(savedName));
            ble.copySavedAddress(savedMac, sizeof(savedMac));
            d.setTextColor(ext_pal::Mid, ext_pal::Off);
            d.setCursor(16, 78);
            d.printf("SAVED: %.22s (%s)", savedName, savedMac);
            d.setCursor(16, 96);
            d.print("PRESS C TO RECONNECT OR F TO FORGET");
        }
        d.setTextColor(ext_pal::Mid, ext_pal::Off);
        d.setCursor(16, 124);
        d.print("PUT KEYBOARD IN PAIRING MODE & PRESS R");
        drawFooter(ble.hasSavedDevice()
                       ? "R:RESCAN  C:CONNECT  F:FORGET  ESC:BACK"
                       : "R:RESCAN  ESC:BACK TO EDITOR");
        return;
    }

    constexpr size_t kVisibleRows = 9;
    if (gBleSelection >= count) gBleSelection = count - 1;
    if (gBleSelection < gBleScroll) gBleScroll = gBleSelection;
    else if (gBleSelection >= gBleScroll + kVisibleRows) {
        gBleScroll = gBleSelection - kVisibleRows + 1;
    }

    d.setTextColor(ext_pal::Mid, ext_pal::Off);
    d.setCursor(12, 23);
    d.print("DEVICE NAME                     TYPE SIG");
    d.drawFastHLine(8, 33, w - 16, ext_pal::Dim);

    for (size_t row = 0; row < kVisibleRows && (gBleScroll + row) < count; ++row) {
        const size_t index = gBleScroll + row;
        BleScannedDevice dev;
        if (!ble.copyDeviceAt(index, dev)) continue;
        const bool selected = (index == gBleSelection);
        const int y = 38 + static_cast<int>(row) * 16;
        const uint16_t fg = selected ? ext_pal::Off : ext_pal::Main;
        const uint16_t bg = selected ? ext_pal::Main : ext_pal::Off;
        if (selected) d.fillRect(8, y - 2, w - 16, 14, ext_pal::Main);
        d.setTextColor(fg, bg);
        d.setCursor(12, y);
        d.print(selected ? ">" : " ");
        d.setCursor(22, y);
        drawBleBounded(d, dev.name, 26);
        d.setCursor(204, y);
        d.print(dev.isHid ? "[HID]" : " BLE ");
        d.setCursor(246, y);
        d.print(bleSignalBars(dev.rssi));
    }

    d.drawFastHLine(8, 186, w - 16, ext_pal::Dim);
    BleScannedDevice sel;
    if (ble.copyDeviceAt(gBleSelection, sel)) {
        d.setTextColor(ext_pal::Mid, ext_pal::Off);
        d.setCursor(12, 192);
        d.printf("ADDR: %s   RSSI: %ld dBm", sel.address, static_cast<long>(sel.rssi));
    }
    if (ble.hasSavedDevice()) {
        char savedName[33] = {0};
        ble.copySavedName(savedName, sizeof(savedName));
        d.setTextColor(ext_pal::Dim, ext_pal::Off);
        d.setCursor(12, 206);
        d.printf("SAVED: %.24s  (C:RECON F:FORGET)", savedName);
    } else {
        d.setTextColor(ext_pal::Dim, ext_pal::Off);
        d.setCursor(12, 206);
        d.print("ENTER TO PAIR & SAVE TO NVS + SD");
    }
    drawFooter(";/.:SEL  ENTER:PAIR  R:SCAN  ESC:BACK");
}

void drawBleInternalNow() {
    auto& ble = BleKeyboardManager::instance();
    const BleKeyboardState st = ble.state();
    auto& d = gDisplay.internal();
    const int w = d.width();
    const int h = d.height();

    d.startWrite();
    d.fillScreen(int_pal::Off);
    d.drawRect(0, 0, w, h, int_pal::Peak);
    d.fillRect(1, 1, w - 2, 23, int_pal::Main);
    d.setFont(&fonts::Font0);
    d.setTextWrap(false);
    d.setTextSize(2.5f);
    d.setTextColor(int_pal::Black, int_pal::Main);
    d.setCursor(6, 3);
    d.print("BT KEYBOARD");

    d.setTextColor(int_pal::Peak, int_pal::Off);
    d.setCursor(6, 32);
    if (st == BleKeyboardState::Scanning) {
        d.printf("SCANNING (%u)", static_cast<unsigned>(ble.deviceCount()));
    } else if (st == BleKeyboardState::PairingPin) {
        d.printf("PIN:%06lu", static_cast<unsigned long>(ble.activePasskey()));
    } else if (st == BleKeyboardState::Connecting) {
        d.print("CONNECTING...");
    } else if (ble.isConnected()) {
        char name[33] = {0};
        ble.copyConnectedName(name, sizeof(name));
        char shortName[16] = {0};
        std::strncpy(shortName, name, sizeof(shortName) - 1);
        d.printf("OK:%s", shortName);
    } else if (ble.deviceCount() > 0) {
        BleScannedDevice dev;
        if (ble.copyDeviceAt(gBleSelection, dev)) {
            char shortName[15] = {0};
            std::strncpy(shortName, dev.name, sizeof(shortName) - 1);
            d.printf(">%s", shortName);
            d.setTextColor(int_pal::Mid, int_pal::Off);
            d.setCursor(6, 60);
            d.print(dev.address);
        }
    } else {
        d.print("NO DEVICES");
    }

    d.setTextColor(int_pal::Mid, int_pal::Off);
    d.setCursor(6, 108);
    d.print("ENT:PAIR R:SCAN");
    d.endWrite();
}

void handleBleOverlayInput(const KeyEvent& ev) {
    auto& ble = BleKeyboardManager::instance();
    if (ev.action == KeyAction::Esc || ev.action == KeyAction::Back) {
        if (ble.state() == BleKeyboardState::PairingPin ||
            ble.state() == BleKeyboardState::Connecting) {
            ble.disconnect(false);
        }
        ble.stopScan();
        gBleOverlayOpen = false;
        gSession.internalDirty = true;
        gSession.externalDirty = true;
        return;
    }

    const BleKeyboardState state = ble.state();
    const size_t count = ble.deviceCount();
    if (state == BleKeyboardState::ScanReady && count > 0) {
        const bool moveUp = ev.action == KeyAction::Up ||
                            (ev.action == KeyAction::Char && ev.ch == ';');
        const bool moveDown = ev.action == KeyAction::Down ||
                              (ev.action == KeyAction::Char && ev.ch == '.');
        if (moveUp) {
            gBleSelection = (gBleSelection == 0) ? (count - 1) : (gBleSelection - 1);
        } else if (moveDown) {
            gBleSelection = (gBleSelection + 1) % count;
        } else if (ev.action == KeyAction::Enter) {
            ble.connectToScanned(gBleSelection);
        }
    } else if (state == BleKeyboardState::Failed && ev.action == KeyAction::Enter) {
        gBleSelection = 0;
        gBleScroll = 0;
        ble.startScan(6);
    }

    if (ev.action == KeyAction::Char) {
        if (ev.ch == 'r' || ev.ch == 'R' || ev.ch == 's' || ev.ch == 'S') {
            gBleSelection = 0;
            gBleScroll = 0;
            ble.startScan(6);
        } else if ((ev.ch == 'f' || ev.ch == 'F') &&
                   (ble.isConnected() || ble.hasSavedDevice())) {
            ble.disconnect(true);
            removeBlePairingFromSd();
            gBleSelection = 0;
            gBleScroll = 0;
            ble.startScan(6);
        } else if ((ev.ch == 'c' || ev.ch == 'C') &&
                   !ble.isConnected() && ble.hasSavedDevice()) {
            ble.reconnectSaved();
        }
    }
    gBleNeedsRedraw = true;
}

EditorKeyEvent convertKeyEvent(const KeyEvent& in) {
    EditorKeyEvent out{};
    out.ch = in.ch;
    out.fn = in.fn;
    out.ctrl = in.ctrl;
    out.shift = in.shift;
    out.isRepeat = in.isRepeat;
    switch (in.action) {
        case KeyAction::None: out.action = EditorKeyAction::None; break;
        case KeyAction::Char: out.action = EditorKeyAction::Char; break;
        case KeyAction::Up: out.action = EditorKeyAction::Up; break;
        case KeyAction::Down: out.action = EditorKeyAction::Down; break;
        case KeyAction::Left: out.action = EditorKeyAction::Left; break;
        case KeyAction::Right: out.action = EditorKeyAction::Right; break;
        case KeyAction::Enter: out.action = EditorKeyAction::Enter; break;
        case KeyAction::Back: out.action = EditorKeyAction::Back; break;
        case KeyAction::Esc: out.action = EditorKeyAction::Esc; break;
        case KeyAction::Tab: out.action = EditorKeyAction::Tab; break;
    }
    return out;
}

void drawInternalNow() {
    RenderContext ctx{};
    ctx.session = &gSession;
    ctx.sdMounted = gStorage.isMounted();
    ctx.timeText = gTimeText;

    auto& d = gDisplay.internal();
    d.startWrite();
    renderInternalScreen(d, ctx);
    {
        char castBuf[22] = "CAST:OFF";
        uint16_t castCol = int_pal::Mid;
        if (gRemoteCast.running()) {
            std::snprintf(castBuf, sizeof(castBuf), "http://%s",
                          gNetwork.ipAddress().c_str());
            castCol = (gRemoteCast.clientCount() > 0) ? int_pal::Peak : int_pal::Main;
        } else if (gNetwork.state() == NetworkState::Connecting) {
            std::strcpy(castBuf, "WIFI...");
            castCol = int_pal::Mid;
        } else if (gCastStartFailed) {
            std::strcpy(castBuf, "CAST:ERR");
            castCol = int_pal::Peak;
        } else if (!gNetwork.hasSavedCredentials()) {
            std::strcpy(castBuf, "NO WIFI");
            castCol = int_pal::Mid;
        }
        d.setFont(&fonts::Font0);
        d.setTextWrap(false);
        d.setTextSize(1);
        d.setTextColor(castCol, int_pal::Off);
        d.fillRect(114, 3, 122, 9, int_pal::Off);
        d.setCursor(114, 3);
        d.printf("%-20.20s", castBuf);
    }
    d.endWrite();
    gSession.internalDirty = false;
}

void drawExternalNow() {
    RenderContext ctx{};
    ctx.session = &gSession;
    ctx.sdMounted = gStorage.isMounted();
    ctx.timeText = gTimeText;
    gDisplay.renderExternal(renderExternalScreenCallback, &ctx);
    gSession.externalDirty = false;
}

}  // namespace

void setup() {
    AppLifecycle::commitCooperativeRecovery();

    Serial.begin(115200);
    auto cfg = M5.config();
    M5Cardputer.begin(cfg, true);

    gKeyboard.begin();
    gClock.begin();

    // Load persisted display profile and apply validated ADV XL external wiring
    // invariants without altering rotation saved in NVS.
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
    // Non-blocking SD mount: editor remains fully usable if no SD card is inserted.
    gStorage.begin();
    gNetwork.begin(true);
    gRemoteCast.begin(gDisplay, gKeyboard);
    if (gNetwork.connected()) {
        gRemoteCast.start();
    }
    loadBlePairingFromSd();

    loadEditorPrefs(gPrefs);
    gSession.init(gDisplay.isExternalReady(), gPrefs.fontScale, gPrefs.crtScanlines);
    gSession.wifiCastRunning = gRemoteCast.running();
    gCastStartFailed = gNetwork.connected() && !gRemoteCast.running();
    auto& ble = BleKeyboardManager::instance();
    gLastBtConnected = ble.isConnected();
    gSession.btConnected = gLastBtConnected;
    gLastBleRevision = ble.revision();

    if (gDisplay.isExternalReady()) {
        gDisplay.setActiveTarget(DisplayTarget::External);
    } else {
        gDisplay.setActiveTarget(DisplayTarget::Internal);
        gSession.setStatus("EXT DISPLAY UNAVAIL - INT MODE", true, millis(), 5000);
    }

    gClock.formatTime(gTimeText, sizeof(gTimeText));
    Serial.printf("Markdown Editor: ext=%s sd=%s font=%s heap=%u\n",
                  gDisplay.isExternalReady() ? "ready" : gDisplay.lastError(),
                  gStorage.isMounted() ? "mounted" : "none",
                  fontScaleLabel(gSession.fontScale),
                  static_cast<unsigned>(ESP.getFreeHeap()));
}

void loop() {
    M5Cardputer.update();
    const uint32_t nowMs = millis();
    gNetwork.update();
    if (gNetwork.connected() && !gRemoteCast.running()) {
        if (nowMs - gLastCastAttemptMs >= 3000 || gLastCastAttemptMs == 0) {
            gLastCastAttemptMs = nowMs;
            gCastStartFailed = !gRemoteCast.start();
            gSession.wifiCastRunning = gRemoteCast.running();
            gSession.internalDirty = true;
        }
    } else if (!gNetwork.connected() && gRemoteCast.running()) {
        gRemoteCast.stop();
        gCastStartFailed = false;
        gSession.wifiCastRunning = false;
        gSession.internalDirty = true;
    }
    if (gNetwork.state() != gLastNetState) {
        gLastNetState = gNetwork.state();
        gSession.internalDirty = true;
    }
    if (gRemoteCast.clientCount() != gLastCastClientCount) {
        gLastCastClientCount = gRemoteCast.clientCount();
        gSession.internalDirty = true;
    }

    auto& ble = BleKeyboardManager::instance();
    ble.update();

    if (ble.revision() != gLastBleRevision) {
        gLastBleRevision = ble.revision();
        const bool nowConn = ble.isConnected();
        if (nowConn != gLastBtConnected) {
            gLastBtConnected = nowConn;
            gSession.btConnected = nowConn;
            if (!gBleOverlayOpen) {
                gSession.setStatus(nowConn ? "BT KEYBOARD CONNECTED" : "BT KEYBOARD DISCONNECTED",
                                   false, nowMs, 3000);
            }
        }
        if (ble.hasSavedDevice()) {
            char curAddr[18] = {0};
            ble.copySavedAddress(curAddr, sizeof(curAddr));
            if (curAddr[0] != '\0' && std::strcmp(curAddr, gLastSavedBleAddr) != 0) {
                saveBlePairingToSd();
            }
        }
        if (gBleOverlayOpen) {
            gBleNeedsRedraw = true;
        }
    }

    KeyEvent rawEv;
    if (gKeyboard.poll(rawEv)) {
        if (gBleOverlayOpen) {
            handleBleOverlayInput(rawEv);
        } else {
            const EditorKeyEvent ev = convertKeyEvent(rawEv);
            gSession.handleKey(ev, gSdFs, nowMs);

            if (gSession.requestBluetoothOverlay) {
                gSession.requestBluetoothOverlay = false;
                gBleOverlayOpen = true;
                gBleSelection = 0;
                gBleScroll = 0;
                if (!ble.isConnected()) {
                    ble.startScan(6);
                }
                gBleNeedsRedraw = true;
            }

            if (gSession.requestToggleCast) {
                gSession.requestToggleCast = false;
                if (gRemoteCast.running()) {
                    gRemoteCast.stop();
                    gCastStartFailed = false;
                    gSession.wifiCastRunning = false;
                    gSession.setStatus("WIFI CAST STOPPED", false, nowMs, 2500);
                } else if (gNetwork.connected()) {
                    gLastCastAttemptMs = nowMs;
                    if (gRemoteCast.start()) {
                        gCastStartFailed = false;
                        gSession.wifiCastRunning = true;
                        char msg[48];
                        std::snprintf(msg, sizeof(msg), "CAST: http://%s", gNetwork.ipAddress().c_str());
                        gSession.setStatus(msg, false, nowMs, 4000);
                    } else {
                        gCastStartFailed = true;
                        gSession.wifiCastRunning = false;
                        gSession.setStatus("CAST START FAILED", true, nowMs, 3500);
                    }
                } else {
                    gCastStartFailed = false;
                    gNetwork.begin(true);
                    gSession.setStatus(
                        gNetwork.hasSavedCredentials() ? "CONNECTING WIFI..." : "NO SAVED WIFI",
                        !gNetwork.hasSavedCredentials(), nowMs, 3500);
                }
            }

            if (gSession.requestReturnToLauncher) {
                gRemoteCast.stop();
                gKeyboard.end();
                AppLifecycle::returnToLauncher();
            }

            if (gSession.prefsChanged) {
                gPrefs.fontScale = gSession.fontScale;
                gPrefs.crtScanlines = gSession.crtScanlines;
                saveEditorPrefs(gPrefs);
                gSession.prefsChanged = false;
            }

            if (gDisplay.isExternalReady()) {
                gDisplay.setActiveTarget(gSession.focus == DisplayFocus::External
                                             ? DisplayTarget::External
                                             : DisplayTarget::Internal);
            }
        }
    }

    gSession.tick(nowMs);

    if (nowMs - gLastClockCheckMs >= 1000) {
        gLastClockCheckMs = nowMs;
        char nextTime[8] = {0};
        gClock.formatTime(nextTime, sizeof(nextTime));
        if (std::strcmp(nextTime, gTimeText) != 0) {
            std::strncpy(gTimeText, nextTime, sizeof(gTimeText) - 1);
            gTimeText[sizeof(gTimeText) - 1] = '\0';
        }
    }

    if (gBleOverlayOpen) {
        if (gBleNeedsRedraw) {
            drawBleInternalNow();
            if (gDisplay.isExternalReady()) {
                gDisplay.renderExternal(renderBleExternalCallback, nullptr);
            }
            gBleNeedsRedraw = false;
        }
    } else {
        if (gSession.internalDirty) {
            drawInternalNow();
        }
        if (gSession.externalDirty) {
            drawExternalNow();
        }
    }

    gRemoteCast.update();
    delay(8);
}
