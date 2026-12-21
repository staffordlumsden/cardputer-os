#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "VoiceMath.h"

using namespace cardputer_os::voice_memo_app;

int main() {
    // 1. WAV header build & parse round-trip
    uint8_t hdr[44];
    buildWavHeader(32000, 16000, hdr);
    uint32_t sr = 0;
    uint32_t dataBytes = 0;
    assert(parseWavHeader(hdr, sr, dataBytes));
    assert(sr == 16000);
    assert(dataBytes == 32000);

    // 2. FFT mic analysis detects 1 kHz sine tone
    int16_t sine[kMicFftSize];
    for (size_t i = 0; i < kMicFftSize; ++i) {
        const float phase = 2.0f * 3.14159265f * 1000.0f * static_cast<float>(i) / 16000.0f;
        sine[i] = static_cast<int16_t>(12000.0f * std::sin(phase));
    }
    MicState mic{};
    for (int f = 0; f < 3; ++f) {
        analyzeMicFrame(sine, kMicFftSize, 16000, mic);
    }
    assert(mic.dbFs > -25.0f && mic.dbFs < 0.0f);
    assert(mic.dominantHz > 900 && mic.dominantHz < 1100);

    // 3. Next memo filename skips existing entries
    MemoEntry memos[2];
    std::strcpy(memos[0].filename, "MEMO_001.wav");
    std::strcpy(memos[1].filename, "MEMO_002.wav");
    char nextName[32];
    nextMemoFilename(memos, 2, nextName, sizeof(nextName));
    assert(std::strcmp(nextName, "MEMO_003.wav") == 0);

    // 4. Duration formatting
    char dur[8];
    formatDuration(125, dur, sizeof(dur));
    assert(std::strcmp(dur, "02:05") == 0);

    std::printf("Voice Memo App C++ host tests passed!\n");
    return 0;
}
