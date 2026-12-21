#include <cassert>
#include <cmath>
#include <cstdio>

#include "BatteryMath.h"

using namespace cardputer_os::battery_app;

int main() {
    // 1. Trimmed ADC averaging rejects outliers cleanly.
    const uint16_t noisy[16] = {
        1200, 1400, 2000, 2002, 1998, 2001, 1999, 2000,
        2003, 1997, 2000, 2001, 1999, 2000, 2490, 2500
    };
    const uint16_t avg = computeAveragedAdcMv(noisy, 16);
    assert(avg >= 1999 && avg <= 2001);
    assert(computeAveragedAdcMv(nullptr, 0) == 0);

    // 2. Exact M5Unified linear battery percentage formula.
    assert(computeLinearBatteryPercent(3200) == 0);
    assert(computeLinearBatteryPercent(3300) == 0);
    assert(computeLinearBatteryPercent(3700) == 50);
    assert(computeLinearBatteryPercent(4100) == 100);
    assert(computeLinearBatteryPercent(4200) == 100);

    // 3. Non-linear Li-Po OCV curve is monotonic and bounded.
    assert(computeLipoOcvPercent(3200) == 0);
    assert(computeLipoOcvPercent(3300) == 0);
    assert(computeLipoOcvPercent(3830) == 50);
    assert(computeLipoOcvPercent(4200) == 100);
    assert(computeLipoOcvPercent(4300) == 100);
    int32_t prevPct = -1;
    for (int32_t mv = 3300; mv <= 4200; mv += 25) {
        const int32_t pct = computeLipoOcvPercent(mv);
        assert(pct >= prevPct);
        prevPct = pct;
    }

    // 4. Telemetry updates min/max and resets properly.
    BatteryTelemetry tel{};
    updateBatteryTelemetry(tel, 2010, 2000, 4000, 87);
    assert(tel.valid);
    assert(tel.rawPinInstMv == 2010);
    assert(tel.rawPinAvgMv == 2000);
    assert(tel.avgVoltageMv == 4000);
    assert(tel.minVoltageMv == 4000);
    assert(tel.maxVoltageMv == 4000);
    assert(tel.apiLevelPct == 87);

    updateBatteryTelemetry(tel, 1940, 1950, 3900, 75);
    assert(tel.minVoltageMv == 3900);
    assert(tel.maxVoltageMv == 4000);

    updateBatteryTelemetry(tel, 2060, 2050, 4100, 100);
    assert(tel.minVoltageMv == 3900);
    assert(tel.maxVoltageMv == 4100);

    resetTelemetryMinMax(tel);
    assert(tel.minVoltageMv == 4100);
    assert(tel.maxVoltageMv == 4100);

    // 5. IMU tilt tracking responds to gravity vector and resets yaw.
    ImuTiltState imu{};
    updateTiltFromImu(imu, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.033f);
    assert(imu.initialized);
    assert(std::fabs(imu.pitchDeg) < 0.5f);
    assert(std::fabs(imu.rollDeg) < 0.5f);

    // Tilt forward & right with gyro yaw.
    for (int i = 0; i < 40; ++i) {
        updateTiltFromImu(imu, -0.5f, 0.5f, 0.707f, 0.0f, 0.0f, 30.0f, 0.033f);
    }
    assert(imu.pitchDeg > 20.0f);
    assert(imu.rollDeg > 20.0f);
    assert(std::fabs(imu.yawDeg) > 10.0f);
    resetTiltYaw(imu);
    assert(std::fabs(imu.yawDeg) < 0.001f);

    // 6. 3D battery wireframe projection: edges sorted back-to-front & within sprite bounds.
    ProjectedBattery3D proj{};
    projectBattery3D(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 75, 71, 101, 54.0f, proj);
    // 12 body + 12 terminal + 12 charge + 3 ticks = 39 edges
    assert(proj.edgeCount == 39);
    assert(proj.hasCharge);
    for (size_t i = 1; i < proj.edgeCount; ++i) {
        assert(proj.edges[i - 1].depth <= proj.edges[i].depth + 1e-5f);
    }
    for (size_t i = 0; i < proj.edgeCount; ++i) {
        assert(proj.edges[i].a.x >= 0 && proj.edges[i].a.x < 142);
        assert(proj.edges[i].a.y >= 0 && proj.edges[i].a.y < 194);
        assert(proj.edges[i].b.x >= 0 && proj.edges[i].b.x < 142);
        assert(proj.edges[i].b.y >= 0 && proj.edges[i].b.y < 194);
    }

    // 0% battery omits inner charge prism (12 body + 12 terminal + 3 ticks = 27 edges).
    ProjectedBattery3D emptyProj{};
    projectBattery3D(15.0f, -20.0f, 35.0f, 0.4f, -0.3f, 0, 71, 101, 54.0f, emptyProj);
    assert(!emptyProj.hasCharge);
    assert(emptyProj.edgeCount == 27);

    // Tilting changes projected vertex coordinates.
    ProjectedBattery3D tilted{};
    projectBattery3D(25.0f, -30.0f, 15.0f, 0.5f, 0.2f, 75, 71, 101, 54.0f, tilted);
    assert(tilted.plusCenter.x != proj.plusCenter.x || tilted.plusCenter.y != proj.plusCenter.y);

    std::printf("Battery App C++ host tests passed!\n");
    return 0;
}
