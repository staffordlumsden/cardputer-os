/*
 * PHOSPHOR/83 MP3 Player for Cardputer ADV.
 *
 * Audio pipeline and M5Cardputer speaker adapter are adapted from
 * mp3-player-winamp-cardputer-adv by AndyAiCardputer, itself adapted from
 * M5Mp3 by VolosR. See LICENSE for the retained MIT notices.
 */

#include <Arduino.h>
#include <AudioFileSourceID3.h>
#include <AudioFileSourceSD.h>
#include <AudioGeneratorMP3.h>
#include <AudioOutput.h>
#include <M5Cardputer.h>
#include <Preferences.h>
#include <SD.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <new>

#include "AppLifecycle.h"
#include "ConfigStore.h"
#include "DisplayManager.h"
#include "DisplayProfile.h"
#include "FolderCatalog.h"
#include "KeyboardManager.h"
#include "NetworkManager.h"
#include "RemoteCastServer.h"
#include "StorageManager.h"

using namespace cardputer_os;

namespace {

namespace phosphor {
// PHOSPHOR/83 orange rendition for the external ILI9341. Less green keeps
// the panel's amber-orange phosphor from reading as yellow.
constexpr uint16_t Peak = 0xFC40;
constexpr uint16_t Main = 0xFB00;
constexpr uint16_t Mid = 0xC300;
constexpr uint16_t Dim = 0x7800;
constexpr uint16_t Grid = 0x3000;
constexpr uint16_t Off = 0x0800;
constexpr uint16_t Black = 0x0000;
}  // namespace phosphor

constexpr size_t kMaxTracks = 100;
constexpr size_t kTrackNameLength = 96;
constexpr size_t kMaxDirectories = 128;
constexpr size_t kVisibleRows = 8;
constexpr uint8_t kBrightnessSteps[] = {50, 100, 150, 200, 250};
constexpr uint8_t kMaxScanDepth = 8;
constexpr size_t kTitleVisibleChars = 21;
constexpr size_t kFolderVisibleChars = 21;
constexpr uint8_t kAudioChannel = 0;

struct Track {
    char path[kTrackNameLength] = {0};
    char label[kTrackNameLength] = {0};
};

struct DirectoryScan {
    char path[kTrackNameLength] = {0};
    uint8_t depth = 0;
};

// Adapted from AndyAiCardputer's M5Cardputer speaker output. The decoder and
// UI now run serially in loop(), so SD reads cannot overlap external TFT I/O.
class AudioOutputM5CardputerSpeaker : public AudioOutput {
public:
    explicit AudioOutputM5CardputerSpeaker(m5::Speaker_Class* speaker)
        : speaker_(speaker) {}

    bool begin() override { return speaker_ != nullptr; }

    bool ConsumeSample(int16_t sample[2]) override {
        if (bufferIndex_ >= kBufferSamples) {
            flush();
            // AudioGeneratorMP3 retains this sample and retries it on the next
            // application-loop pass. Returning false here is also what yields
            // control so KeyboardManager can poll between output buffers.
            return false;
        }
        const int32_t sum = static_cast<int32_t>(sample[0]) + sample[1];
        buffers_[bufferNumber_][bufferIndex_++] = static_cast<int16_t>(sum / 2);
        return true;
    }

    void flush() override {
        if (!speaker_ || bufferIndex_ == 0) return;
        uint16_t waitCount = 0;
        // Queue behind the current I2S block. Waiting for global idle inserted
        // gaps between buffers and made playback audibly slower.
        while (speaker_->isPlaying(kAudioChannel) >= 2 && waitCount++ < 1000)
            vTaskDelay(1);
        speaker_->playRaw(buffers_[bufferNumber_], bufferIndex_, hertz, false,
                          1, kAudioChannel, false);
        bufferNumber_ = (bufferNumber_ + 1) % 3;
        bufferIndex_ = 0;
    }

