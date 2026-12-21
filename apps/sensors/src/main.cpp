#include <Arduino.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <M5Cardputer.h>
#include <WiFi.h>
#include <esp_mac.h>

#include <cstdio>
#include <cstring>

#include "AppLifecycle.h"
#include "ConfigStore.h"
#include "DisplayManager.h"
#include "DisplayProfile.h"
#include "KeyboardManager.h"
#include "NetworkManager.h"
#include "RemoteCastServer.h"
#include "SensorMath.h"
#include "SensorTypes.h"
#include "SensorsRenderer.h"
#include "StorageManager.h"

using namespace cardputer_os;
using namespace cardputer_os::sensors_app;

namespace {

ConfigStore gConfig;
StorageManager gStorage;
DisplayManager gDisplay;
KeyboardManager gKeyboard;
NetworkManager gNetwork;
RemoteCastServer gRemoteCast;
DisplayProfile gProfile;

SensorsModel gModel;
SensorsRenderer gRenderer;

// Static audio capture buffer (512 bytes) keeps loopTask stack minimal.
int16_t gMicSamples[kMicFftSize];
bool gMicStarted = false;
bool gMicRecording = false;

uint32_t gLastImuMs = 0;
uint32_t gLastTempMs = 0;
uint32_t gLastRadioMs = 0;
uint32_t gLastMicDecayMs = 0;
bool gPrevFnTabHeld = false;
bool gNeedExtDraw = true;
bool gNeedIntDraw = true;

// ---- BLE Peer Tracking (thread-safe via spinlock) ----
struct BlePeerSlot {
    bool used = false;
    uint16_t connId = 0;
    char mac[18] = {0};
};

portMUX_TYPE gBleMux = portMUX_INITIALIZER_UNLOCKED;
BlePeerSlot gBleSlots[kMaxBlePeers]{};
BLEServer* gBleServer = nullptr;
bool gBleStateDirty = false;

void formatMacAddress(const uint8_t mac[6], char* out, size_t cap) {
    std::snprintf(out, cap, "%02X:%02X:%02X:%02X:%02X:%02X",
                  mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

class SensorsBleServerCallbacks : public BLEServerCallbacks {
public:
    void onConnect(BLEServer* /*pServer*/, esp_ble_gatts_cb_param_t* param) override {
        if (!param) return;
        char macStr[18] = {0};
        formatMacAddress(param->connect.remote_bda, macStr, sizeof(macStr));
        const uint16_t cid = param->connect.conn_id;
        portENTER_CRITICAL(&gBleMux);
        for (size_t i = 0; i < kMaxBlePeers; ++i) {
            if (!gBleSlots[i].used) {
                gBleSlots[i].used = true;
                gBleSlots[i].connId = cid;
                std::strncpy(gBleSlots[i].mac, macStr, sizeof(gBleSlots[i].mac) - 1);
                gBleSlots[i].mac[sizeof(gBleSlots[i].mac) - 1] = '\0';
                break;
            }
        }
        gBleStateDirty = true;
        portEXIT_CRITICAL(&gBleMux);
        // Keep advertising so multiple peers can be observed.
        BLEDevice::startAdvertising();
    }

    void onDisconnect(BLEServer* pServer, esp_ble_gatts_cb_param_t* param) override {
        portENTER_CRITICAL(&gBleMux);
        if (param) {
            const uint16_t cid = param->disconnect.conn_id;
            for (size_t i = 0; i < kMaxBlePeers; ++i) {
                if (gBleSlots[i].used && gBleSlots[i].connId == cid) {
                    gBleSlots[i].used = false;
                    gBleSlots[i].mac[0] = '\0';
                }
            }
        } else {
            for (size_t i = 0; i < kMaxBlePeers; ++i) {
                gBleSlots[i].used = false;
                gBleSlots[i].mac[0] = '\0';
            }
        }
        gBleStateDirty = true;
        portEXIT_CRITICAL(&gBleMux);
        if (pServer) {
            pServer->startAdvertising();
        }
    }
};

SensorsBleServerCallbacks gBleCallbacks;

void readHardwareBleMac(char* out, size_t cap) {
    uint8_t mac[6] = {0};
    if (esp_read_mac(mac, ESP_MAC_BT) == ESP_OK) {
        formatMacAddress(mac, out, cap);
    } else {
        std::strncpy(out, "--:--:--:--:--:--", cap - 1);
        out[cap - 1] = '\0';
    }
}

void setBleEnabled(bool enable) {
    if (enable == gModel.radio.bleEnabled) return;

    if (enable) {
        portENTER_CRITICAL(&gBleMux);
        for (size_t i = 0; i < kMaxBlePeers; ++i) {
            gBleSlots[i].used = false;
            gBleSlots[i].mac[0] = '\0';
        }
        gBleStateDirty = true;
        portEXIT_CRITICAL(&gBleMux);

        BLEDevice::init("ADV-Sensors");
        gBleServer = BLEDevice::createServer();
        if (gBleServer) {
            gBleServer->setCallbacks(&gBleCallbacks);
            // Minimal Device Information Service (0x180A) so peers see a valid GATT profile.
            BLEService* infoSvc = gBleServer->createService(BLEUUID((uint16_t)0x180A));
            if (infoSvc) infoSvc->start();
            BLEAdvertising* adv = BLEDevice::getAdvertising();
            if (adv) {
                adv->addServiceUUID(BLEUUID((uint16_t)0x180A));
                adv->setScanResponse(true);
            }
            BLEDevice::startAdvertising();
        }
        const std::string addrStr = BLEDevice::getAddress().toString();
        if (!addrStr.empty()) {
            char upperMac[18] = {0};
            for (size_t i = 0; i < addrStr.size() && i < sizeof(upperMac) - 1; ++i) {
                char c = addrStr[i];
                if (c >= 'a' && c <= 'f') c = static_cast<char>(c - 'a' + 'A');
                upperMac[i] = c;
            }
            std::strncpy(gModel.radio.bleMac, upperMac, sizeof(gModel.radio.bleMac) - 1);
            gModel.radio.bleMac[sizeof(gModel.radio.bleMac) - 1] = '\0';
        }
        gModel.radio.bleEnabled = true;
    } else {
        if (BLEDevice::getInitialized()) {
            BLEDevice::getAdvertising()->stop();
            // Pass false so BT memory is kept and BLE can be toggled back ON cleanly.
            BLEDevice::deinit(false);
        }
        gBleServer = nullptr;
        portENTER_CRITICAL(&gBleMux);
        for (size_t i = 0; i < kMaxBlePeers; ++i) {
            gBleSlots[i].used = false;
            gBleSlots[i].mac[0] = '\0';
        }
        gBleStateDirty = true;
        portEXIT_CRITICAL(&gBleMux);
        gModel.radio.bleEnabled = false;
    }
    gNeedExtDraw = true;
    gNeedIntDraw = true;
}

void syncBlePeersIntoModel() {
    bool dirty = false;
    portENTER_CRITICAL(&gBleMux);
    dirty = gBleStateDirty;
    gBleStateDirty = false;
    if (dirty) {
        size_t count = 0;
        for (size_t i = 0; i < kMaxBlePeers; ++i) {
            if (gBleSlots[i].used) {
                std::strncpy(gModel.radio.blePeers[count], gBleSlots[i].mac,
                             sizeof(gModel.radio.blePeers[count]) - 1);
                gModel.radio.blePeers[count][sizeof(gModel.radio.blePeers[count]) - 1] = '\0';
                ++count;
            }
        }
        for (size_t i = count; i < kMaxBlePeers; ++i) {
            gModel.radio.blePeers[i][0] = '\0';
        }
        gModel.radio.bleConnectedCount = count;
    }
    portEXIT_CRITICAL(&gBleMux);
    if (dirty) {
        gNeedExtDraw = true;
        gNeedIntDraw = true;
    }
}

void stopMicIfRunning() {
    if (gMicStarted) {
        M5Cardputer.Mic.end();
        gMicStarted = false;
        gMicRecording = false;
        gModel.mic.active = false;
    }
}

void startMicIfNeeded() {
    if (!gMicStarted && gModel.mic.available) {
        M5Cardputer.Speaker.end();
        if (M5Cardputer.Mic.begin()) {
            gMicStarted = true;
            gMicRecording = false;
            gModel.mic.active = true;
        }
    }
}

void switchTab(SensorTab next) {
    if (gModel.activeTab == next) return;
    if (gModel.activeTab == SensorTab::Mic) {
        stopMicIfRunning();
    }
    gModel.activeTab = next;
    if (next == SensorTab::Mic) {
        startMicIfNeeded();
    }
    gNeedExtDraw = true;
    gNeedIntDraw = true;
}

void cycleTab(int delta) {
    const int count = static_cast<int>(SensorTab::Count);
    int idx = (static_cast<int>(gModel.activeTab) + delta) % count;
    if (idx < 0) idx += count;
    switchTab(static_cast<SensorTab>(idx));
}

void sampleTemperatureAndBattery(uint32_t nowMs) {
    gLastTempMs = nowMs;
    const float socC = temperatureRead();
    if (socC > -40.0f && socC < 130.0f) {
        pushTempSample(gModel.temp, socC);
    }
    if (gModel.imu.available) {
        float imuT = 0.0f;
        if (M5.Imu.getTemp(&imuT)) {
            gModel.imu.imuTempC = imuT;
            gModel.imu.imuTempValid = true;
            gModel.temp.imuTempC = imuT;
            gModel.temp.imuValid = true;
        }
    }
    gModel.temp.batteryMv = M5.Power.getBatteryVoltage();
    gModel.temp.batteryPct = M5.Power.getBatteryLevel();
}

void pollRadioTelemetry(uint32_t nowMs) {
    gLastRadioMs = nowMs;
    gModel.radio.wifiEnabled = gNetwork.radioEnabled();
    gModel.radio.wifiConnected = gNetwork.connected();

    if (!gModel.radio.wifiEnabled) {
        std::strcpy(gModel.radio.wifiStatus, "DISABLED");
        gModel.radio.wifiSsid[0] = '\0';
        gModel.radio.wifiChannel = 0;
        gModel.radio.wifiRssi = -127;
        gModel.radio.wifiIp[0] = '\0';
    } else if (gModel.radio.wifiConnected) {
        std::strcpy(gModel.radio.wifiStatus, "CONNECTED");
        std::strncpy(gModel.radio.wifiSsid, gNetwork.connectedSsid(),
                     sizeof(gModel.radio.wifiSsid) - 1);
        gModel.radio.wifiSsid[sizeof(gModel.radio.wifiSsid) - 1] = '\0';
        gModel.radio.wifiChannel = WiFi.channel();
        gModel.radio.wifiRssi = WiFi.RSSI();
        const String ip = gNetwork.ipAddress();
        std::strncpy(gModel.radio.wifiIp, ip.c_str(), sizeof(gModel.radio.wifiIp) - 1);
        gModel.radio.wifiIp[sizeof(gModel.radio.wifiIp) - 1] = '\0';
    } else {
        switch (gNetwork.state()) {
            case NetworkState::Connecting: std::strcpy(gModel.radio.wifiStatus, "CONNECTING..."); break;
            case NetworkState::Scanning:   std::strcpy(gModel.radio.wifiStatus, "SCANNING..."); break;
            case NetworkState::Failed:     std::strcpy(gModel.radio.wifiStatus, "CONN FAILED"); break;
            default:                       std::strcpy(gModel.radio.wifiStatus, "IDLE"); break;
        }
        gModel.radio.wifiSsid[0] = '\0';
        gModel.radio.wifiChannel = 0;
        gModel.radio.wifiRssi = -127;
        gModel.radio.wifiIp[0] = '\0';
    }

    syncBlePeersIntoModel();
}

void updateKeyboardMatrixState() {
    KeyboardMatrixState next{};
    const auto& keys = M5Cardputer.Keyboard.keyList();
    for (const auto& pt : keys) {
        if (pt.y >= 0 && pt.y < kKbRows && pt.x >= 0 && pt.x < kKbCols) {
            next.pressed[pt.y][pt.x] = true;
            ++next.pressedCount;
        }
    }
    const auto& ks = M5Cardputer.Keyboard.keysState();
    next.shiftActive = ks.shift;
    next.capsActive = M5Cardputer.Keyboard.capslocked();
    next.fnActive = ks.fn;
    next.ctrlActive = ks.ctrl;
    next.optActive = ks.opt;
    next.altActive = ks.alt;
    formatKeyboardCombo(next, next.comboText, sizeof(next.comboText));

    const bool changed =
        (std::memcmp(next.pressed, gModel.kb.pressed, sizeof(next.pressed)) != 0) ||
        (next.shiftActive != gModel.kb.shiftActive) ||
        (next.capsActive != gModel.kb.capsActive) ||
        (next.fnActive != gModel.kb.fnActive) ||
        (next.ctrlActive != gModel.kb.ctrlActive) ||
        (next.optActive != gModel.kb.optActive) ||
        (next.altActive != gModel.kb.altActive);

    if (changed) {
        gModel.kb = next;
        gNeedExtDraw = true;
        gNeedIntDraw = true;
    }

    // Fn+Tab exits the Keyboard test tab cleanly (rising-edge triggered).
    const bool fnTabHeld = ks.fn && ks.tab;
    if (fnTabHeld && !gPrevFnTabHeld) {
        cycleTab(1);
    }
    gPrevFnTabHeld = fnTabHeld;
}

void returnToConsoleCleanly() {
    gRemoteCast.stop();
    stopMicIfRunning();
    setBleEnabled(false);
    delay(40);
    AppLifecycle::returnToLauncher();
}

void externalRenderThunk(LovyanGFX& d, void* ctx) {
    if (!ctx) return;
    const SensorsModel* m = static_cast<const SensorsModel*>(ctx);
    gRenderer.renderExternal(d, *m);
}

void handleNavigationKeys() {
    KeyEvent ev;
    if (!gKeyboard.poll(ev)) return;
    if (ev.action == KeyAction::None) return;

    // Return to ADV Console from tabs 1..4 via Esc or Q (non-repeat).
    if (!ev.isRepeat &&
        (ev.action == KeyAction::Esc ||
         (!ev.ctrl && ev.action == KeyAction::Char && (ev.ch == 'q' || ev.ch == 'Q')))) {
        returnToConsoleCleanly();
        return;
    }

    // Direct tab jump keys 1..5.
    if (!ev.isRepeat && !ev.ctrl && ev.action == KeyAction::Char &&
        ev.ch >= '1' && ev.ch <= '5') {
        switchTab(static_cast<SensorTab>(ev.ch - '1'));
        return;
    }

    // Previous / Next tab via , / / or Left / Right or Tab.
    if (!ev.isRepeat &&
        (ev.action == KeyAction::Left ||
         (!ev.ctrl && ev.action == KeyAction::Char && ev.ch == ','))) {
        cycleTab(-1);
        return;
    }
    if (!ev.isRepeat &&
        (ev.action == KeyAction::Right || ev.action == KeyAction::Tab ||
         (!ev.ctrl && ev.action == KeyAction::Char && ev.ch == '/'))) {
        cycleTab(1);
        return;
    }

    // Tab-specific controls.
    if (gModel.activeTab == SensorTab::Imu) {
        if (!ev.isRepeat && !ev.ctrl && ev.action == KeyAction::Char &&
            (ev.ch == 'r' || ev.ch == 'R')) {
            resetImuYaw(gModel.imu);
            gNeedExtDraw = true;
            gNeedIntDraw = true;
        }
    } else if (gModel.activeTab == SensorTab::Radio) {
        if (ev.action == KeyAction::Up || ev.action == KeyAction::Down ||
            (!ev.ctrl && ev.action == KeyAction::Char && (ev.ch == ';' || ev.ch == '.'))) {
            gModel.radio.selectedControl = 1 - gModel.radio.selectedControl;
            gNeedExtDraw = true;
            gNeedIntDraw = true;
        } else if (!ev.isRepeat && ev.action == KeyAction::Enter) {
            if (gModel.radio.selectedControl == 0) {
                gNetwork.setRadioEnabled(!gNetwork.radioEnabled());
                pollRadioTelemetry(millis());
            } else {
                setBleEnabled(!gModel.radio.bleEnabled);
                pollRadioTelemetry(millis());
            }
            gNeedExtDraw = true;
            gNeedIntDraw = true;
        } else if (!ev.isRepeat && !ev.ctrl && ev.action == KeyAction::Char &&
                   (ev.ch == 'w' || ev.ch == 'W')) {
            gModel.radio.selectedControl = 0;
            gNetwork.setRadioEnabled(!gNetwork.radioEnabled());
            pollRadioTelemetry(millis());
            gNeedExtDraw = true;
            gNeedIntDraw = true;
        } else if (!ev.isRepeat && !ev.ctrl && ev.action == KeyAction::Char &&
                   (ev.ch == 'b' || ev.ch == 'B')) {
            gModel.radio.selectedControl = 1;
            setBleEnabled(!gModel.radio.bleEnabled);
            pollRadioTelemetry(millis());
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
    cfg.internal_mic = true;
    cfg.internal_spk = false;
    M5Cardputer.begin(cfg, true);

    gKeyboard.begin();

    // Load persisted display profile and apply validated ADV XL external wiring invariants.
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

    gModel.imu.available = M5.Imu.isEnabled();
    gModel.mic.available = M5Cardputer.Mic.isEnabled();
    // Keep Mic off until user enters MIC tab.
    M5Cardputer.Mic.end();

    readHardwareBleMac(gModel.radio.bleMac, sizeof(gModel.radio.bleMac));
    gNetwork.begin(true);
    gRemoteCast.begin(gDisplay, gKeyboard);
    if (gNetwork.connected()) gRemoteCast.start();

    const uint32_t now = millis();
    sampleTemperatureAndBattery(now);
    pollRadioTelemetry(now);
    gLastImuMs = now;
    gNeedExtDraw = true;
    gNeedIntDraw = true;

    Serial.printf("[sensors] ready ext=%d imu=%d mic=%d heap=%lu\n",
                  gModel.externalReady ? 1 : 0,
                  gModel.imu.available ? 1 : 0,
                  gModel.mic.available ? 1 : 0,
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

    // Side G0 button works on ALL tabs (short press = next tab, hold 1.5s = return to Console).
    if (M5Cardputer.BtnA.pressedFor(1500)) {
        returnToConsoleCleanly();
        return;
    }
    if (M5Cardputer.BtnA.wasClicked()) {
        cycleTab(1);
    }

    if (gModel.activeTab == SensorTab::Keyboard) {
        // Keep KeyboardManager's key-release tracking synced without consuming test keys.
        M5Cardputer.Keyboard.isChange();
        updateKeyboardMatrixState();
    } else {
        gPrevFnTabHeld = false;
        handleNavigationKeys();
    }

    // Active-tab sensor polling (each tab updates only its own sensor & dirty region).
    switch (gModel.activeTab) {
        case SensorTab::Imu:
            if (now - gLastImuMs >= 33u) {
                const float dt = static_cast<float>(now - gLastImuMs) * 0.001f;
                gLastImuMs = now;
                if (gModel.imu.available) {
                    M5.Imu.update();
                    M5.Imu.getAccel(&gModel.imu.ax, &gModel.imu.ay, &gModel.imu.az);
                    M5.Imu.getGyro(&gModel.imu.gx, &gModel.imu.gy, &gModel.imu.gz);
                    float imuT = 0.0f;
                    if (M5.Imu.getTemp(&imuT)) {
                        gModel.imu.imuTempC = imuT;
                        gModel.imu.imuTempValid = true;
                    }
                    updateImuOrientation(gModel.imu, dt);
                    gNeedExtDraw = true;
                    gNeedIntDraw = true;
                }
            }
            break;

        case SensorTab::Mic:
            if (gMicStarted) {
                if (!gMicRecording) {
                    if (M5Cardputer.Mic.record(gMicSamples, kMicFftSize, kMicSampleRate)) {
                        gMicRecording = true;
                    }
                } else if (!M5Cardputer.Mic.isRecording()) {
                    gMicRecording = false;
                    analyzeMicFrame(gMicSamples, kMicFftSize, kMicSampleRate, gModel.mic);
                    gNeedExtDraw = true;
                    gNeedIntDraw = true;
                }
            } else if (now - gLastMicDecayMs >= 50u) {
                gLastMicDecayMs = now;
                decayMicState(gModel.mic);
                gNeedExtDraw = true;
                gNeedIntDraw = true;
            }
            break;

        case SensorTab::Temp:
            if (now - gLastTempMs >= 500u) {
                sampleTemperatureAndBattery(now);
                gNeedExtDraw = true;
                gNeedIntDraw = true;
            }
            break;

        case SensorTab::Radio:
            syncBlePeersIntoModel();
            if (now - gLastRadioMs >= 500u) {
                pollRadioTelemetry(now);
                gNeedExtDraw = true;
                gNeedIntDraw = true;
            }
            break;

        case SensorTab::Keyboard:
        default:
            break;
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
    }

    if (gNeedExtDraw) {
        gDisplay.renderExternal(externalRenderThunk, &gModel);
        gNeedExtDraw = false;
    }

    gRemoteCast.update();
    delay(5);
}
