#pragma once

#include <cstddef>
#include <cstdint>

namespace adv_console_ui {

struct LauncherImuState {
    bool available = false;
    bool initialized = false;
    float ax = 0.0f;
    float ay = 0.0f;
    float az = 1.0f;
    float pitchDeg = 0.0f;
    float rollDeg = 0.0f;
    float yawDeg = 0.0f;
    float swayX = 0.0f;
    float swayY = 0.0f;
};

struct Point2i {
    int16_t x = 0;
    int16_t y = 0;
};

// Matches 4-bit palette indices in the Orange PHOSPHOR/83 standby sprite.
enum class ModelTone : uint8_t {
    Grid = 1,
    Dim = 2,
    Mid = 3,
    Main = 4,
    Peak = 5,
};

struct ModelSegment {
    Point2i a{};
    Point2i b{};
    float depth = 0.0f;
    ModelTone tone = ModelTone::Main;
};

static constexpr size_t kMaxCardputerSegments = 192;

struct ProjectedCardputer3D {
    ModelSegment segments[kMaxCardputerSegments]{};
    size_t count = 0;
};

void updateLauncherImu(LauncherImuState& st,
                       float ax,
                       float ay,
                       float az,
                       float gx,
                       float gy,
                       float gz,
                       float dtSec);

void resetLauncherImuYaw(LauncherImuState& st);

// Projects a recognisable 3D wireframe of the M5Stack Cardputer ADV:
// stepped two-tier chassis, 4x14 miniature keyboard, recessed 1.14" internal
// display, ADV badge, exposed Stamp S3A module, USB-C port, audio jack,
// rear EXT header and microSD slot.
void projectCardputerAdv3D(float pitchDeg,
                           float rollDeg,
                           float yawDeg,
                           float swayX,
                           float swayY,
                           int cx,
                           int cy,
                           float scale,
                           ProjectedCardputer3D& out);

}  // namespace adv_console_ui
