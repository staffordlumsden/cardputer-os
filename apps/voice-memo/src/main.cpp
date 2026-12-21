#include <Arduino.h>
#include <M5Cardputer.h>
#include <SD.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>

#include "AppLifecycle.h"
#include "ConfigStore.h"
#include "DisplayManager.h"
#include "DisplayProfile.h"
#include "KeyboardManager.h"
#include "NetworkManager.h"
#include "RemoteCastServer.h"
#include "StorageManager.h"
#include "VoiceMath.h"
#include "VoiceRenderer.h"
#include "VoiceTypes.h"

using namespace cardputer_os;
using namespace cardputer_os::voice_memo_app;

namespace {

constexpr const char* kRecordingsDir = "/recordings";
constexpr size_t kRecChunkSamples = 1024;   // 64 ms @ 16 kHz (2048 bytes)
constexpr size_t kPlayChunkSamples = 2048;  // 128 ms @ 16 kHz (4096 bytes)
constexpr size_t kVisibleMemoRows = 4;

ConfigStore gConfig;
StorageManager gStorage;
DisplayManager gDisplay;
KeyboardManager gKeyboard;
NetworkManager gNetwork;
RemoteCastServer gRemoteCast;
DisplayProfile gProfile;

VoiceModel gModel;
VoiceRenderer gRenderer;

// Ping-pong DMA/I2S buffers kept static to keep loopTask stack tiny.
int16_t gRecBuf[2][kRecChunkSamples];
uint8_t gRecActiveBuf = 0;
bool gMicStarted = false;
bool gMicRecording = false;
File gRecFile;
uint32_t gRecDataBytes = 0;
uint32_t gRecStartMs = 0;
char gRecFilename[32]{};

constexpr uint8_t kPlayChannel = 0;
int16_t gPlayBuf[2][kPlayChunkSamples];
std::atomic<bool> gPlayBufBusy[2] = {{false}, {false}};
uint8_t gPlayActiveBuf = 0;
File gPlayFile;
uint32_t gPlaySampleRate = kMicSampleRate;
uint32_t gPlayBytesTotal = 0;
uint32_t gPlayBytesRead = 0;

void onPlayBufferReleased(void*, const void* data, uint8_t) {
    for (size_t i = 0; i < 2; ++i) {
        if (data == gPlayBuf[i]) {
            gPlayBufBusy[i].store(false, std::memory_order_release);
        }
    }
}

uint32_t gLastDrawMs = 0;
bool gNeedExtDraw = true;
bool gNeedIntDraw = true;

void setStatus(const char* msg) {
    std::snprintf(gModel.statusMsg, sizeof(gModel.statusMsg), "%s", msg);
    gNeedExtDraw = true;
    gNeedIntDraw = true;
}

void startMicMonitor() {
    if (!gModel.mic.available || gMicStarted) return;
    M5Cardputer.Speaker.end();
    if (M5Cardputer.Mic.begin()) {
        gMicStarted = true;
        gMicRecording = false;
        gModel.mic.active = true;
    }
}

void stopMic() {
    if (gMicStarted) {
        M5Cardputer.Mic.end();
        gMicStarted = false;
        gMicRecording = false;
        gModel.mic.active = false;
    }
}

void refreshMemoList() {
    gModel.memoCount = 0;
    if (!gStorage.isMounted()) {
        gModel.sdMounted = false;
        return;
    }
    gModel.sdMounted = true;

    SpiBusLock lock(gStorage.spiMutex(), pdMS_TO_TICKS(1000));
    if (!lock.locked()) return;

    if (!SD.exists(kRecordingsDir)) {
        SD.mkdir(kRecordingsDir);
    }

    File dir = SD.open(kRecordingsDir);
    if (!dir || !dir.isDirectory()) {
        if (dir) dir.close();
        return;
    }

    File f = dir.openNextFile();
    while (f && gModel.memoCount < kMaxMemos) {
        if (!f.isDirectory()) {
            const char* rawName = f.name();
            const char* base = std::strrchr(rawName, '/');
            base = base ? (base + 1) : rawName;
            const size_t nlen = std::strlen(base);
            if (nlen > 4 && base[0] != '.' &&
                (std::strcmp(base + nlen - 4, ".wav") == 0 ||
                 std::strcmp(base + nlen - 4, ".WAV") == 0)) {
                MemoEntry& e = gModel.memos[gModel.memoCount++];
                std::strncpy(e.filename, base, sizeof(e.filename) - 1);
                e.filename[sizeof(e.filename) - 1] = '\0';
                e.sizeBytes = static_cast<uint32_t>(f.size());
                const uint32_t pcmBytes = (e.sizeBytes > 44u) ? (e.sizeBytes - 44u) : 0u;
                e.durationSec = pcmBytes / (kMicSampleRate * 2u);
            }
        }
        f.close();
        f = dir.openNextFile();
    }
    dir.close();

    std::sort(gModel.memos, gModel.memos + gModel.memoCount,
              [](const MemoEntry& a, const MemoEntry& b) {
                  return std::strcmp(a.filename, b.filename) > 0;
              });

    if (gModel.memoCount == 0) {
        gModel.selectedMemo = 0;
        gModel.scrollOffset = 0;
    } else if (gModel.selectedMemo >= gModel.memoCount) {
        gModel.selectedMemo = gModel.memoCount - 1;
    }
    gNeedExtDraw = true;
    gNeedIntDraw = true;
}

void startRecording() {
    if (gModel.mode != VoiceMode::Idle) return;
    if (!gStorage.isMounted()) {
        setStatus("NO SD CARD MOUNTED");
        return;
    }
    if (!gModel.mic.available) {
        setStatus("MICROPHONE NOT AVAILABLE");
        return;
    }

    nextMemoFilename(gModel.memos, gModel.memoCount, gRecFilename, sizeof(gRecFilename));
    char fullPath[64];
    std::snprintf(fullPath, sizeof(fullPath), "%s/%s", kRecordingsDir, gRecFilename);

    uint8_t hdr[44];
    buildWavHeader(0, kMicSampleRate, hdr);

    {
        SpiBusLock lock(gStorage.spiMutex(), pdMS_TO_TICKS(1000));
        if (!lock.locked()) {
            setStatus("SD BUS BUSY");
            return;
        }
        if (!SD.exists(kRecordingsDir)) {
            SD.mkdir(kRecordingsDir);
        }
        gRecFile = SD.open(fullPath, FILE_WRITE);
        if (!gRecFile) {
            setStatus("FAILED TO OPEN WAV FILE");
            return;
        }
        gRecFile.write(hdr, sizeof(hdr));
    }

    gRecDataBytes = 0;
    gRecStartMs = millis();
    gModel.recordSec = 0;
    gModel.mode = VoiceMode::Recording;
    startMicMonitor();
    char msg[40];
    std::snprintf(msg, sizeof(msg), "REC: %s", gRecFilename);
    setStatus(msg);
}

void stopRecording() {
    if (gModel.mode != VoiceMode::Recording) return;

    // Wait briefly for any in-flight Mic DMA chunk to finish.
    if (gMicRecording) {
        const uint32_t waitStart = millis();
        while (M5Cardputer.Mic.isRecording() && (millis() - waitStart < 150u)) {
            delay(2);
        }
        if (!M5Cardputer.Mic.isRecording()) {
            SpiBusLock lock(gStorage.spiMutex(), pdMS_TO_TICKS(1000));
            if (lock.locked() && gRecFile) {
                const size_t bytes = kRecChunkSamples * sizeof(int16_t);
                gRecDataBytes += static_cast<uint32_t>(
                    gRecFile.write(reinterpret_cast<const uint8_t*>(gRecBuf[gRecActiveBuf]), bytes));
            }
        }
        gMicRecording = false;
    }

    {
        SpiBusLock lock(gStorage.spiMutex(), pdMS_TO_TICKS(1000));
        if (lock.locked() && gRecFile) {
            uint8_t hdr[44];
            buildWavHeader(gRecDataBytes, kMicSampleRate, hdr);
            gRecFile.seek(0);
            gRecFile.write(hdr, sizeof(hdr));
            gRecFile.close();
        }
    }

    gModel.mode = VoiceMode::Idle;
    refreshMemoList();
    char msg[40];
    std::snprintf(msg, sizeof(msg), "SAVED %s", gRecFilename);
    setStatus(msg);
}

void stopPlayback() {
    if (gModel.mode != VoiceMode::Playing) return;
    M5Cardputer.Speaker.stop(kPlayChannel);
    M5Cardputer.Speaker.end();
    gPlayBufBusy[0].store(false, std::memory_order_release);
    gPlayBufBusy[1].store(false, std::memory_order_release);
    {
        SpiBusLock lock(gStorage.spiMutex(), pdMS_TO_TICKS(1000));
        if (lock.locked() && gPlayFile) {
            gPlayFile.close();
        }
    }
    gModel.mode = VoiceMode::Idle;
    gModel.playPosSec = 0;
    gModel.playTotalSec = 0;
    startMicMonitor();
    setStatus("PLAYBACK STOPPED");
}

void startPlayback() {
    if (gModel.mode != VoiceMode::Idle) return;
    if (!gStorage.isMounted() || gModel.memoCount == 0 ||
        gModel.selectedMemo >= gModel.memoCount) {
        setStatus("NO RECORDING SELECTED");
        return;
    }

    const MemoEntry& entry = gModel.memos[gModel.selectedMemo];
    char fullPath[64];
    std::snprintf(fullPath, sizeof(fullPath), "%s/%s", kRecordingsDir, entry.filename);

    uint8_t hdr[44];
    {
        SpiBusLock lock(gStorage.spiMutex(), pdMS_TO_TICKS(1000));
        if (!lock.locked()) {
            setStatus("SD BUS BUSY");
            return;
        }
        gPlayFile = SD.open(fullPath, FILE_READ);
        if (!gPlayFile) {
            setStatus("CANNOT OPEN WAV");
            return;
        }
        if (gPlayFile.read(hdr, sizeof(hdr)) != sizeof(hdr)) {
            gPlayFile.close();
            setStatus("INVALID WAV HEADER");
            return;
        }
    }

    if (!parseWavHeader(hdr, gPlaySampleRate, gPlayBytesTotal) || gPlayBytesTotal == 0) {
        SpiBusLock lock(gStorage.spiMutex(), pdMS_TO_TICKS(1000));
        if (lock.locked() && gPlayFile) gPlayFile.close();
        setStatus("UNSUPPORTED WAV FORMAT");
        return;
    }

    stopMic();
    M5Cardputer.Speaker.setBufferReleaseCallback(nullptr, onPlayBufferReleased);
    M5Cardputer.Speaker.begin();
    M5Cardputer.Speaker.setVolume(gModel.volume);

    gPlayBufBusy[0].store(false, std::memory_order_release);
    gPlayBufBusy[1].store(false, std::memory_order_release);
    gPlayBytesRead = 0;
    gPlayActiveBuf = 0;
    gModel.playPosSec = 0;
    gModel.playTotalSec = gPlayBytesTotal / (gPlaySampleRate * 2u);
    gModel.mode = VoiceMode::Playing;

    char msg[40];
    std::snprintf(msg, sizeof(msg), "PLAY: %s", entry.filename);
    setStatus(msg);
}

void deleteSelectedMemo() {
    if (gModel.mode != VoiceMode::Idle || !gStorage.isMounted() ||
        gModel.memoCount == 0 || gModel.selectedMemo >= gModel.memoCount) {
        return;
    }
    char fullPath[64];
    char deletedName[32];
    std::strncpy(deletedName, gModel.memos[gModel.selectedMemo].filename, sizeof(deletedName) - 1);
    deletedName[sizeof(deletedName) - 1] = '\0';
    std::snprintf(fullPath, sizeof(fullPath), "%s/%s", kRecordingsDir, deletedName);

    bool ok = false;
    {
        SpiBusLock lock(gStorage.spiMutex(), pdMS_TO_TICKS(1000));
        if (lock.locked() && SD.exists(fullPath)) {
            ok = SD.remove(fullPath);
        }
    }
    refreshMemoList();
    if (ok) {
        char msg[40];
        std::snprintf(msg, sizeof(msg), "DELETED %s", deletedName);
        setStatus(msg);
    } else {
        setStatus("DELETE FAILED");
    }
}

void externalRenderThunk(LovyanGFX& d, void* ctx) {
    if (!ctx) return;
    const VoiceModel* m = static_cast<const VoiceModel*>(ctx);
    gRenderer.renderExternal(d, *m);
}

void returnToLauncherCleanly() {
    gRemoteCast.stop();
    if (gModel.mode == VoiceMode::Recording) stopRecording();
    if (gModel.mode == VoiceMode::Playing) stopPlayback();
    stopMic();
    AppLifecycle::returnToLauncher();
}

void handleKeys() {
    KeyEvent ev;
    if (!gKeyboard.poll(ev)) return;
    if (ev.action == KeyAction::None || ev.isRepeat) return;

    if (ev.action == KeyAction::Tab) {
        gDisplay.toggleActiveTarget();
        return;
    }

    if (ev.action == KeyAction::Esc ||
        (!ev.ctrl && ev.action == KeyAction::Char && (ev.ch == 'q' || ev.ch == 'Q'))) {
        if (gModel.mode == VoiceMode::Playing && ev.action == KeyAction::Esc) {
            stopPlayback();
            return;
        }
        returnToLauncherCleanly();
        return;
    }

    if (!ev.ctrl && ev.action == KeyAction::Char && (ev.ch == 'r' || ev.ch == 'R')) {
        if (gModel.mode == VoiceMode::Recording) {
            stopRecording();
        } else if (gModel.mode == VoiceMode::Idle) {
            startRecording();
        }
        return;
    }

    if (ev.action == KeyAction::Enter ||
        (!ev.ctrl && ev.action == KeyAction::Char && ev.ch == ' ')) {
        if (gModel.mode == VoiceMode::Recording) {
            stopRecording();
        } else if (gModel.mode == VoiceMode::Playing) {
            stopPlayback();
        } else {
            startPlayback();
        }
        return;
    }

    if (!ev.ctrl && ev.action == KeyAction::Char) {
        if (ev.ch == '+' || ev.ch == '=') {
            gModel.volume = static_cast<uint8_t>(std::min(255, static_cast<int>(gModel.volume) + 20));
            M5Cardputer.Speaker.setVolume(gModel.volume);
            gNeedExtDraw = true;
            gNeedIntDraw = true;
            return;
        }
        if (ev.ch == '-' || ev.ch == '_') {
            gModel.volume = static_cast<uint8_t>(std::max(0, static_cast<int>(gModel.volume) - 20));
            M5Cardputer.Speaker.setVolume(gModel.volume);
            gNeedExtDraw = true;
            gNeedIntDraw = true;
            return;
        }
        if (ev.ch == 'd' || ev.ch == 'D') {
            deleteSelectedMemo();
            return;
        }
    }

    if (ev.action == KeyAction::Back) {
        deleteSelectedMemo();
        return;
    }

    if (gModel.mode == VoiceMode::Idle && gModel.memoCount > 0) {
        const bool up = ev.action == KeyAction::Up ||
                        (!ev.ctrl && ev.action == KeyAction::Char && ev.ch == ';');
        const bool dn = ev.action == KeyAction::Down ||
                        (!ev.ctrl && ev.action == KeyAction::Char && ev.ch == '.');
        if (up) {
            gModel.selectedMemo = (gModel.selectedMemo == 0) ? (gModel.memoCount - 1)
                                                             : (gModel.selectedMemo - 1);
            if (gModel.selectedMemo < gModel.scrollOffset) {
                gModel.scrollOffset = gModel.selectedMemo;
            } else if (gModel.selectedMemo >= gModel.scrollOffset + kVisibleMemoRows) {
                gModel.scrollOffset = gModel.selectedMemo - kVisibleMemoRows + 1;
            }
            gNeedExtDraw = true;
            gNeedIntDraw = true;
        } else if (dn) {
            gModel.selectedMemo = (gModel.selectedMemo + 1) % gModel.memoCount;
            if (gModel.selectedMemo < gModel.scrollOffset) {
                gModel.scrollOffset = gModel.selectedMemo;
            } else if (gModel.selectedMemo >= gModel.scrollOffset + kVisibleMemoRows) {
                gModel.scrollOffset = gModel.selectedMemo - kVisibleMemoRows + 1;
            }
            gNeedExtDraw = true;
            gNeedIntDraw = true;
        }
    }
}

void serviceAudioPipeline(uint32_t nowMs) {
    if (gModel.mode == VoiceMode::Playing) {
        if (gPlayBytesRead < gPlayBytesTotal) {
            if (!gPlayBufBusy[gPlayActiveBuf].load(std::memory_order_acquire) &&
                M5Cardputer.Speaker.isPlaying(kPlayChannel) < 2) {
                const uint32_t remaining = gPlayBytesTotal - gPlayBytesRead;
                const size_t maxBytes = kPlayChunkSamples * sizeof(int16_t);
                const size_t toRead = static_cast<size_t>(std::min<uint32_t>(remaining, maxBytes));
                size_t got = 0;
                {
                    SpiBusLock lock(gStorage.spiMutex(), pdMS_TO_TICKS(1000));
                    if (lock.locked() && gPlayFile) {
                        got = gPlayFile.read(reinterpret_cast<uint8_t*>(gPlayBuf[gPlayActiveBuf]), toRead);
                    }
                }
                got &= ~static_cast<size_t>(1);
                if (got >= 2) {
                    const size_t samples = got / sizeof(int16_t);
                    gPlayBufBusy[gPlayActiveBuf].store(true, std::memory_order_release);
                    const bool queued = M5Cardputer.Speaker.playRaw(
                        gPlayBuf[gPlayActiveBuf], samples, gPlaySampleRate, false, 1, kPlayChannel);
                    if (!queued) {
                        gPlayBufBusy[gPlayActiveBuf].store(false, std::memory_order_release);
                    } else {
                        if (samples >= kMicFftSize) {
                            analyzeMicFrame(gPlayBuf[gPlayActiveBuf], kMicFftSize, gPlaySampleRate, gModel.mic);
                        }
                        gPlayBytesRead += static_cast<uint32_t>(got);
                        gModel.playPosSec = gPlayBytesRead / (gPlaySampleRate * 2u);
                        gPlayActiveBuf = 1 - gPlayActiveBuf;
                        gNeedExtDraw = true;
                        gNeedIntDraw = true;
                    }
                } else {
                    gPlayBytesRead = gPlayBytesTotal;
                }
            }
        } else if (M5Cardputer.Speaker.isPlaying(kPlayChannel) == 0) {
            stopPlayback();
            setStatus("PLAYBACK FINISHED");
        }
        return;
    }

    // Idle monitor or Recording mode: capture via M5Cardputer.Mic
    if (!gMicStarted) return;

    if (!gMicRecording) {
        const size_t cap = (gModel.mode == VoiceMode::Recording) ? kRecChunkSamples : kMicFftSize;
        if (M5Cardputer.Mic.record(gRecBuf[gRecActiveBuf], cap, kMicSampleRate)) {
            gMicRecording = true;
        }
    } else if (!M5Cardputer.Mic.isRecording()) {
        gMicRecording = false;
        const uint8_t doneBuf = gRecActiveBuf;
        gRecActiveBuf = 1 - gRecActiveBuf;

        // Immediately start next capture before SD write so audio has zero gaps!
        const size_t nextCap = (gModel.mode == VoiceMode::Recording) ? kRecChunkSamples : kMicFftSize;
        if (M5Cardputer.Mic.record(gRecBuf[gRecActiveBuf], nextCap, kMicSampleRate)) {
            gMicRecording = true;
        }

        analyzeMicFrame(gRecBuf[doneBuf], kMicFftSize, kMicSampleRate, gModel.mic);

        if (gModel.mode == VoiceMode::Recording) {
            SpiBusLock lock(gStorage.spiMutex(), pdMS_TO_TICKS(1000));
            if (lock.locked() && gRecFile) {
                const size_t bytes = kRecChunkSamples * sizeof(int16_t);
                gRecDataBytes += static_cast<uint32_t>(
                    gRecFile.write(reinterpret_cast<const uint8_t*>(gRecBuf[doneBuf]), bytes));
            }
            gModel.recordSec = (nowMs - gRecStartMs) / 1000u;
        }
        gNeedExtDraw = true;
        gNeedIntDraw = true;
    }
}

}  // namespace

