#include <cassert>
#include <cmath>
#include <cstdio>

#include "CardputerModel3D.h"

using namespace adv_console_ui;

int main() {
    // 1. IMU complementary filter tracks pitch, roll, yaw and resets yaw cleanly.
    LauncherImuState imu{};
    updateLauncherImu(imu, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.033f);
    assert(imu.initialized);
    assert(std::fabs(imu.pitchDeg) < 0.5f && std::fabs(imu.rollDeg) < 0.5f);

    for (int i = 0; i < 40; ++i) {
        updateLauncherImu(imu, -0.5f, 0.5f, 0.707f, 0.0f, 0.0f, 25.0f, 0.033f);
    }
    assert(imu.pitchDeg > 15.0f && imu.rollDeg > 15.0f && std::fabs(imu.yawDeg) > 5.0f);
    resetLauncherImuYaw(imu);
    assert(std::fabs(imu.yawDeg) < 0.001f);

    // 2. Resting 3D Cardputer ADV wireframe stays inside 310x200 standby sprite
    // and is strictly depth-sorted back-to-front.
    ProjectedCardputer3D rest{};
    projectCardputerAdv3D(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 166, 110, 68.0f, rest);
    // Stepped body + ADV badge + screen + Stamp S3A + 56 keys + USB-C/jack/EXT/SD > 130 segs
    assert(rest.count >= 130 && rest.count <= kMaxCardputerSegments);
    for (size_t i = 1; i < rest.count; ++i) {
        assert(rest.segments[i - 1].depth <= rest.segments[i].depth + 1e-5f);
    }
    for (size_t i = 0; i < rest.count; ++i) {
        assert(rest.segments[i].a.x >= 0 && rest.segments[i].a.x < 310);
        assert(rest.segments[i].a.y >= 0 && rest.segments[i].a.y < 200);
        assert(rest.segments[i].b.x >= 0 && rest.segments[i].b.x < 310);
        assert(rest.segments[i].b.y >= 0 && rest.segments[i].b.y < 200);
    }

    // 3. Tilting changes projected coordinates cleanly.
    ProjectedCardputer3D tilted{};
    projectCardputerAdv3D(25.0f, -30.0f, 20.0f, 0.4f, -0.3f, 166, 110, 68.0f, tilted);
    assert(tilted.count == rest.count);
    bool moved = false;
    for (size_t i = 0; i < rest.count; ++i) {
        if (tilted.segments[i].a.x != rest.segments[i].a.x ||
            tilted.segments[i].a.y != rest.segments[i].a.y) {
            moved = true;
            break;
        }
    }
    assert(moved);

    std::printf("Cardputer ADV 3D model C++ host tests passed!\n");
    return 0;
}
