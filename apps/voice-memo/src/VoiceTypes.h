#pragma once

#include <cstddef>
#include <cstdint>

namespace cardputer_os {
namespace voice_memo_app {

static constexpr size_t kMicFftSize = 256;
static constexpr uint32_t kMicSampleRate = 16000;
static constexpr size_t kEqBands = 16;
static constexpr size_t kMaxMemos = 32;

enum class VoiceMode : uint8_t {
    Idle = 0,
    Recording = 1,
    Playing = 2,
};

struct MicState {
    bool available = false;
    bool active = false;
    float dbFs = -60.0f;
    float peakDbFs = -60.0f;
    uint16_t dominantHz = 0;
    uint8_t bands[kEqBands]{};     // 0..100
    uint8_t peakHold[kEqBands]{};  // 0..100
};

struct MemoEntry {
    char filename[32]{};
    uint32_t sizeBytes = 0;
    uint32_t durationSec = 0;
};

struct VoiceModel {
    VoiceMode mode = VoiceMode::Idle;
    MicState mic{};
    MemoEntry memos[kMaxMemos]{};
    size_t memoCount = 0;
    size_t selectedMemo = 0;
    size_t scrollOffset = 0;

    uint32_t recordSec = 0;
    uint32_t playPosSec = 0;
    uint32_t playTotalSec = 0;
    uint8_t volume = 180;

    bool sdMounted = false;
    bool externalReady = false;
    char statusMsg[40] = "READY";
};

}  // namespace voice_memo_app
}  // namespace cardputer_os