    bool stop() override {
        if (speaker_) {
            bufferIndex_ = 0;
            speaker_->stop(kAudioChannel);
            uint16_t waitCount = 0;
            while (speaker_->isPlaying(kAudioChannel) && waitCount++ < 1000)
                vTaskDelay(1);
        }
        return true;
    }

private:
    static constexpr size_t kBufferSamples = 2048;
    m5::Speaker_Class* speaker_;
    int16_t buffers_[3][kBufferSamples] = {};
    size_t bufferIndex_ = 0;
    size_t bufferNumber_ = 0;
};

StorageManager gStorage;
KeyboardManager gKeyboard;
NetworkManager gNetwork;
RemoteCastServer gRemoteCast;
ConfigStore gConfig;
DisplayManager gDisplay;
DisplayProfile gProfile;
Track gTracks[kMaxTracks];
DirectoryScan gDirectoryQueue[kMaxDirectories];
mp3_player::FolderCatalog gFolderCatalog;
size_t gTrackCount = 0;
bool gScanTruncated = false;
size_t gSelected = 0;
size_t gPlaying = SIZE_MAX;
size_t gFirstVisible = 0;
bool gFolderExplorerOpen = false;
size_t gFolderSelected = 0;
size_t gFirstFolderVisible = 0;
size_t gFolderNameScrollOffset = 0;
uint32_t gLastFolderScrollMs = 0;
bool gFolderNameScrollFinished = false;
char gCurrentFolder[mp3_player::kFolderPathLength] = "/";
uint8_t gVolume = 10;  // 0–20, in steps of five.
uint8_t gBrightnessIndex = 3;
bool gPaused = true;
bool gStopped = true;
bool gReverseOrder = false;
bool gInternalDirty = true;
bool gExternalDirty = true;
uint32_t gTrackStartedMs = 0;
uint32_t gPausedElapsedMs = 0;
uint32_t gLastRenderedElapsedSecond = UINT32_MAX;
uint32_t gLastRenderedMinute = UINT32_MAX;
size_t gTitleScrollOffset = 0;
uint32_t gLastTitleScrollMs = 0;
bool gTitleScrollFinished = false;
char gStatus[40] = "SCANNING SD CARD";
uint32_t gLastCastAttemptMs = 0;
uint32_t gLastCastClientCount = 0;
bool gCastStartFailed = false;
NetworkState gLastNetState = NetworkState::Disabled;

AudioFileSourceSD* gFile = nullptr;
AudioFileSourceID3* gId3 = nullptr;
AudioGeneratorMP3* gDecoder = nullptr;
AudioOutputM5CardputerSpeaker* gOutput = nullptr;

void loadSortOrderPref() {
    Preferences prefs;
    if (!prefs.begin("adv_mp3", true)) return;
    gReverseOrder = prefs.getBool("rev_ord", false);
    prefs.end();
}

void saveSortOrderPref() {
    Preferences prefs;
    if (!prefs.begin("adv_mp3", false)) return;
    prefs.putBool("rev_ord", gReverseOrder);
    prefs.end();
}

void setStatus(const char* text) {
    std::strncpy(gStatus, text ? text : "", sizeof(gStatus) - 1);
    gStatus[sizeof(gStatus) - 1] = '\0';
    gInternalDirty = true;
    gExternalDirty = true;
}

bool isMp3(const char* name) {
    if (!name) return false;
    const size_t length = std::strlen(name);
    if (length < 4) return false;
    const char* ext = name + length - 4;
    return std::tolower(static_cast<unsigned char>(ext[0])) == '.' &&
           std::tolower(static_cast<unsigned char>(ext[1])) == 'm' &&
           std::tolower(static_cast<unsigned char>(ext[2])) == 'p' &&
           std::tolower(static_cast<unsigned char>(ext[3])) == '3';
}

// Bounded breadth-first scan limits open handles and stack use. Track labels
// retain relative paths so equal filenames in different folders stay distinct.
void scanTracks() {
    gTrackCount = 0;
    gScanTruncated = false;
    mp3_player::clearFolderCatalog(gFolderCatalog);
    gCurrentFolder[0] = '/';
    gCurrentFolder[1] = '\0';
    gFolderExplorerOpen = false;
    SpiBusLock lock(gStorage.spiMutex());
    if (!lock.locked()) {
        setStatus("SD BUS BUSY");
        return;
    }
    File root = SD.open("/");
    if (!root || !root.isDirectory()) {
        if (root) root.close();
        setStatus("SD ROOT UNAVAILABLE");
        return;
    }
    root.close();

    size_t queueRead = 0;
    size_t queueWrite = 1;
    std::strcpy(gDirectoryQueue[0].path, "/");
    gDirectoryQueue[0].depth = 0;

    while (queueRead < queueWrite && gTrackCount < kMaxTracks) {
        const DirectoryScan current = gDirectoryQueue[queueRead++];
        File directory = SD.open(current.path);
        if (!directory || !directory.isDirectory()) {
            if (directory) directory.close();
            continue;
        }

        File entry = directory.openNextFile();
        while (entry) {
            const bool isDirectory = entry.isDirectory();
            const char* rawName = entry.name();
            const char* namePart = rawName ? std::strrchr(rawName, '/') : nullptr;
            namePart = namePart ? namePart + 1 : rawName;
            char baseName[kTrackNameLength] = {0};
            const size_t baseLength = namePart ? std::strlen(namePart) : 0;
            const bool nameTooLong = baseLength >= sizeof(baseName);
            if (namePart && !nameTooLong) {
                std::memcpy(baseName, namePart, baseLength + 1);
            }
            char entryPath[kTrackNameLength] = {0};
            entry.close();
            const int pathLength = nameTooLong ? -1 : std::snprintf(
                entryPath, sizeof(entryPath), "%s/%s",
                std::strcmp(current.path, "/") == 0 ? "" : current.path,
                baseName);

            if (pathLength > 0 && static_cast<size_t>(pathLength) < sizeof(entryPath) &&
                baseName[0] != '\0' && std::strcmp(baseName, ".") != 0 &&
                std::strcmp(baseName, "..") != 0) {
                if (isDirectory) {
                    if (current.depth < kMaxScanDepth) {
                        if (queueWrite < kMaxDirectories) {
                            DirectoryScan& next = gDirectoryQueue[queueWrite++];
                            std::strncpy(next.path, entryPath, sizeof(next.path) - 1);
                            next.path[sizeof(next.path) - 1] = '\0';
                            next.depth = static_cast<uint8_t>(current.depth + 1);
                        } else {
                            gScanTruncated = true;
                        }
                    } else {
                        gScanTruncated = true;
                    }
                } else if (isMp3(baseName)) {
                    if (gTrackCount < kMaxTracks) {
                        Track& track = gTracks[gTrackCount++];
                        std::strncpy(track.path, entryPath, sizeof(track.path) - 1);
                        track.path[sizeof(track.path) - 1] = '\0';
                        const char* relativePath = entryPath[0] == '/' ? entryPath + 1 : entryPath;
                        std::strncpy(track.label, relativePath, sizeof(track.label) - 1);
                        track.label[sizeof(track.label) - 1] = '\0';
                    } else {
                        gScanTruncated = true;
                        break;
                    }
                }
            } else if (pathLength < 0 || static_cast<size_t>(pathLength) >= sizeof(entryPath)) {
                gScanTruncated = true;
            }
            entry = directory.openNextFile();
        }
        directory.close();
    }

    if (queueRead < queueWrite) gScanTruncated = true;

    // Sort tracks deterministically A-Z by path (case-insensitive) so both
    // forward (A-Z) and reverse (Z-A) playback order are predictable.
    std::sort(gTracks, gTracks + gTrackCount, [](const Track& a, const Track& b) {
        return mp3_player::comparePathCaseInsensitive(a.path, b.path) < 0;
    });

    const char* trackPaths[kMaxTracks] = {};
    for (size_t i = 0; i < gTrackCount; ++i) trackPaths[i] = gTracks[i].path;
    mp3_player::buildFolderCatalog(gFolderCatalog, trackPaths, gTrackCount);
    if (gFolderCatalog.truncated) gScanTruncated = true;
    if (gScanTruncated) setStatus("SCAN LIMIT");
    else if (gTrackCount == 0) setStatus("NO MP3 FILES");
    else setStatus("TRACKS READY");
}

void stopTrack() {
    if (gDecoder) {
        if (gDecoder->isRunning()) gDecoder->stop();
        delete gDecoder;
        gDecoder = nullptr;
    }
    delete gId3;
    gId3 = nullptr;
    delete gFile;
    gFile = nullptr;
    gPlaying = SIZE_MAX;
}

bool startTrack(size_t index) {
    if (index >= gTrackCount) return false;
    stopTrack();
    gSelected = index;
    gPaused = false;
    gStopped = false;
    gPausedElapsedMs = 0;
    gTrackStartedMs = millis();
    gTitleScrollOffset = 0;
    gLastTitleScrollMs = gTrackStartedMs;
    gTitleScrollFinished = false;
    gFile = new (std::nothrow) AudioFileSourceSD(gTracks[gSelected].path);
    if (!gFile || !gFile->isOpen()) {
        stopTrack();
        gPaused = true;
        gStopped = true;
        setStatus("CANNOT OPEN TRACK");
        return false;
    }
    gId3 = new (std::nothrow) AudioFileSourceID3(gFile);
    gDecoder = new (std::nothrow) AudioGeneratorMP3();
    if (!gId3 || !gDecoder || !gDecoder->begin(gId3, gOutput)) {
        stopTrack();
        gPaused = true;
        gStopped = true;
        setStatus("MP3 DECODER ERROR");
        return false;
    }
    gPlaying = index;
    setStatus(gScanTruncated ? "SCAN LIMIT" : "PLAYING");
    return true;
}

uint32_t elapsedMs() {
    if (gStopped) return 0;
    return gPaused ? gPausedElapsedMs : millis() - gTrackStartedMs;
}

bool trackInCurrentFolder(size_t index) {
    return index < gTrackCount && mp3_player::trackBelongsToFolder(
        gTracks[index].path, gCurrentFolder);
}

size_t visibleTrackCount() {
    size_t count = 0;
    for (size_t i = 0; i < gTrackCount; ++i) {
        if (trackInCurrentFolder(i)) ++count;
    }
    return count;
}

bool visibleTrackAt(size_t ordinal, size_t& trackIndex) {
    size_t visibleOrdinal = 0;
    for (size_t step = 0; step < gTrackCount; ++step) {
        const size_t i = gReverseOrder ? (gTrackCount - 1 - step) : step;
        if (!trackInCurrentFolder(i)) continue;
        if (visibleOrdinal++ == ordinal) {
            trackIndex = i;
            return true;
        }
    }
    return false;
}

size_t visibleOrdinalForTrack(size_t trackIndex) {
    if (trackIndex >= gTrackCount) return SIZE_MAX;
    size_t ordinal = 0;
    for (size_t step = 0; step < gTrackCount; ++step) {
        const size_t i = gReverseOrder ? (gTrackCount - 1 - step) : step;
        if (!trackInCurrentFolder(i)) continue;
        if (i == trackIndex) return ordinal;
        ++ordinal;
    }
    return SIZE_MAX;
}

size_t currentFolderIndex() {
    return mp3_player::findFolder(gFolderCatalog, gCurrentFolder);
}

bool stepVisibleTrack(size_t baseIndex, int delta, size_t& result) {
    const size_t count = visibleTrackCount();
    if (!count) return false;
    size_t ordinal = visibleOrdinalForTrack(baseIndex);
    if (ordinal == SIZE_MAX) ordinal = visibleOrdinalForTrack(gSelected);
    if (ordinal == SIZE_MAX) ordinal = 0;
    const int countInt = static_cast<int>(count);
    int next = static_cast<int>(ordinal) + delta;
    next %= countInt;
    if (next < 0) next += countInt;
    return visibleTrackAt(static_cast<size_t>(next), result);
}

void changeFolderSelection(int delta) {
    if (!gFolderCatalog.count) return;
    const int count = static_cast<int>(gFolderCatalog.count);
    int next = static_cast<int>(gFolderSelected) + delta;
    if (next < 0) next = count - 1;
    if (next >= count) next = 0;
    gFolderSelected = static_cast<size_t>(next);
    gFolderNameScrollOffset = 0;
    gLastFolderScrollMs = millis();
    gFolderNameScrollFinished = false;
    if (gFolderSelected < gFirstFolderVisible) {
        gFirstFolderVisible = gFolderSelected;
    } else if (gFolderSelected >= gFirstFolderVisible + kVisibleRows) {
        gFirstFolderVisible = gFolderSelected - kVisibleRows + 1;
    }
}

void toggleFolderExplorer() {
    if (!gTrackCount) {
        setStatus("NO MP3 FILES");
        return;
    }
    gFolderExplorerOpen = !gFolderExplorerOpen;
    if (gFolderExplorerOpen) {
        const size_t current = currentFolderIndex();
        gFolderSelected = current < gFolderCatalog.count ? current : 0;
        gFolderNameScrollOffset = 0;
        gLastFolderScrollMs = millis();
        gFolderNameScrollFinished = false;
        gFirstFolderVisible = gFolderSelected >= kVisibleRows
            ? gFolderSelected - kVisibleRows + 1 : 0;
        setStatus("SELECT A MUSIC FOLDER");
    } else {
        setStatus("TRACK LIST");
    }
    gExternalDirty = true;
}

const char* selectedFolderLabel() {
    if (gFolderSelected >= gFolderCatalog.count) return "";
    const char* path = gFolderCatalog.entries[gFolderSelected].path;
    return std::strcmp(path, "/") == 0 ? "SD ROOT" : path + 1;
}

void drawFolderSelectionName(LovyanGFX& d, void*) {
    d.fillRect(173, 55, 130, 16, phosphor::Off);
    d.setTextSize(1);
    d.setTextColor(phosphor::Peak, phosphor::Off);
    d.setCursor(175, 59);
    const char* label = selectedFolderLabel();
    const size_t length = std::strlen(label);
    const size_t offset = std::min(gFolderNameScrollOffset, length);
    char visible[kFolderVisibleChars + 1] = {0};
    std::strncpy(visible, label + offset, kFolderVisibleChars);
    d.print(visible);
}

void updateFolderSelectionName() {
    if (!gFolderExplorerOpen || gFolderNameScrollFinished) return;
    const size_t length = std::strlen(selectedFolderLabel());
    if (length <= kFolderVisibleChars) return;
    const uint32_t now = millis();
    if (now - gLastFolderScrollMs < 120) return;
    gLastFolderScrollMs = now;
    const size_t finalOffset = length - kFolderVisibleChars;
    if (gFolderNameScrollOffset < finalOffset) ++gFolderNameScrollOffset;
    if (gFolderNameScrollOffset >= finalOffset) gFolderNameScrollFinished = true;
    gDisplay.renderExternal(drawFolderSelectionName, nullptr);
}

void selectFolder() {
    if (gFolderSelected >= gFolderCatalog.count) return;
    std::strncpy(gCurrentFolder, gFolderCatalog.entries[gFolderSelected].path,
                 sizeof(gCurrentFolder) - 1);
    gCurrentFolder[sizeof(gCurrentFolder) - 1] = '\0';
    gFolderExplorerOpen = false;
    gFirstVisible = 0;
    size_t firstTrack = 0;
    if (visibleTrackAt(0, firstTrack)) gSelected = firstTrack;
    setStatus(gScanTruncated ? "SCAN LIMIT" : "FOLDER SELECTED");
}

void drawExternalTimeFull(LovyanGFX& d) {
    const uint32_t elapsedSeconds = elapsedMs() / 1000;
    const uint32_t minutes = elapsedSeconds / 60;
    const uint32_t seconds = elapsedSeconds % 60;
    d.fillRect(178, 116, 94, 25, phosphor::Off);
    d.setTextSize(2);
    d.setTextColor(phosphor::Peak, phosphor::Off);
    d.setCursor(182, 120);
    d.printf("%02lu:%02lu", static_cast<unsigned long>(minutes),
             static_cast<unsigned long>(seconds));
    gLastRenderedMinute = minutes;
    gLastRenderedElapsedSecond = elapsedSeconds;
}

void drawExternalTimeTick(LovyanGFX& d, void*) {
    drawExternalTimeFull(d);
}

void drawExternalTrackTitle(LovyanGFX& d, void*) {
    d.fillRect(173, 53, 130, 15, phosphor::Off);
    d.setTextSize(1);
    d.setTextColor(phosphor::Peak, phosphor::Off);
    d.setCursor(175, 55);
    if (gPlaying >= gTrackCount) {
        d.print("--");
        return;
    }
    const char* title = gTracks[gPlaying].label;
    const size_t length = std::strlen(title);
    const size_t offset = std::min(gTitleScrollOffset, length);
    char visible[kTitleVisibleChars + 1] = {0};
    std::strncpy(visible, title + offset, kTitleVisibleChars);
    d.print(visible);
}

void updateExternalTrackTitle() {
    if (gFolderExplorerOpen || gPlaying >= gTrackCount || gTitleScrollFinished)
        return;
    const size_t length = std::strlen(gTracks[gPlaying].label);
    if (length <= kTitleVisibleChars) return;
    const uint32_t now = millis();
    if (now - gLastTitleScrollMs < 120) return;
    gLastTitleScrollMs = now;
    const size_t finalOffset = length - kTitleVisibleChars;
    if (gTitleScrollOffset < finalOffset) ++gTitleScrollOffset;
    if (gTitleScrollOffset >= finalOffset) gTitleScrollFinished = true;
    gDisplay.renderExternal(drawExternalTrackTitle, nullptr);
}

void drawExternalFull(LovyanGFX& d) {
    d.fillScreen(phosphor::Off);
    d.drawRect(4, 4, 312, 20, phosphor::Mid);
    d.fillRect(5, 5, 310, 18, phosphor::Main);
    d.setTextSize(1);
    d.setTextColor(phosphor::Black, phosphor::Main);
    d.setCursor(11, 11);
    d.print("PHOSPHOR/83  MP3 PLAYER");
    d.setCursor(256, 11);
    d.print(gReverseOrder ? "SD Z-A" : "SD A-Z");

    d.drawRect(8, 27, 304, 186, phosphor::Mid);
    d.drawRect(10, 29, 151, 182, phosphor::Dim);
    d.drawRect(164, 29, 146, 182, phosphor::Dim);

    d.setTextColor(phosphor::Main, phosphor::Off);
    d.setCursor(17, 35);
    d.print(gFolderExplorerOpen ? "MUSIC FOLDERS" : "TRACK LIBRARY");
    d.setTextColor(phosphor::Mid, phosphor::Off);
    d.setCursor(127, 35);
    d.printf("%03u", static_cast<unsigned>(
        gFolderExplorerOpen ? gFolderCatalog.count : visibleTrackCount()));
    d.drawFastHLine(16, 47, 139, phosphor::Grid);

    if (gFolderExplorerOpen) {
        if (!gFolderCatalog.count) {
            d.setTextColor(phosphor::Mid, phosphor::Off);
            d.setCursor(18, 61);
            d.print("NO MUSIC FOLDERS");
        }
        if (gFolderSelected < gFirstFolderVisible)
            gFirstFolderVisible = gFolderSelected;
        if (gFolderSelected >= gFirstFolderVisible + kVisibleRows)
            gFirstFolderVisible = gFolderSelected - kVisibleRows + 1;
        for (size_t row = 0; row < kVisibleRows; ++row) {
            const size_t index = gFirstFolderVisible + row;
            if (index >= gFolderCatalog.count) break;
            const int y = 54 + static_cast<int>(row) * 18;
            const bool selected = index == gFolderSelected;
            if (selected) d.fillRect(15, y - 2, 141, 15, phosphor::Main);
            d.setTextColor(selected ? phosphor::Black : phosphor::Mid,
                           selected ? phosphor::Main : phosphor::Off);
            d.setCursor(18, y);
            const char* path = gFolderCatalog.entries[index].path;
            const char* name = std::strcmp(path, "/") == 0 ? "SD ROOT" : path + 1;
            char label[23] = {0};
            std::strncpy(label, name, sizeof(label) - 1);
            d.print(selected ? "> " : "  ");
            d.print(label);
        }
    } else if (!visibleTrackCount()) {
        d.setTextColor(phosphor::Mid, phosphor::Off);
        d.setCursor(18, 61);
        d.print("NO MP3 FILES");
        d.setCursor(18, 76);
        d.print("COPY TO SD CARD");
    } else {
        size_t selectedOrdinal = visibleOrdinalForTrack(gSelected);
        if (selectedOrdinal == SIZE_MAX) {
            visibleTrackAt(0, gSelected);
            selectedOrdinal = 0;
        }
        if (selectedOrdinal < gFirstVisible) gFirstVisible = selectedOrdinal;
        if (selectedOrdinal >= gFirstVisible + kVisibleRows)
            gFirstVisible = selectedOrdinal - kVisibleRows + 1;
        for (size_t row = 0; row < kVisibleRows; ++row) {
            size_t index = 0;
            if (!visibleTrackAt(gFirstVisible + row, index)) break;
            const int y = 54 + static_cast<int>(row) * 18;
            const bool selected = index == gSelected;
            if (selected) d.fillRect(15, y - 2, 141, 15, phosphor::Main);
            d.setTextColor(selected ? phosphor::Black : phosphor::Mid,
                           selected ? phosphor::Main : phosphor::Off);
            d.setCursor(18, y);
            char label[23] = {0};
            std::strncpy(label, gTracks[index].label, sizeof(label) - 1);
            d.print(selected ? "> " : "  ");
            d.print(label);
        }
    }

    if (gFolderExplorerOpen) {
        d.setTextColor(phosphor::Main, phosphor::Off);
        d.setTextSize(1);
        d.setCursor(174, 35);
        d.print("SELECT FOLDER");
        d.drawFastHLine(172, 47, 130, phosphor::Grid);
        if (gFolderSelected < gFolderCatalog.count) {
            drawFolderSelectionName(d, nullptr);
            d.setTextColor(phosphor::Mid, phosphor::Off);
            d.setCursor(175, 83);
            d.printf("TRACKS %03u", static_cast<unsigned>(
                gFolderCatalog.entries[gFolderSelected].trackCount));
        }
        d.setTextColor(phosphor::Mid, phosphor::Off);
        d.setCursor(175, 112);
        d.print("UP/DN CHOOSE");
        d.setCursor(175, 126);
        d.print("ENTER TO OPEN");
    } else {
        d.setTextColor(phosphor::Main, phosphor::Off);
        d.setTextSize(1);
        d.setCursor(174, 35);
        d.print("NOW PLAYING");
        d.drawFastHLine(172, 47, 130, phosphor::Grid);
        drawExternalTrackTitle(d, nullptr);

        d.setTextSize(1);
        d.setTextColor(phosphor::Mid, phosphor::Off);
        d.setCursor(175, 74);
        d.print(gStopped ? "[STOPPED]" : (gPaused ? "[PAUSED]" : "[PLAYING]"));
        d.setCursor(175, 87);
        d.print(gReverseOrder ? "ORDER: Z-A (REV)" : "ORDER: A-Z");
        d.setCursor(175, 101);
        d.print("ELAPSED");
        d.drawRect(173, 113, 128, 31, phosphor::Mid);
        drawExternalTimeFull(d);

        d.setTextColor(phosphor::Mid, phosphor::Off);
        d.setTextSize(1);
        d.setCursor(175, 155);
        d.printf("VOLUME %02u", static_cast<unsigned>(gVolume));
        d.drawRect(174, 169, 124, 9, phosphor::Mid);
        const int filled = static_cast<int>(gVolume) * 120 / 20;
        if (filled > 0) d.fillRect(176, 171, filled, 5, phosphor::Main);
        d.setCursor(175, 190);
        char status[21] = {0};
        std::strncpy(status, gStatus, sizeof(status) - 1);
        d.print(status);
    }

    d.drawFastHLine(9, 217, 302, phosphor::Dim);
    d.setTextSize(1);
    d.setTextColor(phosphor::Main, phosphor::Off);
    d.setCursor(13, 221);
    d.print(gFolderExplorerOpen ? "ARROWS CHOOSE  ENTER OPEN  F TRACKS" :
                                  "ARROWS SELECT  ENTER PLAY  P PAUSE  S STOP");
    d.setTextColor(phosphor::Mid, phosphor::Off);
    d.setCursor(13, 231);
    d.print(gFolderExplorerOpen ? "DEL EXIT" : "N NEXT  B BACK  V VOL  F DIR  O ORD  DEL");
}

void renderExternalFull(LovyanGFX& d, void*) { drawExternalFull(d); }

void drawPlayPauseIcon(LovyanGFX& d, int x, int y) {
    d.fillTriangle(x, y, x, y + 13, x + 10, y + 6, phosphor::Main);
    d.fillRect(x + 12, y, 3, 13, phosphor::Main);
    d.fillRect(x + 18, y, 3, 13, phosphor::Main);
}

void drawStopIcon(LovyanGFX& d, int x, int y) {
    d.fillRect(x + 1, y + 1, 11, 11, phosphor::Main);
}

void drawNextIcon(LovyanGFX& d, int x, int y) {
    d.fillTriangle(x, y, x, y + 13, x + 12, y + 6, phosphor::Main);
    d.fillRect(x + 16, y, 2, 13, phosphor::Main);
}

void drawBackIcon(LovyanGFX& d, int x, int y) {
    d.fillRect(x, y, 2, 13, phosphor::Main);
    d.fillTriangle(x + 18, y, x + 18, y + 13, x + 6, y + 6, phosphor::Main);
}

void drawInternal() {
    LovyanGFX& d = gDisplay.internal();
    d.startWrite();
    d.fillScreen(phosphor::Off);
    d.drawRect(3, 1, 234, 20, phosphor::Mid);
    d.fillRect(4, 2, 232, 18, phosphor::Main);
    d.setTextSize(2.5f);
    d.setTextColor(phosphor::Black, phosphor::Main);
    d.setCursor(8, 2);
    d.print("MP3");
    d.setCursor(58, 2);
    d.print("F=DIR");
    d.setCursor(145, 2);
    d.print(gDisplay.isExternalReady() ? "EXT" : "NO EXT");

    d.drawRect(3, 21, 234, 90, phosphor::Mid);
    d.drawFastHLine(4, 43, 232, phosphor::Grid);
    d.drawFastHLine(4, 65, 232, phosphor::Grid);
    d.drawFastHLine(4, 87, 232, phosphor::Grid);
    d.setTextColor(phosphor::Main, phosphor::Off);
    d.setTextSize(2.5f);
    drawPlayPauseIcon(d, 7, 25);
    d.setCursor(34, 23);
    d.print("[P]");
    d.setCursor(80, 23);
    d.print("PLAY/PAUSE");

    d.setTextColor(phosphor::Main, phosphor::Off);
    drawStopIcon(d, 11, 47);
    d.setCursor(34, 45);
    d.print("[S]");
    d.setCursor(80, 45);
    d.print("STOP");

    drawNextIcon(d, 8, 69);
    d.setCursor(34, 67);
    d.print("[N]");
    d.setCursor(80, 67);
    d.print("NEXT");

    drawBackIcon(d, 8, 91);
    d.setCursor(34, 89);
    d.print("[B]");
    d.setCursor(80, 89);
    d.print("BACK");

    d.setTextSize(2.5f);
    d.setTextColor(phosphor::Mid, phosphor::Off);
    d.setCursor(8, 114);
    d.print(gReverseOrder ? "DEL  O:Z-A" : "DEL  O:A-Z");
    {
        char castBuf[22] = "CAST:OFF";
        uint16_t castCol = phosphor::Mid;
        if (gRemoteCast.running()) {
            std::snprintf(castBuf, sizeof(castBuf), "http://%s",
                          gNetwork.ipAddress().c_str());
            castCol = (gRemoteCast.clientCount() > 0) ? 0xFE6C : 0xFD80;
        } else if (gNetwork.state() == NetworkState::Connecting) {
            std::strcpy(castBuf, "WIFI...");
        } else if (gCastStartFailed) {
            std::strcpy(castBuf, "CAST:ERR");
            castCol = 0xFE6C;
        } else if (!gNetwork.hasSavedCredentials()) {
            std::strcpy(castBuf, "NO WIFI");
        }
        d.setFont(&fonts::Font0);
        d.setTextWrap(false);
        d.setTextSize(1);
        d.setTextColor(castCol, phosphor::Off);
        d.fillRect(114, 3, 122, 9, phosphor::Off);
        d.setCursor(114, 3);
        d.printf("%-20.20s", castBuf);
    }
    d.endWrite();
    gInternalDirty = false;
}

void redrawDisplays() {
    if (gInternalDirty) drawInternal();
    if (gExternalDirty && gDisplay.renderExternal(renderExternalFull, nullptr)) {
        gExternalDirty = false;
    }
}

void toggleSortOrder() {
    gReverseOrder = !gReverseOrder;
    saveSortOrderPref();
    const size_t ord = visibleOrdinalForTrack(gSelected);
    if (ord != SIZE_MAX) {
        gFirstVisible = (ord >= kVisibleRows) ? (ord - kVisibleRows + 1) : 0;
    } else {
        gFirstVisible = 0;
        size_t firstTrack = 0;
        if (visibleTrackAt(0, firstTrack)) gSelected = firstTrack;
    }
    setStatus(gReverseOrder ? "ORDER: REVERSE Z-A" : "ORDER: FORWARD A-Z");
}

void changeSelection(int delta) {
    if (!visibleTrackCount()) return;
    size_t next = 0;
    if (stepVisibleTrack(gSelected, delta, next)) gSelected = next;
    setStatus("TRACK SELECTED");
}

void stopPlayback() {
    stopTrack();
    gPlaying = gTrackCount ? gSelected : SIZE_MAX;
    gPaused = true;
    gStopped = true;
    gPausedElapsedMs = 0;
    setStatus("STOPPED");
}

void togglePause() {
    if (!gTrackCount) {
        setStatus("NO MP3 FILES");
        return;
    }
    if (gStopped || !gDecoder || !gDecoder->isRunning() || gPlaying != gSelected) {
        startTrack(gSelected);
        return;
    }
    if (gPaused) {
        gTrackStartedMs = millis() - gPausedElapsedMs;
        gPaused = false;
        gStopped = false;
        setStatus("PLAYING");
    } else {
        gPausedElapsedMs = millis() - gTrackStartedMs;
        gPaused = true;
        setStatus("PAUSED");
    }
}

void handleKey(const KeyEvent& event) {
    if (event.action == KeyAction::Esc && gFolderExplorerOpen) {
        toggleFolderExplorer();
        return;
    }
    if (event.action == KeyAction::Esc || event.action == KeyAction::Back) {
        gRemoteCast.stop();
        stopTrack();
        AppLifecycle::returnToLauncher();
        return;
    }
    if (event.action == KeyAction::Up) {
        if (gFolderExplorerOpen) changeFolderSelection(-1);
        else changeSelection(-1);
    } else if (event.action == KeyAction::Down) {
        if (gFolderExplorerOpen) changeFolderSelection(1);
        else changeSelection(1);
    } else if (event.action == KeyAction::Enter) {
        if (gFolderExplorerOpen) selectFolder();
        else togglePause();
    } else if (event.action == KeyAction::Char) {
        const char ch = static_cast<char>(std::tolower(static_cast<unsigned char>(event.ch)));
        if (ch == ';') {
            if (gFolderExplorerOpen) changeFolderSelection(-1);
            else changeSelection(-1);
        } else if (ch == '.') {
            if (gFolderExplorerOpen) changeFolderSelection(1);
            else changeSelection(1);
        } else if (ch == 'f') {
            toggleFolderExplorer();
        } else if (ch == 'o') {
            toggleSortOrder();
        } else if (ch == 'p') {
            togglePause();
        } else if (ch == 's') {
            stopPlayback();
        } else if (ch == 'n' && gTrackCount) {
            const size_t base = gPlaying < gTrackCount ? gPlaying : gSelected;
            size_t next = 0;
            if (stepVisibleTrack(base, 1, next)) startTrack(next);
        } else if (ch == 'b' && gTrackCount) {
            const size_t base = gPlaying < gTrackCount ? gPlaying : gSelected;
            size_t previous = 0;
            if (stepVisibleTrack(base, -1, previous)) startTrack(previous);
        } else if (ch == 'v') {
            gVolume = (gVolume >= 20) ? 0 : static_cast<uint8_t>(gVolume + 5);
            const uint8_t speakerVolume = static_cast<uint8_t>(gVolume * 255 / 20);
            M5Cardputer.Speaker.setVolume(speakerVolume);
            if (gOutput) gOutput->SetGain(static_cast<float>(gVolume) / 20.0f);
            setStatus("VOLUME CHANGED");
        } else if (ch == 'r' && gTrackCount) {
            startTrack(gSelected);
        } else if (ch == 'l') {
            gBrightnessIndex = static_cast<uint8_t>(
                (gBrightnessIndex + 1) % (sizeof(kBrightnessSteps) / sizeof(kBrightnessSteps[0])));
            M5Cardputer.Display.setBrightness(kBrightnessSteps[gBrightnessIndex]);
            setStatus("BRIGHTNESS CHANGED");
        }
    }
    gInternalDirty = true;
    gExternalDirty = true;
}

}  // namespace

