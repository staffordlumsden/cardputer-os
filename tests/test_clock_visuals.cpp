#include <cassert>
#include <cmath>
#include <cstdio>

#include "ClockVisuals.h"

using namespace cardputer_os::clock_app;

int main() {
    // 1. Timer 50 proportional blocks: full at start, monotonic decay, 0 when done.
    assert(computeTimerFilledBlocks(0, 0) == 0);
    assert(computeTimerFilledBlocks(0, 50000) == 0);
    assert(computeTimerFilledBlocks(50000, 50000) == 50);
    assert(computeTimerFilledBlocks(60000, 50000) == 50);
    assert(computeTimerFilledBlocks(25000, 50000) == 25);
    assert(computeTimerFilledBlocks(1000, 50000) == 1);
    assert(computeTimerFilledBlocks(1, 50000) == 1);

    int prevBlocks = 50;
    for (uint64_t rem = 50000; rem > 0; rem -= 500) {
        const int b = computeTimerFilledBlocks(rem, 50000);
        assert(b >= 1 && b <= prevBlocks);
        prevBlocks = b;
    }

    // 2. IMU tilt tracking responds to gravity and resets yaw.
    ClockImuState imu{};
    updateClockImu(imu, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.033f);
    assert(imu.initialized);
    assert(std::fabs(imu.pitchDeg) < 0.5f && std::fabs(imu.rollDeg) < 0.5f);
    for (int i = 0; i < 40; ++i) {
        updateClockImu(imu, -0.5f, 0.5f, 0.707f, 0.0f, 0.0f, 25.0f, 0.033f);
    }
    assert(imu.pitchDeg > 15.0f && imu.rollDeg > 15.0f && std::fabs(imu.yawDeg) > 5.0f);
    resetClockImuYaw(imu);
    assert(std::fabs(imu.yawDeg) < 0.001f);

    // 3. 3D analogue clock projection: sorted back-to-front, within 126x148 sprite bounds,
    // and rotates with accelerometer tilt.
    ProjectedClock3D clk0{};
    projectAnalogueClock3D(3, 15, 30, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 63, 76, 46.0f, clk0);
    // 16 front + 16 back + 8 struts + 12 ticks + 3 hands = 55 segments
    assert(clk0.count == 55);
    for (size_t i = 1; i < clk0.count; ++i) {
        assert(clk0.segments[i - 1].depth <= clk0.segments[i].depth + 1e-5f);
    }
    for (size_t i = 0; i < clk0.count; ++i) {
        assert(clk0.segments[i].a.x >= 0 && clk0.segments[i].a.x < 126);
        assert(clk0.segments[i].a.y >= 0 && clk0.segments[i].a.y < 148);
        assert(clk0.segments[i].b.x >= 0 && clk0.segments[i].b.x < 126);
        assert(clk0.segments[i].b.y >= 0 && clk0.segments[i].b.y < 148);
    }
    ProjectedClock3D clkTilted{};
    projectAnalogueClock3D(3, 15, 30, 30.0f, -25.0f, 15.0f, 0.5f, -0.4f, 63, 76, 46.0f, clkTilted);
    assert(clkTilted.center.x != clk0.center.x || clkTilted.center.y != clk0.center.y);

    // 4. 3D wireframe Earth projection: sorted back-to-front & within 126x148 sprite bounds.
    ProjectedEarth3D earth{};
    projectEarth3D(45.0f, 12.0f, -18.0f, 10.0f, 0.2f, -0.2f, 63, 76, 44.0f, earth);
    // 5*16 lat + 6*16 lon + 2 polar = 178 segments
    assert(earth.count == 178);
    for (size_t i = 1; i < earth.count; ++i) {
        assert(earth.segments[i - 1].depth <= earth.segments[i].depth + 1e-5f);
    }
    for (size_t i = 0; i < earth.count; ++i) {
        assert(earth.segments[i].a.x >= 0 && earth.segments[i].a.x < 126);
        assert(earth.segments[i].a.y >= 0 && earth.segments[i].a.y < 148);
        assert(earth.segments[i].b.x >= 0 && earth.segments[i].b.x < 126);
        assert(earth.segments[i].b.y >= 0 && earth.segments[i].b.y < 148);
    }

    // 5. Flat 2D mechanical stopwatch dial hand positions.
    StopwatchDial2D sw0{}, sw15{}, sw30{};
    computeStopwatchDial2D(0, 63, 82, 46, sw0);
    assert(sw0.secTip.x == 63 && sw0.secTip.y < 82);  // 12 o'clock
    computeStopwatchDial2D(15000, 63, 82, 46, sw15);
    assert(sw15.secTip.x > 63 && sw15.secTip.y == 82);  // 3 o'clock
    computeStopwatchDial2D(30000, 63, 82, 46, sw30);
    assert(sw30.secTip.x == 63 && sw30.secTip.y > 82);  // 6 o'clock

    std::printf("Clock visuals C++ host tests passed!\n");
    return 0;
}
