#pragma once

#include <cstddef>
#include <cstdint>

#include "VoiceTypes.h"

namespace cardputer_os {
namespace voice_memo_app {

void analyzeMicFrame(const int16_t* samples,
                     size_t sampleCount,
                     uint32_t sampleRateHz,
                     MicState& state);

void decayMicState(MicState& state);

void buildWavHeader(uint32_t dataBytes, uint32_t sampleRate, uint8_t out[44]);

bool parseWavHeader(const uint8_t in[44],
                    uint32_t& outSampleRate,
                    uint32_t& outDataBytes);

void formatDuration(uint32_t totalSec, char* out, size_t cap);

void nextMemoFilename(const MemoEntry* memos,
                      size_t count,
                      char* outName,
                      size_t cap);

}  // namespace voice_memo_app
}  // namespace cardputer_os
