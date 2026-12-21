#include "SensorMath.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace cardputer_os {
namespace sensors_app {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kRadToDeg = 180.0f / kPi;

// Static FFT scratch buffers avoid stack bloat on ESP32-S3 8 KiB loopTask.
float sFftRe[kMicFftSize];
float sFftIm[kMicFftSize];

struct Vec3 {
    float x;
    float y;
    float z;
};

Vec3 rotateEuler(const Vec3& v, float pitchRad, float rollRad, float yawRad) {
    // Rotate X (pitch)
    const float cp = std::cos(pitchRad);
    const float sp = std::sin(pitchRad);
    const float y1 = v.y * cp - v.z * sp;
    const float z1 = v.y * sp + v.z * cp;
    const float x1 = v.x;

    // Rotate Y (roll)
    const float cr = std::cos(rollRad);
    const float sr = std::sin(rollRad);
    const float x2 = x1 * cr + z1 * sr;
    const float z2 = -x1 * sr + z1 * cr;
    const float y2 = y1;

    // Rotate Z (yaw)
    const float cy = std::cos(yawRad);
    const float sy = std::sin(yawRad);
    return Vec3{x2 * cy - y2 * sy, x2 * sy + y2 * cy, z2};
}

// True isometric projection (azimuth 45 deg, elevation 35.264 deg).
Point2i isoProject(const Vec3& v, int cx, int cy, float scale, float& outDepth) {
    constexpr float kCos30 = 0.86602540378f;
    constexpr float kSin30 = 0.5f;
    const float sx = (v.x - v.y) * kCos30 * scale;
    const float sy = ((v.x + v.y) * kSin30 - v.z) * scale;
    outDepth = v.x + v.y + v.z;
    Point2i pt;
    pt.x = static_cast<int16_t>(cx + static_cast<int>(std::lround(sx)));
    pt.y = static_cast<int16_t>(cy + static_cast<int>(std::lround(sy)));
    return pt;
}

void runRadix2Fft(float* re, float* im, size_t n) {
    // Bit-reversal permutation.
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

    // Cooley-Tukey butterflies.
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

// Exact 4x14 M5Cardputer ADV matrix matching M5Cardputer Keyboard.h _key_value_map.
const KeyCapDef kKeyCaps[kKbRows][kKbCols] = {
    {
        {"`", "~", "ESC", false},
        {"1", "!", "1", false},
        {"2", "@", "2", false},
        {"3", "#", "3", false},
        {"4", "$", "4", false},
        {"5", "%", "5", false},
        {"6", "^", "6", false},
        {"7", "&", "7", false},
        {"8", "*", "8", false},
        {"9", "(", "9", false},
        {"0", ")", "0", false},
        {"-", "_", "-", false},
        {"=", "+", "=", false},
        {"DL", "DL", "DL", false},
    },
    {
        {"TB", "TB", "TB", false},
        {"q", "Q", "q", false},
        {"w", "W", "w", false},
        {"e", "E", "e", false},
        {"r", "R", "r", false},
        {"t", "T", "t", false},
        {"y", "Y", "y", false},
        {"u", "U", "u", false},
        {"i", "I", "i", false},
        {"o", "O", "o", false},
        {"p", "P", "p", false},
        {"[", "{", "[", false},
        {"]", "}", "]", false},
        {"\\", "|", "\\", false},
    },
    {
        {"Fn", "Fn", "Fn", true},
        {"Aa", "AA", "Aa", true},
        {"a", "A", "a", false},
        {"s", "S", "s", false},
        {"d", "D", "d", false},
        {"f", "F", "f", false},
        {"g", "G", "g", false},
        {"h", "H", "h", false},
        {"j", "J", "j", false},
        {"k", "K", "k", false},
        {"l", "L", "l", false},
        {";", ":", "UP", false},
        {"'", "\"", "'", false},
        {"EN", "EN", "MN", false},
    },
    {
        {"CT", "CT", "CT", true},
        {"OP", "OP", "OP", true},
        {"AL", "AL", "AL", true},
        {"z", "Z", "z", false},
        {"x", "X", "x", false},
        {"c", "C", "c", false},
        {"v", "V", "v", false},
        {"b", "B", "b", false},
        {"n", "N", "n", false},
        {"m", "M", "m", false},
        {",", "<", "LT", false},
        {".", ">", "DN", false},
        {"/", "?", "RT", false},
        {"SP", "SP", "SP", false},
    },
};

void appendToken(char* dst, size_t cap, const char* token) {
    if (!dst || !token || token[0] == '\0' || cap == 0) return;
    const size_t cur = std::strlen(dst);
    if (cur > 0) {
        if (cur + 3 >= cap) return;
        std::strcat(dst, " + ");
    }
    const size_t now = std::strlen(dst);
    if (now + 1 >= cap) return;
    std::strncat(dst, token, cap - now - 1);
}

}  // namespace

void updateImuOrientation(ImuState& st, float dtSec) {
    if (dtSec < 0.001f) dtSec = 0.001f;
    if (dtSec > 0.25f) dtSec = 0.25f;

    const float accelRoll =
        std::atan2(-st.ax, std::sqrt(st.ay * st.ay + st.az * st.az)) * kRadToDeg;
    const float accelPitch = std::atan2(st.ay, st.az) * kRadToDeg;

    if (!st.orientationInitialized) {
        st.pitchDeg = accelPitch;
        st.rollDeg = accelRoll;
        st.yawDeg = 0.0f;
        st.orientationInitialized = true;
        return;
    }

    constexpr float kAlpha = 0.90f;
    st.pitchDeg = kAlpha * (st.pitchDeg + st.gx * dtSec) + (1.0f - kAlpha) * accelPitch;
    st.rollDeg = kAlpha * (st.rollDeg + st.gy * dtSec) + (1.0f - kAlpha) * accelRoll;
    // Ignore tiny gyro bias deadzone for clean stationary yaw.
    const float gzClean = (std::fabs(st.gz) < 1.2f) ? 0.0f : st.gz;
    st.yawDeg += gzClean * dtSec;
    while (st.yawDeg > 180.0f) st.yawDeg -= 360.0f;
    while (st.yawDeg < -180.0f) st.yawDeg += 360.0f;
}

void resetImuYaw(ImuState& st) {
    st.yawDeg = 0.0f;
}

void projectIsometricCardputer(float pitchDeg,
                               float rollDeg,
                               float yawDeg,
                               int cx,
                               int cy,
                               float scale,
                               ProjectedIsoBox& out) {
    // Cardputer-proportioned rectangular slab (wide X, medium Y, slim Z).
    constexpr float kHx = 1.10f;
    constexpr float kHy = 0.68f;
    constexpr float kHz = 0.24f;

    static const Vec3 kLocalVerts[8] = {
        {-kHx, -kHy, -kHz},  // 0: back-left-bottom
        { kHx, -kHy, -kHz},  // 1: back-right-bottom
        { kHx,  kHy, -kHz},  // 2: front-right-bottom
        {-kHx,  kHy, -kHz},  // 3: front-left-bottom
        {-kHx, -kHy,  kHz},  // 4: back-left-top
        { kHx, -kHy,  kHz},  // 5: back-right-top
        { kHx,  kHy,  kHz},  // 6: front-right-top
        {-kHx,  kHy,  kHz},  // 7: front-left-top
    };

    static const uint8_t kEdgePairs[12][2] = {
        {0, 1}, {1, 2}, {2, 3}, {3, 0},  // bottom face
        {4, 5}, {5, 6}, {6, 7}, {7, 4},  // top face
        {0, 4}, {1, 5}, {2, 6}, {3, 7},  // verticals
    };

    const float pRad = pitchDeg * kDegToRad;
    const float rRad = rollDeg * kDegToRad;
    const float yRad = yawDeg * kDegToRad;

    float depths[8];
    for (int i = 0; i < 8; ++i) {
        const Vec3 rv = rotateEuler(kLocalVerts[i], pRad, rRad, yRad);
        out.verts[i] = isoProject(rv, cx, cy, scale, depths[i]);
    }

    for (int e = 0; e < 12; ++e) {
        out.edges[e].a = kEdgePairs[e][0];
        out.edges[e].b = kEdgePairs[e][1];
        out.edges[e].depth = 0.5f * (depths[out.edges[e].a] + depths[out.edges[e].b]);
        out.edges[e].isTopFace = (e >= 4 && e <= 7);
    }

    // Sort back-to-front so nearer edges always paint over far edges.
    std::sort(out.edges, out.edges + 12,
              [](const ProjectedEdge& lhs, const ProjectedEdge& rhs) {
                  return lhs.depth < rhs.depth;
              });

    // Top-surface screen divider line (marks the top/front of the Cardputer).
    float dummyDepth = 0.0f;
    out.frontMarkerA =
        isoProject(rotateEuler(Vec3{-0.85f, -0.08f, kHz}, pRad, rRad, yRad),
                   cx, cy, scale, dummyDepth);
    out.frontMarkerB =
        isoProject(rotateEuler(Vec3{0.85f, -0.08f, kHz}, pRad, rRad, yRad),
                   cx, cy, scale, dummyDepth);

    // Local X/Y/Z axis triad from center.
    out.origin = isoProject(Vec3{0.0f, 0.0f, 0.0f}, cx, cy, scale, dummyDepth);
    out.axisX = isoProject(rotateEuler(Vec3{1.45f, 0.0f, 0.0f}, pRad, rRad, yRad),
                           cx, cy, scale, dummyDepth);
    out.axisY = isoProject(rotateEuler(Vec3{0.0f, 1.05f, 0.0f}, pRad, rRad, yRad),
                           cx, cy, scale, dummyDepth);
    out.axisZ = isoProject(rotateEuler(Vec3{0.0f, 0.0f, 0.85f}, pRad, rRad, yRad),
                           cx, cy, scale, dummyDepth);
}

void analyzeMicFrame(const int16_t* samples,
                     size_t sampleCount,
                     uint32_t sampleRateHz,
                     MicState& state) {
    if (!samples || sampleCount < kMicFftSize || sampleRateHz == 0) {
        decayMicState(state);
        return;
    }

    // 1. Compute DC mean and AC RMS level.
    float mean = 0.0f;
    for (size_t i = 0; i < kMicFftSize; ++i) {
        mean += static_cast<float>(samples[i]);
    }
    mean /= static_cast<float>(kMicFftSize);

    double sumSq = 0.0;
    for (size_t i = 0; i < kMicFftSize; ++i) {
        const float ac = static_cast<float>(samples[i]) - mean;
        sumSq += static_cast<double>(ac) * static_cast<double>(ac);
        // Apply Hann window for clean FFT spectral leakage suppression.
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

    // Smooth dB meter (fast attack, smooth release) & peak hold.
    state.dbFs = (db > state.dbFs) ? (0.7f * db + 0.3f * state.dbFs)
                                   : (0.25f * db + 0.75f * state.dbFs);
    if (db > state.peakDbFs) {
        state.peakDbFs = db;
    } else {
        state.peakDbFs = std::max(state.dbFs, state.peakDbFs - 0.35f);
    }

    // 2. Run 256-point FFT.
    runRadix2Fft(sFftRe, sFftIm, kMicFftSize);

    // 3. Find dominant frequency (skip DC bins 0..1; Nyquist is bin 127).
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
        // Parabolic interpolation around peak bin for accurate Hz estimate.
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

    // 4. Map 128 FFT bins into 16 logarithmically-spaced equalizer bands (~125 Hz..7.8 kHz).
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
        // Normalize FFT magnitude (Hann window gain ~N/4 = 64) into -60..0 dB -> 0..100%.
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

void pushTempSample(TempState& state, float socTempC) {
    state.socTempC = socTempC;
    if (!state.socValid) {
        state.minSocC = socTempC;
        state.maxSocC = socTempC;
        state.socValid = true;
    } else {
        if (socTempC < state.minSocC) state.minSocC = socTempC;
        if (socTempC > state.maxSocC) state.maxSocC = socTempC;
    }
    const int16_t deci = static_cast<int16_t>(std::lround(socTempC * 10.0f));
    state.historyDeciC[state.historyHead] = deci;
    state.historyHead = (state.historyHead + 1) % kTempHistoryLen;
    if (state.historyCount < kTempHistoryLen) {
        ++state.historyCount;
    }
}

float tempHistoryAt(const TempState& state, size_t chronologicalIndex) {
    if (state.historyCount == 0 || chronologicalIndex >= state.historyCount) {
        return state.socTempC;
    }
    const size_t oldest =
        (state.historyHead + kTempHistoryLen - state.historyCount) % kTempHistoryLen;
    const size_t idx = (oldest + chronologicalIndex) % kTempHistoryLen;
    return static_cast<float>(state.historyDeciC[idx]) * 0.1f;
}

int rssiToSegments(int32_t rssiDbm, bool connected) {
    if (!connected || rssiDbm <= -100) return 0;
    if (rssiDbm >= -45) return 10;
    // Map -95..-45 dBm linearly to 1..10 segments.
    const int seg = 1 + ((rssiDbm + 95) * 9) / 50;
    return std::max(1, std::min(10, seg));
}

const KeyCapDef& keyCapAt(int row, int col) {
    const int r = std::max(0, std::min(kKbRows - 1, row));
    const int c = std::max(0, std::min(kKbCols - 1, col));
    return kKeyCaps[r][c];
}

bool isKeyboardUpperLayer(const KeyboardMatrixState& kb) {
    return kb.shiftActive || kb.capsActive;
}

const char* keyDisplayLegend(int row, int col, bool upperLayer, bool fnLayer) {
    const KeyCapDef& def = keyCapAt(row, col);
    if (fnLayer && std::strcmp(def.fnLabel, def.normal) != 0) {
        return def.fnLabel;
    }
    return upperLayer ? def.shifted : def.normal;
}

void formatKeyboardCombo(const KeyboardMatrixState& kb, char* out, size_t outCap) {
    if (!out || outCap == 0) return;
    out[0] = '\0';

    const bool upper = isKeyboardUpperLayer(kb);
    const bool fn = kb.fnActive;

    // Emit modifiers first in natural order.
    if (kb.fnActive) appendToken(out, outCap, "Fn");
    if (kb.ctrlActive) appendToken(out, outCap, "Ctrl");
    if (kb.shiftActive) appendToken(out, outCap, "Aa");
    if (kb.optActive) appendToken(out, outCap, "Opt");
    if (kb.altActive) appendToken(out, outCap, "Alt");

    // Emit all non-modifier pressed keys using the active layer legend.
    for (int r = 0; r < kKbRows; ++r) {
        for (int c = 0; c < kKbCols; ++c) {
            if (!kb.pressed[r][c]) continue;
            const KeyCapDef& def = kKeyCaps[r][c];
            if (def.isModifier) continue;
            const char* leg = keyDisplayLegend(r, c, upper, fn);
            if (std::strcmp(leg, "SP") == 0) appendToken(out, outCap, "SPACE");
            else if (std::strcmp(leg, "EN") == 0) appendToken(out, outCap, "ENTER");
            else if (std::strcmp(leg, "DL") == 0) appendToken(out, outCap, "DEL");
            else if (std::strcmp(leg, "TB") == 0) appendToken(out, outCap, "TAB");
            else appendToken(out, outCap, leg);
        }
    }

    if (out[0] == '\0') {
        std::strncpy(out, kb.capsActive ? "CAPS LOCK ACTIVE" : "PRESS ANY KEY", outCap - 1);
        out[outCap - 1] = '\0';
    }
}

}  // namespace sensors_app
}  // namespace cardputer_os