void setup() {
    AppLifecycle::commitCooperativeRecovery();

    Serial.begin(115200);
    auto cfg = M5.config();
    cfg.internal_imu = false;
    cfg.internal_mic = true;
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
    gModel.sdMounted = gStorage.begin();
    gNetwork.begin(true);
    gRemoteCast.begin(gDisplay, gKeyboard);
    if (gNetwork.connected()) gRemoteCast.start();
    gModel.externalReady = gDisplay.isExternalReady();
    gDisplay.setActiveTarget(gModel.externalReady ? DisplayTarget::External
                                                : DisplayTarget::Internal);

    gRenderer.begin();
    gModel.mic.available = M5Cardputer.Mic.isEnabled();
    startMicMonitor();
    refreshMemoList();

    gLastDrawMs = millis();
    Serial.printf("[voice-memo] ready ext=%d sd=%d mic=%d memos=%u heap=%lu\n",
                  gModel.externalReady ? 1 : 0,
                  gModel.sdMounted ? 1 : 0,
                  gModel.mic.available ? 1 : 0,
                  static_cast<unsigned>(gModel.memoCount),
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

    if (M5Cardputer.BtnA.pressedFor(1500)) {
        returnToLauncherCleanly();
        return;
    }

    handleKeys();
    serviceAudioPipeline(now);

    if ((gNeedIntDraw || gNeedExtDraw) && (now - gLastDrawMs >= 33u)) {
        gLastDrawMs = now;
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
        if (gNeedExtDraw && gModel.externalReady) {
            gDisplay.renderExternal(externalRenderThunk, &gModel);
            gNeedExtDraw = false;
        } else {
            gNeedExtDraw = false;
        }
    }

    gRemoteCast.update();
    delay(2);
}
