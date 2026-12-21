#include "SensorMath.h"
#include "SensorTypes.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace cardputer_os::sensors_app;

namespace {

int gFailures = 0;

void expect(bool cond, const char* msg, int line) {
    if (!cond) {
        std::fprintf(stderr, "FAIL line %d: %s\n", line, msg);
        ++gFailures;
    }
}

#define CHECK(cond) expect((cond), #cond, __LINE__)

void testImuOrientationAndIsometricProjection() {
    ImuState st{};
    st.available = true;
    // Device flat on table: az = 1g, ax = 0, ay = 0.
    st.ax = 0.0f;
    st.ay = 0.0f;
    st.az = 1.0f;
    st.gx = 0.0f;
    st.gy = 0.0f;
    st.gz = 45.0f;  // 45 deg/s yaw rotation

    updateImuOrientation(st, 0.05f);
    CHECK(st.orientationInitialized);
    CHECK(std::fabs(st.pitchDeg) < 1.0f);
    CHECK(std::fabs(st.rollDeg) < 1.0f);

    // Integrate yaw for 1 second (20 steps of 0.05s).
    for (int i = 0; i < 20; ++i) {
        updateImuOrientation(st, 0.05f);
    }
    CHECK(st.yawDeg > 40.0f && st.yawDeg < 50.0f);

    // Tilt around X (ay = 0.5, az = 0.866 -> ~30 deg pitch) and Y (ax = 0.5 -> ~-30 deg roll).
    st.ax = 0.5f;
    st.ay = 0.5f;
    st.az = 0.866f;
    st.gx = 0.0f;
    st.gy = 0.0f;
    st.gz = 0.0f;
    for (int i = 0; i < 60; ++i) {
        updateImuOrientation(st, 0.05f);
    }
    CHECK(std::fabs(st.pitchDeg) > 20.0f);
    CHECK(std::fabs(st.rollDeg) > 20.0f);

    // Reset yaw zeroes yawDeg cleanly.
    resetImuYaw(st);
    CHECK(st.yawDeg == 0.0f);

    // Project isometric 3D wireframe and check back-to-front ordering & bounds.
    ProjectedIsoBox box{};
    projectIsometricCardputer(20.0f, -15.0f, 35.0f, 74, 74, 34.0f, box);
    for (int i = 0; i < 8; ++i) {
        CHECK(box.verts[i].x > 0 && box.verts[i].x < 148);
        CHECK(box.verts[i].y > 0 && box.verts[i].y < 148);
    }
    int topFaceEdges = 0;
    for (int i = 0; i < 12; ++i) {
        CHECK(box.edges[i].a < 8 && box.edges[i].b < 8);
        if (i > 0) {
            CHECK(box.edges[i - 1].depth <= box.edges[i].depth + 1e-4f);
        }
        if (box.edges[i].isTopFace) ++topFaceEdges;
    }
    CHECK(topFaceEdges == 4);
}

void testMicFftAndEqualiser() {
    static int16_t samples[kMicFftSize];
    constexpr float kPi = 3.14159265358979323846f;
    constexpr float kToneHz = 1000.0f;
    // Add a DC offset (+1200) to confirm DC removal works cleanly.
    for (size_t i = 0; i < kMicFftSize; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kMicSampleRate);
        const float val = 1200.0f + 16000.0f * std::sin(2.0f * kPi * kToneHz * t);
        samples[i] = static_cast<int16_t>(val);
    }

    MicState mic{};
    mic.available = true;
    mic.active = true;
    // Feed 4 consecutive frames so fast-attack smoothing settles to steady-state RMS.
    for (int f = 0; f < 4; ++f) {
        analyzeMicFrame(samples, kMicFftSize, kMicSampleRate, mic);
    }

    // 16000 / 32768 peak -> RMS ~ 0.345 -> ~ -9.2 dBFS.
    CHECK(mic.dbFs > -13.0f && mic.dbFs < -6.0f);
    CHECK(mic.peakDbFs >= mic.dbFs - 0.1f);
    // Dominant frequency should be right near 1000 Hz (bin width is 62.5 Hz).
    CHECK(mic.dominantHz >= 930 && mic.dominantHz <= 1070);

    // At least one mid-frequency EQ band should light up strongly and set peakHold.
    uint8_t maxBand = 0;
    for (size_t b = 0; b < kEqBands; ++b) {
        if (mic.bands[b] > maxBand) maxBand = mic.bands[b];
        CHECK(mic.peakHold[b] >= mic.bands[b]);
    }
    CHECK(maxBand >= 40);

