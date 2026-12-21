#pragma once

#include <cstddef>
#include <cstdint>

#include "BatteryTypes.h"

namespace cardputer_os {
namespace battery_app {

// Trimmed average of raw ADC millivolt samples (discards lowest 2 and highest 2
// when count >= 6 to suppress single-sample Wi-Fi/SPI ADC noise).
uint16_t computeAveragedAdcMv(const uint16_t* samples, size_t count);

// Exact M5Unified Power_Class::getBatteryLevel() linear mapping:
// (mv - 3300) * 100 / (4150 - 3350), clamped to [0, 100].
int32_t computeLinearBatteryPercent(int32_t batteryMv);

// Piecewise non-linear single-cell Li-Po open-circuit voltage estimate (0..100%).
int32_t computeLipoOcvPercent(int32_t batteryMv);

// Updates telemetry struct and session min/max bounds.
void updateBatteryTelemetry(BatteryTelemetry& telemetry,
                            uint16_t rawPinInstMv,
                            uint16_t rawPinAvgMv,
                            int32_t apiVoltageMv,
                            int32_t apiLevelPct);

// Resets session min/max bounds to the current battery voltage.
void resetTelemetryMinMax(BatteryTelemetry& telemetry);

// Updates pitch, roll, yaw and accelerometer sway from BMI270 accel (g) & gyro (dps).
void updateTiltFromImu(ImuTiltState& state,
                       float ax,
                       float ay,
                       float az,
                       float gx,
                       float gy,
                       float gz,
                       float dtSec);

void resetTiltYaw(ImuTiltState& state);

// Projects a classic 3D wireframe battery (body + positive terminal cap +
// internal 3D charge volume scaled by levelPct) with depth-sorted edges.
void projectBattery3D(float pitchDeg,
                      float rollDeg,
                      float yawDeg,
                      float swayX,
                      float swayY,
                      int32_t levelPct,
                      int cx,
                      int cy,
                      float scale,
                      ProjectedBattery3D& out);

}  // namespace battery_app
}  // namespace cardputer_os
