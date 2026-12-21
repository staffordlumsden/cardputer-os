#pragma once

#include <cstddef>
#include <cstdint>

namespace cardputer_os {
namespace battery_app {

static constexpr uint8_t kBatteryAdcPin = 10;
static constexpr size_t kAdcBurstSamples = 16;

struct BatteryTelemetry {
    bool valid = false;
    uint16_t rawPinInstMv = 0;   // Single-shot analogReadMilliVolts(10)
    uint16_t rawPinAvgMv = 0;    // 16-sample trimmed mean on GPIO10
    int32_t apiVoltageMv = 0;    // M5Cardputer.Power.getBatteryVoltage() (GPIO10 x 2.0)
    int32_t avgVoltageMv = 0;    // rawPinAvgMv * 2
    int32_t apiLevelPct = -1;    // M5Cardputer.Power.getBatteryLevel() linear 0..100
    int32_t lipoOcvPct = -1;     // Non-linear Li-Po OCV estimate 0..100
    int32_t minVoltageMv = 0;    // Session minimum battery voltage (mV)
    int32_t maxVoltageMv = 0;    // Session maximum battery voltage (mV)
    uint32_t sampleCount = 0;
};

struct ImuTiltState {
    bool available = false;
    bool initialized = false;
    float ax = 0.0f;
    float ay = 0.0f;
    float az = 1.0f;
    float gx = 0.0f;
    float gy = 0.0f;
    float gz = 0.0f;
    float pitchDeg = 0.0f;
    float rollDeg = 0.0f;
    float yawDeg = 0.0f;
    float swayX = 0.0f;          // Low-pass filtered lateral accel offset (-1..1)
    float swayY = 0.0f;          // Low-pass filtered longitudinal accel offset (-1..1)
};

struct BatteryModel {
    bool externalReady = false;
    BatteryTelemetry telemetry{};
    ImuTiltState imu{};
};

struct Point2i {
    int16_t x = 0;
    int16_t y = 0;
};

enum class WireEdgeKind : uint8_t {
    Body = 0,
    Terminal = 1,
    Charge = 2,
    Tick = 3,
};

struct WireEdge {
    Point2i a{};
    Point2i b{};
    float depth = 0.0f;
    WireEdgeKind kind = WireEdgeKind::Body;
    bool highlight = false;
};

// 12 body edges + 12 terminal cap edges + 12 charge block edges + 6 level-tick segments = 42 max.
static constexpr size_t kMaxBatteryWireEdges = 42;

struct ProjectedBattery3D {
    WireEdge edges[kMaxBatteryWireEdges]{};
    size_t edgeCount = 0;
    Point2i plusCenter{};
    Point2i floorCrossA0{};
    Point2i floorCrossA1{};
    Point2i floorCrossB0{};
    Point2i floorCrossB1{};
    bool hasCharge = false;
};

}  // namespace battery_app
}  // namespace cardputer_os
