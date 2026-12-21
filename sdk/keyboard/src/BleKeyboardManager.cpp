#include "BleKeyboardManager.h"

#include <Arduino.h>
#include <cstdio>
#include <cstring>

#ifdef CARDPUTER_ENABLE_BLE_KEYBOARD
#include <NimBLEDevice.h>
#include <Preferences.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <algorithm>
#include <string>
#endif

namespace cardputer_os {

#ifndef CARDPUTER_ENABLE_BLE_KEYBOARD

BleKeyboardManager& BleKeyboardManager::instance() {
    static BleKeyboardManager inst;
    return inst;
}

void BleKeyboardManager::begin(bool) {}
void BleKeyboardManager::update() {}
void BleKeyboardManager::shutdown() {}
bool BleKeyboardManager::startScan(uint32_t) { return false; }
void BleKeyboardManager::stopScan() {}
bool BleKeyboardManager::connectToScanned(size_t) { return false; }
bool BleKeyboardManager::reconnectSaved() { return false; }
bool BleKeyboardManager::restoreSavedDevice(const char*, uint8_t, const char*, bool) { return false; }
void BleKeyboardManager::disconnect(bool) {}
void BleKeyboardManager::setEnabled(bool) {}
bool BleKeyboardManager::popKeyEvent(KeyEvent&, uint32_t, uint32_t, uint32_t) { return false; }
BleKeyboardState BleKeyboardManager::state() const { return BleKeyboardState::Disabled; }
bool BleKeyboardManager::isEnabled() const { return false; }
bool BleKeyboardManager::isConnected() const { return false; }
bool BleKeyboardManager::hasSavedDevice() const { return false; }
void BleKeyboardManager::copySavedName(char* out, size_t cap) const {
    if (out && cap > 0) out[0] = '\0';
}
void BleKeyboardManager::copySavedAddress(char* out, size_t cap) const {
    if (out && cap > 0) out[0] = '\0';
}
uint8_t BleKeyboardManager::savedAddressType() const { return 0; }
void BleKeyboardManager::copyConnectedName(char* out, size_t cap) const {
    if (out && cap > 0) out[0] = '\0';
}
void BleKeyboardManager::copyConnectedAddress(char* out, size_t cap) const {
    if (out && cap > 0) out[0] = '\0';
}
void BleKeyboardManager::copyLastError(char* out, size_t cap) const {
    if (out && cap > 0) out[0] = '\0';
}
uint32_t BleKeyboardManager::activePasskey() const { return 0; }
size_t BleKeyboardManager::deviceCount() const { return 0; }
bool BleKeyboardManager::copyDeviceAt(size_t, BleScannedDevice&) const { return false; }
uint32_t BleKeyboardManager::revision() const { return 0; }

#else  // CARDPUTER_ENABLE_BLE_KEYBOARD

namespace {

constexpr const char* kNvsNamespace = "adv_ble_kb";
constexpr uint16_t kUuidHidService = 0x1812;
constexpr uint16_t kUuidHidReport = 0x2A4D;
constexpr uint16_t kUuidBootKbInput = 0x2A22;
constexpr uint16_t kUuidProtocolMode = 0x2A4E;
constexpr uint16_t kUuidReportRefDesc = 0x2908;
constexpr uint16_t kUuidGapService = 0x1800;
constexpr uint16_t kUuidDeviceName = 0x2A00;
constexpr uint16_t kAppearanceHidGeneric = 0x03C0;
constexpr uint16_t kAppearanceKeyboard = 0x03C1;

portMUX_TYPE gMux = portMUX_INITIALIZER_UNLOCKED;

bool gBegun = false;
bool gNimbleInit = false;
bool gAutoReconnect = true;
bool gEnabled = false;
bool gConnected = false;
bool gShutdownRequested = false;

BleKeyboardState gState = BleKeyboardState::Disabled;
uint32_t gRevision = 0;
uint32_t gActivePasskey = 0;

char gSavedName[33] = {0};
char gSavedAddr[18] = {0};
uint8_t gSavedAddrType = 0;

char gConnectedName[33] = {0};
char gConnectedAddr[18] = {0};
char gLastError[80] = {0};

BleScannedDevice gDevices[BleKeyboardManager::kMaxDevices]{};
size_t gDeviceCount = 0;

// Worker commands
bool gCmdScan = false;
uint32_t gCmdScanDurationSec = 6;
bool gCmdConnectTarget = false;
bool gCmdConnectIsNewPair = false;
char gTargetAddr[18] = {0};
uint8_t gTargetAddrType = 0;
char gTargetName[33] = {0};
bool gCmdDisconnect = false;
bool gCmdForget = false;

TaskHandle_t gWorkerTask = nullptr;
NimBLEClient* gClient = nullptr;

// Event ring buffer + HID decoder state (protected by gMux).
HidKeyDecoder gDecoder;
KeyEvent gQueue[BleKeyboardManager::kEventQueueSize]{};
size_t gQueueHead = 0;
size_t gQueueTail = 0;
uint32_t gLastBleKeyMs = 0;
uint32_t gLastBleRepeatMs = 0;

void copyStr(char* dst, size_t cap, const char* src) {
    if (!dst || cap == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    std::strncpy(dst, src, cap - 1);
    dst[cap - 1] = '\0';
}

void toUpperMac(char* dst, size_t cap, const std::string& mac) {
    if (!dst || cap == 0) return;
    size_t i = 0;
    for (; i < mac.size() && i + 1 < cap; ++i) {
        char c = mac[i];
        if (c >= 'a' && c <= 'f') c = static_cast<char>(c - 'a' + 'A');
        dst[i] = c;
    }
    dst[i] = '\0';
}

bool macEqualsIgnoreCase(const char* a, const char* b) {
    if (!a || !b) return false;
    while (*a && *b) {
        char ca = (*a >= 'a' && *a <= 'z') ? static_cast<char>(*a - 'a' + 'A') : *a;
        char cb = (*b >= 'a' && *b <= 'z') ? static_cast<char>(*b - 'a' + 'A') : *b;
        if (ca != cb) return false;
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

void setStateLocked(BleKeyboardState next) {
    if (gState != next) {
        gState = next;
        ++gRevision;
    }
}

void setErrorLocked(const char* msg) {
    copyStr(gLastError, sizeof(gLastError), msg);
    ++gRevision;
}

void loadPrefsFromNvs() {
    Preferences prefs;
    if (!prefs.begin(kNvsNamespace, true)) {
        return;
    }
    const bool en = prefs.getBool("enabled", false);
    const String addr = prefs.getString("addr", "");
    const uint8_t addrType = prefs.getUChar("addr_type", 0);
    const String name = prefs.getString("name", "");
    prefs.end();

    portENTER_CRITICAL(&gMux);
    gEnabled = en;
    copyStr(gSavedAddr, sizeof(gSavedAddr), addr.c_str());
    gSavedAddrType = addrType;
    copyStr(gSavedName, sizeof(gSavedName), name.c_str());
    gState = gEnabled ? BleKeyboardState::Idle : BleKeyboardState::Disabled;
    ++gRevision;
    portEXIT_CRITICAL(&gMux);
}

void savePrefsToNvs(bool enabled, const char* addr, uint8_t addrType, const char* name) {
    Preferences prefs;
    if (!prefs.begin(kNvsNamespace, false)) {
        return;
    }
    prefs.putBool("enabled", enabled);
    prefs.putString("addr", addr ? addr : "");
    prefs.putUChar("addr_type", addrType);
    prefs.putString("name", name ? name : "");
    prefs.end();
}

void ensureNimbleInit() {
    if (gNimbleInit) return;
    NimBLEDevice::init("ADV-Console");
    // DISPLAY_ONLY + Bond + MITM + SC:
    //  - Keyboards requiring passkey entry get our displayed 6-digit PIN.
    //  - Simpler keyboards automatically fall back to Just Works + Bond.
    NimBLEDevice::setSecurityAuth(true, true, true);
    NimBLEDevice::setSecurityIOCap(BLE_HS_IO_DISPLAY_ONLY);
    NimBLEDevice::setPower(ESP_PWR_LVL_P6);
    gNimbleInit = true;
}

void pushDecodedEventsFromReport(const uint8_t* data, size_t len) {
    // Reject 1-4 byte non-keyboard (e.g., consumer control/battery) reports.
    if (!data || len < 6 || len > 10) {
        return;
    }
    KeyEvent events[6];
    const uint32_t now = millis();
    portENTER_CRITICAL(&gMux);
    const size_t count = gDecoder.decodeReport(data, len, events, 6);
    for (size_t i = 0; i < count; ++i) {
        const size_t nextHead = (gQueueHead + 1) % BleKeyboardManager::kEventQueueSize;
        if (nextHead != gQueueTail) {
            gQueue[gQueueHead] = events[i];
            gQueueHead = nextHead;
        }
        gLastBleKeyMs = now;
        gLastBleRepeatMs = now;
    }
    portEXIT_CRITICAL(&gMux);
}

void hidNotifyCallback(NimBLERemoteCharacteristic* /*pChr*/,
                       uint8_t* pData,
                       size_t length,
                       bool /*isNotify*/) {
    pushDecodedEventsFromReport(pData, length);
}

class BleKbClientCallbacks : public NimBLEClientCallbacks {
public:
    void onConnect(NimBLEClient* /*pClient*/) override {}

    void onDisconnect(NimBLEClient* /*pClient*/) override {
        portENTER_CRITICAL(&gMux);
        gConnected = false;
        gConnectedName[0] = '\0';
        gConnectedAddr[0] = '\0';
        gActivePasskey = 0;
        gDecoder.reset();
        if (gState == BleKeyboardState::Connected) {
            setStateLocked(gEnabled ? BleKeyboardState::Idle : BleKeyboardState::Disabled);
        }
        ++gRevision;
        portEXIT_CRITICAL(&gMux);
    }

    bool onConfirmPIN(uint32_t /*pin*/) override {
        return true;
    }

    uint32_t onPassKeyRequest() override {
        portENTER_CRITICAL(&gMux);
        const uint32_t pin = gActivePasskey != 0 ? gActivePasskey : 123456u;
        portEXIT_CRITICAL(&gMux);
        return pin;
    }

    void onAuthenticationComplete(ble_gap_conn_desc* desc) override {
        if (!desc) return;
        portENTER_CRITICAL(&gMux);
        if (desc->sec_state.encrypted) {
            gActivePasskey = 0;
            ++gRevision;
        }
        portEXIT_CRITICAL(&gMux);
    }
};

BleKbClientCallbacks gClientCallbacks;

void sortDevicesLocked() {
    std::sort(gDevices, gDevices + gDeviceCount,
              [](const BleScannedDevice& a, const BleScannedDevice& b) {
                  if (a.isHid != b.isHid) return a.isHid > b.isHid;
                  if (a.hasName != b.hasName) return a.hasName > b.hasName;
                  return a.rssi > b.rssi;
              });
}

class BleKbScanCallbacks : public NimBLEAdvertisedDeviceCallbacks {
public:
    void onResult(NimBLEAdvertisedDevice* dev) override {
        if (!dev) return;

        const bool isHid =
            dev->isAdvertisingService(NimBLEUUID(kUuidHidService)) ||
            dev->getAppearance() == kAppearanceKeyboard ||
            dev->getAppearance() == kAppearanceHidGeneric;

        const bool hasName = dev->haveName() && !dev->getName().empty();
        // Keep the pairing list clean: show HID devices AND any named BLE device.
        if (!isHid && !hasName) {
            return;
        }

        char addrBuf[18] = {0};
        toUpperMac(addrBuf, sizeof(addrBuf), dev->getAddress().toString());
        const uint8_t addrType = dev->getAddressType();
        const int32_t rssi = dev->getRSSI();
        char nameBuf[33] = {0};
        if (hasName) {
            copyStr(nameBuf, sizeof(nameBuf), dev->getName().c_str());
        }

        portENTER_CRITICAL(&gMux);
        // Merge with existing entry if MAC already seen (captures SCAN_RSP names!).
        for (size_t i = 0; i < gDeviceCount; ++i) {
            if (macEqualsIgnoreCase(gDevices[i].address, addrBuf)) {
                bool changed = false;
                if (isHid && !gDevices[i].isHid) {
                    gDevices[i].isHid = true;
                    changed = true;
                }
                if (hasName && (!gDevices[i].hasName ||
                                std::strcmp(gDevices[i].name, nameBuf) != 0)) {
                    copyStr(gDevices[i].name, sizeof(gDevices[i].name), nameBuf);
                    gDevices[i].hasName = true;
                    changed = true;
                }
                gDevices[i].rssi = rssi;
                gDevices[i].addressType = addrType;
                if (changed) {
                    sortDevicesLocked();
                    ++gRevision;
                }
                portEXIT_CRITICAL(&gMux);
                return;
            }
        }

        if (gDeviceCount < BleKeyboardManager::kMaxDevices) {
            BleScannedDevice& slot = gDevices[gDeviceCount++];
            copyStr(slot.address, sizeof(slot.address), addrBuf);
            slot.addressType = addrType;
            slot.rssi = rssi;
            slot.isHid = isHid;
            slot.hasName = hasName;
            if (hasName) {
                copyStr(slot.name, sizeof(slot.name), nameBuf);
            } else {
                copyStr(slot.name, sizeof(slot.name), "BLE HID KEYBOARD");
            }
            sortDevicesLocked();
            ++gRevision;
        } else {
            // Replace weakest non-HID slot if a stronger HID device arrives.
            size_t worstIdx = gDeviceCount;
            for (size_t i = 0; i < gDeviceCount; ++i) {
                if (isHid && !gDevices[i].isHid) {
                    worstIdx = i;
                } else if (gDevices[i].isHid == isHid && rssi > gDevices[i].rssi) {
                    if (worstIdx == gDeviceCount || gDevices[i].rssi < gDevices[worstIdx].rssi) {
                        worstIdx = i;
                    }
                }
            }
            if (worstIdx < gDeviceCount) {
                BleScannedDevice& slot = gDevices[worstIdx];
                copyStr(slot.address, sizeof(slot.address), addrBuf);
                slot.addressType = addrType;
                slot.rssi = rssi;
                slot.isHid = isHid;
                slot.hasName = hasName;
                copyStr(slot.name, sizeof(slot.name),
                        hasName ? nameBuf : "BLE HID KEYBOARD");
                sortDevicesLocked();
                ++gRevision;
            }
        }
        portEXIT_CRITICAL(&gMux);
    }
};

BleKbScanCallbacks gScanCallbacks;

bool subscribeHidInputReports(NimBLEClient* client) {
    if (!client || !client->isConnected()) return false;

    NimBLERemoteService* hidSvc = client->getService(NimBLEUUID(kUuidHidService));
    if (!hidSvc) {
        return false;
    }

    size_t subscribed = 0;
    const auto* chars = hidSvc->getCharacteristics(true);
    if (chars) {
        for (NimBLERemoteCharacteristic* chr : *chars) {
            if (!chr || !chr->canNotify()) continue;
            if (chr->getUUID().equals(NimBLEUUID(kUuidHidReport))) {
                bool isInput = true;
                NimBLERemoteDescriptor* refDesc = chr->getDescriptor(NimBLEUUID(kUuidReportRefDesc));
                if (refDesc) {
                    std::string val = refDesc->readValue();
                    // Report Reference descriptor: [report_id, report_type (1=Input, 2=Output, 3=Feature)]
                    if (val.size() >= 2 && static_cast<uint8_t>(val[1]) != 0x01) {
                        isInput = false;
                    }
                }
                if (isInput && chr->subscribe(true, hidNotifyCallback)) {
                    ++subscribed;
                }
            }
        }
    }

    // Fallback: subscribe to Boot Keyboard Input Report (0x2A22) if Report mode had none.
    if (subscribed == 0) {
        NimBLERemoteCharacteristic* bootChr = hidSvc->getCharacteristic(NimBLEUUID(kUuidBootKbInput));
        if (bootChr && bootChr->canNotify()) {
            NimBLERemoteCharacteristic* protoMode = hidSvc->getCharacteristic(NimBLEUUID(kUuidProtocolMode));
            if (protoMode && protoMode->canWriteNoResponse()) {
                uint8_t bootMode = 0x00;
                protoMode->writeValue(&bootMode, 1, false);
            }
            if (bootChr->subscribe(true, hidNotifyCallback)) {
                ++subscribed;
            }
        }
    }

    return subscribed > 0;
}

void readGapDeviceNameIfMissing(NimBLEClient* client, char* nameBuf, size_t cap) {
    if (!client || !client->isConnected() || !nameBuf || cap == 0) return;
    if (nameBuf[0] != '\0' && std::strcmp(nameBuf, "BLE HID KEYBOARD") != 0) {
        return;
    }
    NimBLERemoteService* gapSvc = client->getService(NimBLEUUID(kUuidGapService));
    if (!gapSvc) return;
    NimBLERemoteCharacteristic* nameChr = gapSvc->getCharacteristic(NimBLEUUID(kUuidDeviceName));
    if (!nameChr || !nameChr->canRead()) return;
    const std::string gapName = nameChr->readValue();
    if (!gapName.empty()) {
        copyStr(nameBuf, cap, gapName.c_str());
    }
}

void disconnectClientNow() {
    if (gClient) {
        if (gClient->isConnected()) {
            gClient->disconnect();
        }
    }
    portENTER_CRITICAL(&gMux);
    gConnected = false;
    gConnectedName[0] = '\0';
    gConnectedAddr[0] = '\0';
    gActivePasskey = 0;
    gDecoder.reset();
    ++gRevision;
    portEXIT_CRITICAL(&gMux);
}

bool performConnect(const char* addrStr,
                    uint8_t addrType,
                    const char* initialName,
                    bool isNewPair,
                    bool silentReconnect) {
    ensureNimbleInit();

    NimBLEScan* scan = NimBLEDevice::getScan();
    if (scan && scan->isScanning()) {
        scan->stop();
    }

    if (gClient && gClient->isConnected()) {
        gClient->disconnect();
    }
    if (!gClient) {
        gClient = NimBLEDevice::createClient();
        if (!gClient) {
            if (!silentReconnect) {
                portENTER_CRITICAL(&gMux);
                setErrorLocked("BLE client allocation failed");
                setStateLocked(BleKeyboardState::Failed);
                portEXIT_CRITICAL(&gMux);
            }
            return false;
        }
        gClient->setClientCallbacks(&gClientCallbacks, false);
        gClient->setConnectTimeout(6);
    }

    char resolvedName[33] = {0};
    copyStr(resolvedName, sizeof(resolvedName),
            (initialName && initialName[0] != '\0') ? initialName : "BLE KEYBOARD");

    NimBLEAddress targetAddr(std::string(addrStr), addrType);

    // If reconnecting silently after reboot, also do a quick 2s scan to catch
    // keyboards that use a Resolvable Private Address (RPA) or only wake on advert.
    if (silentReconnect) {
        NimBLEScan* rScan = NimBLEDevice::getScan();
        if (rScan) {
            rScan->setAdvertisedDeviceCallbacks(nullptr);
            rScan->setActiveScan(true);
            rScan->setInterval(80);
            rScan->setWindow(60);
            NimBLEScanResults results = rScan->start(2, false);
            for (int i = 0; i < results.getCount(); ++i) {
                NimBLEAdvertisedDevice dev = results.getDevice(i);
                char foundMac[18] = {0};
                toUpperMac(foundMac, sizeof(foundMac), dev.getAddress().toString());
                if (macEqualsIgnoreCase(foundMac, addrStr) ||
                    NimBLEDevice::isBonded(dev.getAddress())) {
                    targetAddr = dev.getAddress();
                    break;
                }
            }
            rScan->clearResults();
        }
    }

    const bool alreadyBonded = NimBLEDevice::isBonded(targetAddr);
    uint32_t pin = 0;
    if (isNewPair && !alreadyBonded) {
        pin = 100000u + (esp_random() % 900000u);
        NimBLEDevice::setSecurityPasskey(pin);
    }

    if (!silentReconnect) {
        portENTER_CRITICAL(&gMux);
        copyStr(gConnectedName, sizeof(gConnectedName), resolvedName);
        copyStr(gConnectedAddr, sizeof(gConnectedAddr), addrStr);
        gActivePasskey = pin;
        setStateLocked(pin != 0 ? BleKeyboardState::PairingPin : BleKeyboardState::Connecting);
        portEXIT_CRITICAL(&gMux);
    }

    if (!gClient->connect(targetAddr, false)) {
        if (!silentReconnect) {
            portENTER_CRITICAL(&gMux);
            gActivePasskey = 0;
            setErrorLocked("Connect failed (is keyboard in pairing mode?)");
            setStateLocked(BleKeyboardState::Failed);
            portEXIT_CRITICAL(&gMux);
        }
        return false;
    }

    // Request encrypted & bonded link (triggers Passkey Entry or Just Works automatically).
    if (!gClient->secureConnection()) {
        Serial.println("[ble-kb] secureConnection returned false; continuing to check HID");
    }

    readGapDeviceNameIfMissing(gClient, resolvedName, sizeof(resolvedName));

    if (!subscribeHidInputReports(gClient)) {
        gClient->disconnect();
        if (!silentReconnect) {
            portENTER_CRITICAL(&gMux);
            gActivePasskey = 0;
            setErrorLocked("No BLE HID keyboard service found");
            setStateLocked(BleKeyboardState::Failed);
            portEXIT_CRITICAL(&gMux);
        }
        return false;
    }

    char finalMac[18] = {0};
    toUpperMac(finalMac, sizeof(finalMac), targetAddr.toString());
    const uint8_t finalType = targetAddr.getType();

    savePrefsToNvs(true, finalMac, finalType, resolvedName);

    portENTER_CRITICAL(&gMux);
    gEnabled = true;
    gConnected = true;
    gActivePasskey = 0;
    gDecoder.reset();
    copyStr(gSavedAddr, sizeof(gSavedAddr), finalMac);
    gSavedAddrType = finalType;
    copyStr(gSavedName, sizeof(gSavedName), resolvedName);
    copyStr(gConnectedAddr, sizeof(gConnectedAddr), finalMac);
    copyStr(gConnectedName, sizeof(gConnectedName), resolvedName);
    gLastError[0] = '\0';
    setStateLocked(BleKeyboardState::Connected);
    portEXIT_CRITICAL(&gMux);

    Serial.printf("[ble-kb] connected name=%s mac=%s\n", resolvedName, finalMac);
    return true;
}

void workerTaskMain(void* /*arg*/) {
    uint32_t lastAutoReconnectMs = 0;

    while (!gShutdownRequested) {
        bool doScan = false;
        uint32_t scanDur = 6;
        bool doConnect = false;
        bool isNewPair = false;
        char targetAddr[18] = {0};
        uint8_t targetType = 0;
        char targetName[33] = {0};
        bool doDisconnect = false;
        bool doForget = false;

        portENTER_CRITICAL(&gMux);
        if (gCmdDisconnect) {
            doDisconnect = true;
            doForget = gCmdForget;
            gCmdDisconnect = false;
            gCmdForget = false;
        } else if (gCmdConnectTarget) {
            doConnect = true;
            isNewPair = gCmdConnectIsNewPair;
            copyStr(targetAddr, sizeof(targetAddr), gTargetAddr);
            targetType = gTargetAddrType;
            copyStr(targetName, sizeof(targetName), gTargetName);
            gCmdConnectTarget = false;
        } else if (gCmdScan) {
            doScan = true;
            scanDur = gCmdScanDurationSec;
            gCmdScan = false;
        }
        portEXIT_CRITICAL(&gMux);

        if (doDisconnect) {
            disconnectClientNow();
            if (doForget) {
                char oldAddr[18] = {0};
                uint8_t oldType = 0;
                portENTER_CRITICAL(&gMux);
                copyStr(oldAddr, sizeof(oldAddr), gSavedAddr);
                oldType = gSavedAddrType;
                gSavedAddr[0] = '\0';
                gSavedName[0] = '\0';
                gSavedAddrType = 0;
                gEnabled = false;
                setStateLocked(BleKeyboardState::Disabled);
                portEXIT_CRITICAL(&gMux);

                if (gNimbleInit && oldAddr[0] != '\0') {
                    NimBLEDevice::deleteBond(NimBLEAddress(std::string(oldAddr), oldType));
                }
                savePrefsToNvs(false, "", 0, "");
            } else {
                portENTER_CRITICAL(&gMux);
                setStateLocked(gEnabled ? BleKeyboardState::Idle : BleKeyboardState::Disabled);
                portEXIT_CRITICAL(&gMux);
            }
            continue;
        }

        if (doConnect) {
            performConnect(targetAddr, targetType, targetName, isNewPair, false);
            lastAutoReconnectMs = millis();
            continue;
        }

        if (doScan) {
            ensureNimbleInit();
            NimBLEScan* scan = NimBLEDevice::getScan();
            if (scan) {
                scan->stop();
                scan->clearResults();
                portENTER_CRITICAL(&gMux);
                gDeviceCount = 0;
                gLastError[0] = '\0';
                setStateLocked(BleKeyboardState::Scanning);
                portEXIT_CRITICAL(&gMux);

                scan->setAdvertisedDeviceCallbacks(&gScanCallbacks, true);
                scan->setActiveScan(true);
                scan->setInterval(80);
                scan->setWindow(60);
                scan->setMaxResults(0);  // Stream results via callback to save RAM
                scan->start(scanDur, false);
                scan->stop();
                scan->setAdvertisedDeviceCallbacks(nullptr);

                portENTER_CRITICAL(&gMux);
                if (gState == BleKeyboardState::Scanning) {
                    setStateLocked(BleKeyboardState::ScanReady);
                }
                portEXIT_CRITICAL(&gMux);
            }
            lastAutoReconnectMs = millis();
            continue;
        }

        // Background auto-reconnect for saved bonded keyboard (non-intrusive).
        const uint32_t now = millis();
        bool shouldAuto = false;
        char savedAddr[18] = {0};
        uint8_t savedType = 0;
        char savedName[33] = {0};

        portENTER_CRITICAL(&gMux);
        if (gAutoReconnect && gEnabled && !gConnected && gSavedAddr[0] != '\0' &&
            gState == BleKeyboardState::Idle &&
            (lastAutoReconnectMs == 0 || (now - lastAutoReconnectMs) >= 5000u)) {
            shouldAuto = true;
            copyStr(savedAddr, sizeof(savedAddr), gSavedAddr);
            savedType = gSavedAddrType;
            copyStr(savedName, sizeof(savedName), gSavedName);
        }
        portEXIT_CRITICAL(&gMux);

        if (shouldAuto) {
            lastAutoReconnectMs = now;
            performConnect(savedAddr, savedType, savedName, false, true);
        }

        vTaskDelay(pdMS_TO_TICKS(100));
    }

    disconnectClientNow();
    gWorkerTask = nullptr;
    vTaskDelete(nullptr);
}

void ensureWorkerStarted() {
    if (gWorkerTask) return;
    gShutdownRequested = false;
    xTaskCreatePinnedToCore(workerTaskMain, "ble_kb_worker", 6144, nullptr, 1, &gWorkerTask, 0);
}

}  // namespace

BleKeyboardManager& BleKeyboardManager::instance() {
    static BleKeyboardManager inst;
    return inst;
}

void BleKeyboardManager::begin(bool autoReconnect) {
    if (gBegun) return;
    gBegun = true;
    gAutoReconnect = autoReconnect;
    loadPrefsFromNvs();

    bool startNow = false;
    portENTER_CRITICAL(&gMux);
    startNow = gAutoReconnect && gEnabled && gSavedAddr[0] != '\0';
    portEXIT_CRITICAL(&gMux);

    // Only initialize NimBLE & worker on boot if a paired keyboard is enabled in NVS.
    if (startNow) {
        ensureWorkerStarted();
    }
}

void BleKeyboardManager::update() {
    // Work is driven asynchronously on ble_kb_worker; nothing blocking on loop().
}

void BleKeyboardManager::shutdown() {
    if (!gWorkerTask) return;
    gShutdownRequested = true;
    if (gNimbleInit) {
        NimBLEScan* scan = NimBLEDevice::getScan();
        if (scan && scan->isScanning()) scan->stop();
    }
    const uint32_t start = millis();
    while (gWorkerTask && (millis() - start) < 300u) {
        delay(10);
    }
}

bool BleKeyboardManager::startScan(uint32_t durationSec) {
    ensureWorkerStarted();
    portENTER_CRITICAL(&gMux);
    gCmdScan = true;
    gCmdScanDurationSec = durationSec > 0 ? durationSec : 6;
    gCmdConnectTarget = false;
    setStateLocked(BleKeyboardState::Scanning);
    portEXIT_CRITICAL(&gMux);
    return true;
}

void BleKeyboardManager::stopScan() {
    if (gNimbleInit) {
        NimBLEScan* scan = NimBLEDevice::getScan();
        if (scan && scan->isScanning()) {
            scan->stop();
        }
    }
}

bool BleKeyboardManager::connectToScanned(size_t index) {
    ensureWorkerStarted();
    portENTER_CRITICAL(&gMux);
    if (index >= gDeviceCount) {
        portEXIT_CRITICAL(&gMux);
        return false;
    }
    copyStr(gTargetAddr, sizeof(gTargetAddr), gDevices[index].address);
    gTargetAddrType = gDevices[index].addressType;
    copyStr(gTargetName, sizeof(gTargetName), gDevices[index].name);
    gCmdConnectIsNewPair = true;
    gCmdConnectTarget = true;
    gCmdScan = false;
    setStateLocked(BleKeyboardState::Connecting);
    portEXIT_CRITICAL(&gMux);
    stopScan();
    return true;
}

bool BleKeyboardManager::reconnectSaved() {
    ensureWorkerStarted();
    portENTER_CRITICAL(&gMux);
    if (gSavedAddr[0] == '\0') {
        portEXIT_CRITICAL(&gMux);
        return false;
    }
    gEnabled = true;
    copyStr(gTargetAddr, sizeof(gTargetAddr), gSavedAddr);
    gTargetAddrType = gSavedAddrType;
    copyStr(gTargetName, sizeof(gTargetName), gSavedName);
    gCmdConnectIsNewPair = false;
    gCmdConnectTarget = true;
    gCmdScan = false;
    setStateLocked(BleKeyboardState::Connecting);
    portEXIT_CRITICAL(&gMux);
    return true;
}

bool BleKeyboardManager::restoreSavedDevice(const char* address,
                                            uint8_t addressType,
                                            const char* name,
                                            bool autoReconnectNow) {
    if (!address || address[0] == '\0') return false;

    char cleanName[33] = {0};
    copyStr(cleanName, sizeof(cleanName),
            (name && name[0] != '\0') ? name : "BLE KEYBOARD");

    portENTER_CRITICAL(&gMux);
    copyStr(gSavedAddr, sizeof(gSavedAddr), address);
    gSavedAddrType = addressType;
    copyStr(gSavedName, sizeof(gSavedName), cleanName);
    gEnabled = true;
    if (!gConnected) {
        setStateLocked(BleKeyboardState::Idle);
    }
    ++gRevision;
    portEXIT_CRITICAL(&gMux);

    savePrefsToNvs(true, address, addressType, cleanName);
    if (autoReconnectNow) {
        ensureWorkerStarted();
    }
    return true;
}

void BleKeyboardManager::disconnect(bool forgetSaved) {
    if (!gWorkerTask && !forgetSaved) {
        return;
    }
    if (!gWorkerTask && forgetSaved) {
        portENTER_CRITICAL(&gMux);
        gSavedAddr[0] = '\0';
        gSavedName[0] = '\0';
        gSavedAddrType = 0;
        gEnabled = false;
        setStateLocked(BleKeyboardState::Disabled);
        portEXIT_CRITICAL(&gMux);
        savePrefsToNvs(false, "", 0, "");
        return;
    }
    portENTER_CRITICAL(&gMux);
    gCmdDisconnect = true;
    gCmdForget = forgetSaved;
    gCmdConnectTarget = false;
    gCmdScan = false;
    portEXIT_CRITICAL(&gMux);
    stopScan();
}

void BleKeyboardManager::setEnabled(bool enabled) {
    char savedAddr[18] = {0};
    uint8_t savedType = 0;
    char savedName[33] = {0};

    portENTER_CRITICAL(&gMux);
    gEnabled = enabled;
    copyStr(savedAddr, sizeof(savedAddr), gSavedAddr);
    savedType = gSavedAddrType;
    copyStr(savedName, sizeof(savedName), gSavedName);
    if (!enabled) {
        setStateLocked(BleKeyboardState::Disabled);
    } else if (!gConnected) {
        setStateLocked(BleKeyboardState::Idle);
    }
    portEXIT_CRITICAL(&gMux);

    savePrefsToNvs(enabled, savedAddr, savedType, savedName);

    if (!enabled) {
        disconnect(false);
    } else if (savedAddr[0] != '\0') {
        ensureWorkerStarted();
    }
}

bool BleKeyboardManager::popKeyEvent(KeyEvent& outEvent,
                                     uint32_t nowMs,
                                     uint32_t repeatDelayMs,
                                     uint32_t repeatRateMs) {
    portENTER_CRITICAL(&gMux);
    if (gQueueTail != gQueueHead) {
        outEvent = gQueue[gQueueTail];
        gQueueTail = (gQueueTail + 1) % kEventQueueSize;
        portEXIT_CRITICAL(&gMux);
        return true;
    }

    if (gConnected) {
        KeyEvent held;
        if (gDecoder.hasHeldKey(held)) {
            if ((nowMs - gLastBleKeyMs) >= repeatDelayMs &&
                (nowMs - gLastBleRepeatMs) >= repeatRateMs) {
                gLastBleRepeatMs = nowMs;
                held.isRepeat = true;
                outEvent = held;
                portEXIT_CRITICAL(&gMux);
                return true;
            }
        }
    }
    portEXIT_CRITICAL(&gMux);
    return false;
}

BleKeyboardState BleKeyboardManager::state() const {
    portENTER_CRITICAL(&gMux);
    const BleKeyboardState s = gState;
    portEXIT_CRITICAL(&gMux);
    return s;
}

bool BleKeyboardManager::isEnabled() const {
    portENTER_CRITICAL(&gMux);
    const bool e = gEnabled;
    portEXIT_CRITICAL(&gMux);
    return e;
}

bool BleKeyboardManager::isConnected() const {
    portENTER_CRITICAL(&gMux);
    const bool c = gConnected;
    portEXIT_CRITICAL(&gMux);
    return c;
}

bool BleKeyboardManager::hasSavedDevice() const {
    portENTER_CRITICAL(&gMux);
    const bool h = (gSavedAddr[0] != '\0');
    portEXIT_CRITICAL(&gMux);
    return h;
}

void BleKeyboardManager::copySavedName(char* out, size_t cap) const {
    portENTER_CRITICAL(&gMux);
    copyStr(out, cap, gSavedName);
    portEXIT_CRITICAL(&gMux);
}

void BleKeyboardManager::copySavedAddress(char* out, size_t cap) const {
    portENTER_CRITICAL(&gMux);
    copyStr(out, cap, gSavedAddr);
    portEXIT_CRITICAL(&gMux);
}

uint8_t BleKeyboardManager::savedAddressType() const {
    portENTER_CRITICAL(&gMux);
    const uint8_t t = gSavedAddrType;
    portEXIT_CRITICAL(&gMux);
    return t;
}

void BleKeyboardManager::copyConnectedName(char* out, size_t cap) const {
    portENTER_CRITICAL(&gMux);
    copyStr(out, cap, gConnectedName);
    portEXIT_CRITICAL(&gMux);
}

void BleKeyboardManager::copyConnectedAddress(char* out, size_t cap) const {
    portENTER_CRITICAL(&gMux);
    copyStr(out, cap, gConnectedAddr);
    portEXIT_CRITICAL(&gMux);
}

void BleKeyboardManager::copyLastError(char* out, size_t cap) const {
    portENTER_CRITICAL(&gMux);
    copyStr(out, cap, gLastError);
    portEXIT_CRITICAL(&gMux);
}

uint32_t BleKeyboardManager::activePasskey() const {
    portENTER_CRITICAL(&gMux);
    const uint32_t p = gActivePasskey;
    portEXIT_CRITICAL(&gMux);
    return p;
}

size_t BleKeyboardManager::deviceCount() const {
    portENTER_CRITICAL(&gMux);
    const size_t n = gDeviceCount;
    portEXIT_CRITICAL(&gMux);
    return n;
}

bool BleKeyboardManager::copyDeviceAt(size_t index, BleScannedDevice& out) const {
    portENTER_CRITICAL(&gMux);
    if (index >= gDeviceCount) {
        portEXIT_CRITICAL(&gMux);
        return false;
    }
    out = gDevices[index];
    portEXIT_CRITICAL(&gMux);
    return true;
}

uint32_t BleKeyboardManager::revision() const {
    portENTER_CRITICAL(&gMux);
    const uint32_t r = gRevision;
    portEXIT_CRITICAL(&gMux);
    return r;
}

#endif  // CARDPUTER_ENABLE_BLE_KEYBOARD

}  // namespace cardputer_os