void setup() {
    AppLifecycle::commitCooperativeRecovery();
    Serial.begin(115200);
    auto config = M5.config();
    M5Cardputer.begin(config, true);
    gKeyboard.begin();

    // AudioFileSourceSD reads from Arduino's mounted SD object. External
    // display drawing and decoder reads share the SDK's SPI bus mutex.
    gConfig.loadFromNvs(gProfile);
    gProfile.external.enabled = true;
    gProfile.external.width = 320;
    gProfile.external.height = 240;
    gProfile.external.frequency = 40000000;
    gProfile.external.pins.miso = -1;
    gProfile.external.pins.dc = 6;
    gProfile.external.pins.rst = 3;
    gProfile.mode = DisplayMode::Independent;
    gProfile.internalRole = InternalDisplayRole::Status;
    gStorage.beginBus();
    gDisplay.begin(gProfile, gStorage.spiMutex());
    gDisplay.enableMirror(true);
    if (gDisplay.isExternalReady()) gDisplay.setActiveTarget(DisplayTarget::External);
    gNetwork.begin(true);
    gRemoteCast.begin(gDisplay, gKeyboard);
    if (gNetwork.connected()) gCastStartFailed = !gRemoteCast.start();
    M5Cardputer.Display.setBrightness(kBrightnessSteps[gBrightnessIndex]);
    if (!gStorage.begin()) {
        setStatus("SD MOUNT FAILED");
        redrawDisplays();
        return;
    }
    loadSortOrderPref();
    scanTracks();

    auto speakerConfig = M5Cardputer.Speaker.config();
    speakerConfig.task_priority = 4;
    speakerConfig.dma_buf_len = 512;
    speakerConfig.dma_buf_count = 12;
    M5Cardputer.Speaker.config(speakerConfig);
    M5Cardputer.Speaker.begin();
    M5Cardputer.Speaker.setVolume(static_cast<uint8_t>(gVolume * 255 / 20));
    gOutput = new (std::nothrow) AudioOutputM5CardputerSpeaker(&M5Cardputer.Speaker);
    if (gOutput) gOutput->SetGain(static_cast<float>(gVolume) / 20.0f);
    size_t firstTrack = 0;
    if (gTrackCount && gOutput && visibleTrackAt(0, firstTrack)) startTrack(firstTrack);
    else if (!gTrackCount && gScanTruncated) setStatus("SCAN LIMIT");
    else if (!gTrackCount) setStatus("NO MP3 FILES");
    redrawDisplays();
}

