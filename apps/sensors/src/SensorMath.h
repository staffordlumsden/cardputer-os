#pragma once

#include "SensorTypes.h"

#include <cstddef>
#include <cstdint>

namespace cardputer_os {
namespace sensors_app {

struct Point2i {
    int16_t x = 0;
    int16_t y = 0;
};

struct ProjectedEdge {
    uint8_t a = 0;
    uint8_t b = 0;
    float depth = 0.0f;  // Higher = closer to camera
    bool isTopFace = false;
};

struct ProjectedIsoBox {
    Point2i verts[8]{};
    ProjectedEdge edges[12]{};
    Point2i origin{};
    Point2i axisX{};
    Point2i axisY{};
    Point2i axisZ{};
    Point2i frontMarkerA{};
    Point2i frontMarkerB{};
};

struct KeyCapDef {
    const char* normal;
    const char* shifted;
    const char* fnLabel;
    bool isModifier;
};

// IMU complementary filter & true isometric 3D projection.
void updateImuOrientation(ImuState& st, float dtSec);
void resetImuYaw(ImuState& st);
void projectIsometricCardputer(float pitchDeg,
                               float rollDeg,
                               float yawDeg,
                               int cx,
                               int cy,
                               float scale,
                               ProjectedIsoBox& out);

// Audio DSP: DC removal, dBFS RMS/peak, 256-pt Radix-2 FFT, 16-band EQ & dominant Hz.
void analyzeMicFrame(const int16_t* samples,
                     size_t sampleCount,
                     uint32_t sampleRateHz,
                     MicState& state);
void decayMicState(MicState& state);

// Temperature history ring helper.
void pushTempSample(TempState& state, float socTempC);
float tempHistoryAt(const TempState& state, size_t chronologicalIndex);

// Wi-Fi RSSI -> 0..10 signal bars.
int rssiToSegments(int32_t rssiDbm, bool connected);

// Exact 4x14 Cardputer ADV keyboard matrix definitions & combo formatting.
const KeyCapDef& keyCapAt(int row, int col);
bool isKeyboardUpperLayer(const KeyboardMatrixState& kb);
const char* keyDisplayLegend(int row, int col, bool upperLayer, bool fnLayer);
void formatKeyboardCombo(const KeyboardMatrixState& kb, char* out, size_t outCap);

}  // namespace sensors_app
}  // namespace cardputer_os
