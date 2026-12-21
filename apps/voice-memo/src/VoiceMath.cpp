#include "VoiceMath.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace cardputer_os {
namespace voice_memo_app {

namespace {

constexpr float kPi = 3.14159265358979323846f;

float sFftRe[kMicFftSize];
float sFftIm[kMicFftSize];

void runRadix2Fft(float* re, float* im, size_t n) {
    size_t j = 0;
    for (size_t i = 0; i < n; ++i) {
        if (i < j) {
            std::swap(re[i], re[j]);
            std::swap(im[i], im[j]);
        }
        size_t m = n >> 1;
        while (m >= 1 && j >= m) {
            j -= m;
            m >>= 1;
        }
        j += m;
    }

    for (size_t len = 2; len <= n; len <<= 1) {
        const float angle = -2.0f * kPi / static_cast<float>(len);
        const float wLenRe = std::cos(angle);
        const float wLenIm = std::sin(angle);
        const size_t half = len >> 1;
        for (size_t i = 0; i < n; i += len) {
            float wRe = 1.0f;
            float wIm = 0.0f;
            for (size_t k = 0; k < half; ++k) {
                const size_t u = i + k;
                const size_t v = i + k + half;
                const float tRe = re[v] * wRe - im[v] * wIm;
                const float tIm = re[v] * wIm + im[v] * wRe;
                re[v] = re[u] - tRe;
                im[v] = im[u] - tIm;
                re[u] += tRe;
                im[u] += tIm;
                const float nextWRe = wRe * wLenRe - wIm * wLenIm;
                wIm = wRe * wLenIm + wIm * wLenRe;
                wRe = nextWRe;
            }
        }
    }
}

void writeU16Le(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
}

void writeU32Le(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
    p[2] = static_cast<uint8_t>((v >> 16) & 0xFFu);
    p[3] = static_cast<uint8_t>((v >> 24) & 0xFFu);
}

uint16_t readU16Le(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t readU32Le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

}  // namespace

void analyzeMicFrame(const int16_t* samples,
                     size_t sampleCount,
                     uint32_t sampleRateHz,
                     MicState& state) {
    if (!samples || sampleCount < kMicFftSize || sampleRateHz == 0) {
        decayMicState(state);
        return;
    }

    float mean = 0.0f;
    for (size_t i = 0; i < kMicFftSize; ++i) {
        mean += static_cast<float>(samples[i]);
    }
    mean /= static_cast<float>(kMicFftSize);

    double sumSq = 0.0;
    for (size_t i = 0; i < kMicFftSize; ++i) {
        const float ac = static_cast<float>(samples[i]) - mean;
        sumSq += static_cast<double>(ac) * static_cast<double>(ac);
        const float w =
            0.5f * (1.0f - std::cos(2.0f * kPi * static_cast<float>(i) /
                                    static_cast<float>(kMicFftSize - 1)));
        sFftRe[i] = (ac / 32768.0f) * w;
        sFftIm[i] = 0.0f;
    }

    const float rms = static_cast<float>(std::sqrt(sumSq / static_cast<double>(kMicFftSize)));
    float db = (rms > 1.0f) ? (20.0f * std::log10(rms / 32768.0f)) : -60.0f;
    if (db < -60.0f) db = -60.0f;
    if (db > 0.0f) db = 0.0f;

    state.dbFs = (db > state.dbFs) ? (0.7f * db + 0.3f * state.dbFs)
                                   : (0.25f * db + 0.75f * state.dbFs);
    if (db > state.peakDbFs) {
        state.peakDbFs = db;
    } else {
        state.peakDbFs = std::max(state.dbFs, state.peakDbFs - 0.35f);
    }

    runRadix2Fft(sFftRe, sFftIm, kMicFftSize);

    const size_t halfN = kMicFftSize / 2;
    size_t bestBin = 0;
    float bestMag = 0.0f;
    for (size_t b = 2; b < halfN; ++b) {
        const float mag = std::sqrt(sFftRe[b] * sFftRe[b] + sFftIm[b] * sFftIm[b]);
        if (mag > bestMag) {
            bestMag = mag;
            bestBin = b;
        }
    }

    if (db > -52.0f && bestBin >= 2 && bestMag > 0.01f) {
        float delta = 0.0f;
        if (bestBin > 2 && bestBin + 1 < halfN) {
            const float mL = std::sqrt(sFftRe[bestBin - 1] * sFftRe[bestBin - 1] +
                                       sFftIm[bestBin - 1] * sFftIm[bestBin - 1]);
            const float mR = std::sqrt(sFftRe[bestBin + 1] * sFftRe[bestBin + 1] +
                                       sFftIm[bestBin + 1] * sFftIm[bestBin + 1]);
            const float denom = (mL - 2.0f * bestMag + mR);
            if (std::fabs(denom) > 1e-6f) {
                delta = 0.5f * (mL - mR) / denom;
                if (delta < -0.5f) delta = -0.5f;
                if (delta > 0.5f) delta = 0.5f;
            }
        }
        const float binHz = static_cast<float>(sampleRateHz) / static_cast<float>(kMicFftSize);
        const float freq = (static_cast<float>(bestBin) + delta) * binHz;
        state.dominantHz = static_cast<uint16_t>(std::max(0.0f, std::min(9999.0f, freq)));
    } else {
        state.dominantHz = 0;
    }

    static constexpr uint8_t kBandBinStart[kEqBands + 1] = {
        2, 3, 4, 5, 6, 8, 10, 13, 17, 22, 28, 36, 46, 60, 78, 100, 127
    };

    for (size_t band = 0; band < kEqBands; ++band) {
        const size_t b0 = kBandBinStart[band];
        const size_t b1 = kBandBinStart[band + 1];
        float maxBandMag = 0.0f;
        for (size_t b = b0; b < b1 && b < halfN; ++b) {
            const float mag = std::sqrt(sFftRe[b] * sFftRe[b] + sFftIm[b] * sFftIm[b]);
            if (mag > maxBandMag) maxBandMag = mag;
        }
        const float normAmp = maxBandMag / 64.0f;
        float bandDb = (normAmp > 1e-5f) ? (20.0f * std::log10(normAmp)) : -60.0f;
        if (bandDb < -60.0f) bandDb = -60.0f;
        if (bandDb > 0.0f) bandDb = 0.0f;
        const int target = static_cast<int>(((bandDb + 60.0f) / 60.0f) * 100.0f);
        const int prev = static_cast<int>(state.bands[band]);
        int next = (target > prev) ? ((target * 3 + prev) / 4) : std::max(target, prev - 7);
        if (next < 0) next = 0;
        if (next > 100) next = 100;
        state.bands[band] = static_cast<uint8_t>(next);

        if (state.bands[band] >= state.peakHold[band]) {
            state.peakHold[band] = state.bands[band];
        } else if (state.peakHold[band] > 2) {
            state.peakHold[band] = static_cast<uint8_t>(state.peakHold[band] - 2);
        } else {
            state.peakHold[band] = 0;
        }
    }
}

void decayMicState(MicState& state) {
    state.dbFs = std::max(-60.0f, state.dbFs - 2.0f);
    state.peakDbFs = std::max(-60.0f, state.peakDbFs - 0.5f);
    state.dominantHz = 0;
    for (size_t i = 0; i < kEqBands; ++i) {
        state.bands[i] = (state.bands[i] > 6) ? static_cast<uint8_t>(state.bands[i] - 6) : 0;
        state.peakHold[i] =
            (state.peakHold[i] > 2) ? static_cast<uint8_t>(state.peakHold[i] - 2) : 0;
    }
}

void buildWavHeader(uint32_t dataBytes, uint32_t sampleRate, uint8_t out[44]) {
    const uint32_t riffSize = 36u + dataBytes;
    const uint32_t byteRate = sampleRate * 2u;  // 16-bit mono
    std::memcpy(out + 0, "RIFF", 4);
    writeU32Le(out + 4, riffSize);
    std::memcpy(out + 8, "WAVE", 4);
    std::memcpy(out + 12, "fmt ", 4);
    writeU32Le(out + 16, 16u);         // PCM chunk size
    writeU16Le(out + 20, 1u);          // PCM format
    writeU16Le(out + 22, 1u);          // Mono
    writeU32Le(out + 24, sampleRate);
    writeU32Le(out + 28, byteRate);
    writeU16Le(out + 32, 2u);          // Block align
    writeU16Le(out + 34, 16u);         // Bits per sample
    std::memcpy(out + 36, "data", 4);
    writeU32Le(out + 40, dataBytes);
}

bool parseWavHeader(const uint8_t in[44],
                    uint32_t& outSampleRate,
                    uint32_t& outDataBytes) {
    if (!in) return false;
    if (std::memcmp(in + 0, "RIFF", 4) != 0) return false;
    if (std::memcmp(in + 8, "WAVE", 4) != 0) return false;
    if (std::memcmp(in + 12, "fmt ", 4) != 0) return false;
    const uint16_t audioFmt = readU16Le(in + 20);
    const uint16_t channels = readU16Le(in + 22);
    const uint32_t sr = readU32Le(in + 24);
    const uint16_t bits = readU16Le(in + 34);
    if (audioFmt != 1u || channels != 1u || bits != 16u || sr < 8000u || sr > 48000u) {
        return false;
    }
    if (std::memcmp(in + 36, "data", 4) != 0) return false;
    outSampleRate = sr;
    outDataBytes = readU32Le(in + 40);
    return true;
}

void formatDuration(uint32_t totalSec, char* out, size_t cap) {
    if (!out || cap == 0) return;
    const uint32_t mins = totalSec / 60u;
    const uint32_t secs = totalSec % 60u;
    std::snprintf(out, cap, "%02lu:%02lu",
                  static_cast<unsigned long>(mins),
                  static_cast<unsigned long>(secs));
}

void nextMemoFilename(const MemoEntry* memos,
                      size_t count,
                      char* outName,
                      size_t cap) {
    for (int idx = 1; idx <= 999; ++idx) {
        char candidate[32];
        std::snprintf(candidate, sizeof(candidate), "MEMO_%03d.wav", idx);
        bool exists = false;
        for (size_t i = 0; i < count; ++i) {
            if (std::strcmp(memos[i].filename, candidate) == 0) {
                exists = true;
                break;
            }
        }
        if (!exists) {
            std::strncpy(outName, candidate, cap - 1);
            outName[cap - 1] = '\0';
            return;
        }
    }
    std::strncpy(outName, "MEMO_999.wav", cap - 1);
    outName[cap - 1] = '\0';
}

}  // namespace voice_memo_app
}  // namespace cardputer_os
