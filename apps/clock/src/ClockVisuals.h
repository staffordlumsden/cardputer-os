#pragma once

#include <cstddef>
#include <cstdint>

namespace cardputer_os {
namespace clock_app {

static constexpr int kTimerTotalBlocks = 50;
static constexpr int kTimerBlockCols = 10;
static constexpr int kTimerBlockRows = 5;

struct ClockImuState {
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

// Brightness roles mapped to the 4-bit PHOSPHOR/83 sprite palette.
enum class WireTone : uint8_t {
    Grid = 1,
    Dim = 2,
    Mid = 3,
    Main = 4,
    Peak = 5,
};

struct WireSegment {
    Point2i a{};
    Point2i b{};
    float depth = 0.0f;
    WireTone tone = WireTone::Main;
};

// 16 front bezel + 16 back bezel + 8 depth struts + 12 ticks + 3 hands = 55 max.
static constexpr size_t kMaxClock3DSegments = 64;

struct ProjectedClock3D {
    WireSegment segments[kMaxClock3DSegments]{};
    size_t count = 0;
    Point2i center{};
};

// 5 latitude rings x 16 segs (80) + 6 meridians x 16 segs (96) + 2 polar axis = 178 max.
static constexpr size_t kMaxEarth3DSegments = 192;

struct ProjectedEarth3D {
    WireSegment segments[kMaxEarth3DSegments]{};
    size_t count = 0;
};

struct StopwatchDial2D {
    Point2i center{};
    Point2i secTip{};
    Point2i secTail{};
    Point2i subCenter{};
    Point2i minTip{};
    int16_t radius = 44;
    int16_t subRadius = 13;
};

void updateClockImu(ClockImuState& st,
                    float ax,
                    float ay,
                    float az,
                    float gx,
                    float gy,
                    float gz,
                    float dtSec);

void resetClockImuYaw(ClockImuState& st);

// Projects a 3D wireframe analogue clock (front & back rims, depth struts,
// 12 radial hour ticks, and live hour/minute/second hands) rotated by IMU.
void projectAnalogueClock3D(int hour,
                            int minute,
                            int second,
                            float pitchDeg,
                            float rollDeg,
                            float yawDeg,
                            float swayX,
                            float swayY,
                            int cx,
                            int cy,
                            float scale,
                            ProjectedClock3D& out);

// Projects a 3D wireframe Earth globe (latitude parallels, longitude meridians,
// and polar axis) combining gentle planetary spin with live IMU orientation.
void projectEarth3D(float spinDeg,
                    float pitchDeg,
                    float rollDeg,
                    float yawDeg,
                    float swayX,
                    float swayY,
                    int cx,
                    int cy,
                    float scale,
                    ProjectedEarth3D& out);

// Computes flat 2D mechanical stopwatch dial hand endpoints (seconds + minutes sub-dial).
void computeStopwatchDial2D(uint64_t elapsedMs,
                            int cx,
                            int cy,
                            int radius,
                            StopwatchDial2D& out);

// Computes how many of the 50 countdown blocks should be filled (0..50).
int computeTimerFilledBlocks(uint64_t remainingMs, uint64_t totalMs);

}  // namespace clock_app
}  // namespace cardputer_os