void loop() {
    M5Cardputer.update();
    gNetwork.update();
    const uint32_t nowMs = millis();
    if (gNetwork.connected() && !gRemoteCast.running()) {
        if (nowMs - gLastCastAttemptMs >= 3000 || gLastCastAttemptMs == 0) {
            gLastCastAttemptMs = nowMs;
            gCastStartFailed = !gRemoteCast.start();
            gInternalDirty = true;
        }
    } else if (!gNetwork.connected() && gRemoteCast.running()) {
        gRemoteCast.stop();
        gCastStartFailed = false;
        gInternalDirty = true;
    }
    if (gNetwork.state() != gLastNetState) {
        gLastNetState = gNetwork.state();
        gInternalDirty = true;
    }
    if (gRemoteCast.clientCount() != gLastCastClientCount) {
        gLastCastClientCount = gRemoteCast.clientCount();
        gInternalDirty = true;
    }
    if (!gPaused && gDecoder && gDecoder->isRunning()) {
        bool trackEnded = false;
        {
            SpiBusLock lock(gStorage.spiMutex());
            if (lock.locked()) trackEnded = !gDecoder->loop();
        }
        if (trackEnded) {
            size_t next = 0;
            if (stepVisibleTrack(gPlaying, 1, next)) startTrack(next);
            else {
                gPaused = true;
                gStopped = true;
            }
        }
    }

    KeyEvent event;
    if (gKeyboard.poll(event)) handleKey(event);
    redrawDisplays();
    updateExternalTrackTitle();
    updateFolderSelectionName();
    const uint32_t elapsedSecond = elapsedMs() / 1000;
    if (!gFolderExplorerOpen && elapsedSecond != gLastRenderedElapsedSecond &&
        !gExternalDirty) {
        gDisplay.renderExternal(drawExternalTimeTick, nullptr);
    }
    gRemoteCast.update();
    delay(2);
}