    // Decay should smoothly reduce bands toward zero.
    const uint8_t beforeMax = maxBand;
    for (int i = 0; i < 6; ++i) {
        decayMicState(mic);
    }
    uint8_t afterMax = 0;
    for (size_t b = 0; b < kEqBands; ++b) {
        if (mic.bands[b] > afterMax) afterMax = mic.bands[b];
    }
    CHECK(afterMax < beforeMax);

    // Silence frame should clamp to noise floor (-60 dBFS, 0 Hz).
    std::memset(samples, 0, sizeof(samples));
    MicState silent{};
    analyzeMicFrame(samples, kMicFftSize, kMicSampleRate, silent);
    CHECK(silent.dbFs <= -59.0f);
    CHECK(silent.dominantHz == 0);
}

void testTempHistoryAndRssi() {
    TempState ts{};
    for (int i = 0; i < static_cast<int>(kTempHistoryLen) + 12; ++i) {
        pushTempSample(ts, 35.0f + static_cast<float>(i) * 0.2f);
    }
    CHECK(ts.socValid);
    CHECK(ts.historyCount == kTempHistoryLen);
    CHECK(std::fabs(ts.minSocC - 35.0f) < 0.01f);
    const float oldest = tempHistoryAt(ts, 0);
    const float newest = tempHistoryAt(ts, ts.historyCount - 1);
    CHECK(newest > oldest + 10.0f);
    CHECK(std::fabs(newest - ts.socTempC) < 0.15f);

    CHECK(rssiToSegments(-45, true) == 10);
    CHECK(rssiToSegments(-100, true) == 0);
    CHECK(rssiToSegments(-95, true) == 1);
    CHECK(rssiToSegments(-45, false) == 0);
    CHECK(rssiToSegments(-70, true) >= 4 && rssiToSegments(-70, true) <= 6);
}

void testKeyboardMatrixAndAaPlusG() {
    // Verify exact Cardputer ADV matrix layout for Aa (row 2, col 1), Fn (row 2, col 0), G (row 2, col 6).
    CHECK(std::strcmp(keyCapAt(2, 0).normal, "Fn") == 0);
    CHECK(std::strcmp(keyCapAt(2, 1).normal, "Aa") == 0);
    CHECK(std::strcmp(keyCapAt(2, 6).normal, "g") == 0);
    CHECK(std::strcmp(keyCapAt(2, 6).shifted, "G") == 0);

    // Unshifted keyboard shows lowercase letters.
    KeyboardMatrixState kb{};
    CHECK(!isKeyboardUpperLayer(kb));
    CHECK(std::strcmp(keyDisplayLegend(2, 6, false, false), "g") == 0);
    CHECK(std::strcmp(keyDisplayLegend(1, 1, false, false), "q") == 0);

    // Holding Aa (Shift) + G switches entire letter layer to UPPERCASE and formats combo "Aa + G".
    kb.pressed[2][1] = true;  // Aa
    kb.pressed[2][6] = true;  // G
    kb.shiftActive = true;
    kb.pressedCount = 2;

    const bool upper = isKeyboardUpperLayer(kb);
    CHECK(upper);
    CHECK(std::strcmp(keyDisplayLegend(2, 6, upper, false), "G") == 0);
    CHECK(std::strcmp(keyDisplayLegend(1, 1, upper, false), "Q") == 0);
    CHECK(std::strcmp(keyDisplayLegend(0, 1, upper, false), "!") == 0);

    char combo[48] = {0};
    formatKeyboardCombo(kb, combo, sizeof(combo));
    CHECK(std::strcmp(combo, "Aa + G") == 0);

    // Holding Fn + ; (row 2, col 11) shows UP arrow legend and combo "Fn + UP".
    KeyboardMatrixState fnKb{};
    fnKb.pressed[2][0] = true;   // Fn
    fnKb.pressed[2][11] = true;  // ; / UP
    fnKb.fnActive = true;
    fnKb.pressedCount = 2;
    CHECK(std::strcmp(keyDisplayLegend(2, 11, false, true), "UP") == 0);
    CHECK(std::strcmp(keyDisplayLegend(0, 0, false, true), "ESC") == 0);
    formatKeyboardCombo(fnKb, combo, sizeof(combo));
    CHECK(std::strcmp(combo, "Fn + UP") == 0);
}

}  // namespace

int main() {
    testImuOrientationAndIsometricProjection();
    testMicFftAndEqualiser();
    testTempHistoryAndRssi();
    testKeyboardMatrixAndAaPlusG();

    if (gFailures != 0) {
        std::fprintf(stderr, "Sensors C++ host tests FAILED (%d failures)\n", gFailures);
        return 1;
    }
    std::printf("Sensors C++ host tests passed!\n");
    return 0;
}
