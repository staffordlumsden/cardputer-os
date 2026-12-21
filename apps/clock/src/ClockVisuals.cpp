#include "ClockVisuals.h"

#include <algorithm>
#include <cmath>

namespace cardputer_os {
namespace clock_app {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 2.0f * kPi;
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kRadToDeg = 180.0f / kPi;

struct Vec3 {
    float x;
    float y;
    float z;
};

Vec3 rotateXYZ(const Vec3& v, float pitchRad, float rollRad, float yawRad) {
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

// Mild perspective projection with subtle 3/4 camera angle so objects read as 3D at rest.
// Model space convention: X = right, Y = up, Z = forward (toward viewer).
Point2i project3D(const Vec3& v, int cx, int cy, float scale, float& outDepth) {
    // Slight static viewing angle (-16 deg yaw around Y, +14 deg pitch around X).
    constexpr float kCamYaw = -16.0f * kDegToRad;
    constexpr float kCamPitch = 14.0f * kDegToRad;

    const float cyaw = std::cos(kCamYaw);
    const float syaw = std::sin(kCamYaw);
    const float x1 = v.x * cyaw + v.z * syaw;
    const float z1 = -v.x * syaw + v.z * cyaw;
    const float y1 = v.y;

    const float cp = std::cos(kCamPitch);
    const float sp = std::sin(kCamPitch);
    const float camX = x1;
    const float camY = y1 * cp - z1 * sp;
    const float camZ = y1 * sp + z1 * cp;  // positive = closer to viewer

    constexpr float kCamDist = 4.8f;
    const float denom = std::max(1.5f, kCamDist - camZ);
    const float persp = kCamDist / denom;

    outDepth = camZ;
    Point2i pt;
    pt.x = static_cast<int16_t>(cx + static_cast<int>(std::lround(camX * scale * persp)));
    pt.y = static_cast<int16_t>(cy - static_cast<int>(std::lround(camY * scale * persp)));
    return pt;
}

void pushSeg(WireSegment* arr,
             size_t& count,
             size_t cap,
             const Point2i& a,
             const Point2i& b,
             float depth,
             WireTone tone) {
    if (count >= cap) return;
    WireSegment& seg = arr[count++];
    seg.a = a;
    seg.b = b;
    seg.depth = depth;
    seg.tone = tone;
}

}  // namespace

void updateClockImu(ClockImuState& st,
                    float ax,
                    float ay,
                    float az,
                    float gx,
                    float gy,
                    float gz,
                    float dtSec) {
    if (dtSec < 0.001f) dtSec = 0.001f;
    if (dtSec > 0.25f) dtSec = 0.25f;

    st.ax = ax;
    st.ay = ay;
    st.az = az;

    const float accelRoll =
        std::atan2(-ax, std::sqrt(ay * ay + az * az)) * kRadToDeg;
    const float accelPitch = std::atan2(ay, az) * kRadToDeg;
    const float clampedAx = std::max(-1.0f, std::min(1.0f, ax));
    const float clampedAy = std::max(-1.0f, std::min(1.0f, ay));

    if (!st.initialized) {
        st.pitchDeg = accelPitch;
        st.rollDeg = accelRoll;
        st.yawDeg = 0.0f;
        st.swayX = clampedAx;
        st.swayY = clampedAy;
        st.initialized = true;
        return;
    }

    constexpr float kAlpha = 0.85f;
    st.pitchDeg = kAlpha * (st.pitchDeg + gx * dtSec) + (1.0f - kAlpha) * accelPitch;
    st.rollDeg = kAlpha * (st.rollDeg + gy * dtSec) + (1.0f - kAlpha) * accelRoll;

    const float gzClean = (std::fabs(gz) < 1.2f) ? 0.0f : gz;
    st.yawDeg += gzClean * dtSec;
    while (st.yawDeg > 180.0f) st.yawDeg -= 360.0f;
    while (st.yawDeg < -180.0f) st.yawDeg += 360.0f;

    st.swayX = 0.78f * st.swayX + 0.22f * clampedAx;
    st.swayY = 0.78f * st.swayY + 0.22f * clampedAy;
}

void resetClockImuYaw(ClockImuState& st) {
    st.yawDeg = 0.0f;
}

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
                            ProjectedClock3D& out) {
    out.count = 0;

    // Clamp tilt gently so the clock face stays readable while responding freely to motion.
    const float pRad = std::max(-65.0f, std::min(65.0f, pitchDeg)) * kDegToRad;
    const float rRad = std::max(-65.0f, std::min(65.0f, rollDeg)) * kDegToRad;
    const float yRad = yawDeg * kDegToRad;

    const int scx = cx + static_cast<int>(std::lround(-swayX * 7.0f));
    const int scy = cy + static_cast<int>(std::lround(swayY * 6.0f));

    constexpr int kRimSteps = 16;
    constexpr float kRadius = 0.96f;
    constexpr float kFrontZ = 0.18f;
    constexpr float kBackZ = -0.18f;

    Point2i frontRim[kRimSteps];
    float frontDepth[kRimSteps];
    Point2i backRim[kRimSteps];
    float backDepth[kRimSteps];

    for (int i = 0; i < kRimSteps; ++i) {
        const float ang = (kTwoPi * static_cast<float>(i)) / static_cast<float>(kRimSteps);
        const float x = kRadius * std::sin(ang);
        const float y = kRadius * std::cos(ang);
        frontRim[i] = project3D(rotateXYZ(Vec3{x, y, kFrontZ}, pRad, rRad, yRad),
                                scx, scy, scale, frontDepth[i]);
        backRim[i] = project3D(rotateXYZ(Vec3{x, y, kBackZ}, pRad, rRad, yRad),
                               scx, scy, scale, backDepth[i]);
    }

    // Back rim, depth struts, and front rim.
    for (int i = 0; i < kRimSteps; ++i) {
        const int next = (i + 1) % kRimSteps;
        pushSeg(out.segments, out.count, kMaxClock3DSegments,
                backRim[i], backRim[next],
                0.5f * (backDepth[i] + backDepth[next]), WireTone::Dim);
        pushSeg(out.segments, out.count, kMaxClock3DSegments,
                frontRim[i], frontRim[next],
                0.5f * (frontDepth[i] + frontDepth[next]), WireTone::Main);
        if ((i & 1) == 0) {
            pushSeg(out.segments, out.count, kMaxClock3DSegments,
                    backRim[i], frontRim[i],
                    0.5f * (backDepth[i] + frontDepth[i]), WireTone::Mid);
        }
    }

    // 12 hour markers on the front dial face.
    for (int h = 0; h < 12; ++h) {
        const float ang = (kTwoPi * static_cast<float>(h)) / 12.0f;
        const bool major = (h % 3 == 0);
        const float rIn = major ? 0.72f : 0.82f;
        const float rOut = 0.92f;
        float d0 = 0.0f, d1 = 0.0f;
        const Point2i p0 = project3D(
            rotateXYZ(Vec3{rIn * std::sin(ang), rIn * std::cos(ang), kFrontZ}, pRad, rRad, yRad),
            scx, scy, scale, d0);
        const Point2i p1 = project3D(
            rotateXYZ(Vec3{rOut * std::sin(ang), rOut * std::cos(ang), kFrontZ}, pRad, rRad, yRad),
            scx, scy, scale, d1);
        pushSeg(out.segments, out.count, kMaxClock3DSegments,
                p0, p1, 0.5f * (d0 + d1) + 0.02f, major ? WireTone::Peak : WireTone::Mid);
    }

    // Center hub + Hour, Minute, Second hands raised slightly above dial face.
    const int h12 = ((hour % 12) + 12) % 12;
    const int m60 = ((minute % 60) + 60) % 60;
    const int s60 = ((second % 60) + 60) % 60;

    const float secAng = (kTwoPi * static_cast<float>(s60)) / 60.0f;
    const float minAng = (kTwoPi * (static_cast<float>(m60) + static_cast<float>(s60) / 60.0f)) / 60.0f;
    const float hrAng = (kTwoPi * (static_cast<float>(h12) + static_cast<float>(m60) / 60.0f)) / 12.0f;

    float dc = 0.0f;
    out.center = project3D(rotateXYZ(Vec3{0.0f, 0.0f, kFrontZ + 0.05f}, pRad, rRad, yRad),
                           scx, scy, scale, dc);

    auto addHand = [&](float ang, float len, float zLift, WireTone tone) {
        float d0 = 0.0f, d1 = 0.0f;
        const Point2i p0 = project3D(
            rotateXYZ(Vec3{0.0f, 0.0f, zLift}, pRad, rRad, yRad), scx, scy, scale, d0);
        const Point2i p1 = project3D(
            rotateXYZ(Vec3{len * std::sin(ang), len * std::cos(ang), zLift}, pRad, rRad, yRad),
            scx, scy, scale, d1);
        pushSeg(out.segments, out.count, kMaxClock3DSegments,
                p0, p1, 0.5f * (d0 + d1) + 0.08f, tone);
    };

    addHand(hrAng, 0.48f, kFrontZ + 0.04f, WireTone::Peak);
    addHand(minAng, 0.72f, kFrontZ + 0.07f, WireTone::Peak);
    addHand(secAng, 0.82f, kFrontZ + 0.10f, WireTone::Main);

    std::sort(out.segments, out.segments + out.count,
              [](const WireSegment& a, const WireSegment& b) { return a.depth < b.depth; });
}

void projectEarth3D(float spinDeg,
                    float pitchDeg,
                    float rollDeg,
                    float yawDeg,
                    float swayX,
                    float swayY,
                    int cx,
                    int cy,
                    float scale,
                    ProjectedEarth3D& out) {
    out.count = 0;

    // Slight axial tilt (23.4 deg obliquity) combined with live accelerometer orientation.
    const float pRad = std::max(-70.0f, std::min(70.0f, pitchDeg)) * kDegToRad;
    const float rRad = std::max(-70.0f, std::min(70.0f, rollDeg)) * kDegToRad;
    const float yRad = yawDeg * kDegToRad;
    const float spinRad = spinDeg * kDegToRad;
    const float cosSpin = std::cos(spinRad);
    const float sinSpin = std::sin(spinRad);

    const int scx = cx + static_cast<int>(std::lround(-swayX * 7.0f));
    const int scy = cy + static_cast<int>(std::lround(swayY * 6.0f));

    auto transformGlobe = [&](const Vec3& local) -> Vec3 {
        // Spin around planetary Y axis first, then apply IMU Euler rotation.
        const Vec3 spun{
            local.x * cosSpin + local.z * sinSpin,
            local.y,
            -local.x * sinSpin + local.z * cosSpin,
        };
        return rotateXYZ(spun, pRad, rRad, yRad);
    };

    // 1. Five latitude parallels (-60, -30, 0 Equator, +30, +60 deg).
    static constexpr float kLatDegs[5] = {-60.0f, -30.0f, 0.0f, 30.0f, 60.0f};
    constexpr int kLonSteps = 16;
    for (int li = 0; li < 5; ++li) {
        const float latRad = kLatDegs[li] * kDegToRad;
        const float ringR = std::cos(latRad);
        const float y = std::sin(latRad);
        const bool isEquator = (li == 2);

        Point2i pts[kLonSteps];
        float depths[kLonSteps];
        for (int s = 0; s < kLonSteps; ++s) {
            const float lon = (kTwoPi * static_cast<float>(s)) / static_cast<float>(kLonSteps);
            const Vec3 v = transformGlobe(Vec3{ringR * std::sin(lon), y, ringR * std::cos(lon)});
            pts[s] = project3D(v, scx, scy, scale, depths[s]);
        }
        for (int s = 0; s < kLonSteps; ++s) {
            const int next = (s + 1) % kLonSteps;
            const float avgD = 0.5f * (depths[s] + depths[next]);
            const WireTone tone = isEquator
                                      ? (avgD >= 0.0f ? WireTone::Peak : WireTone::Dim)
                                      : (avgD >= 0.0f ? WireTone::Main : WireTone::Grid);
            pushSeg(out.segments, out.count, kMaxEarth3DSegments,
                    pts[s], pts[next], avgD, tone);
        }
    }

    // 2. Six full longitude meridian great-circles (every 30 deg -> 12 half-meridians).
    constexpr int kMeridians = 6;
    constexpr int kMerSteps = 16;
    for (int m = 0; m < kMeridians; ++m) {
        const float lonRad = (kPi * static_cast<float>(m)) / static_cast<float>(kMeridians);
        const float sinLon = std::sin(lonRad);
        const float cosLon = std::cos(lonRad);
        const bool isPrime = (m == 0);

        Point2i pts[kMerSteps];
        float depths[kMerSteps];
        for (int s = 0; s < kMerSteps; ++s) {
            const float theta = (kTwoPi * static_cast<float>(s)) / static_cast<float>(kMerSteps);
            const float r = std::sin(theta);
            const float y = std::cos(theta);
            const Vec3 v = transformGlobe(Vec3{r * sinLon, y, r * cosLon});
            pts[s] = project3D(v, scx, scy, scale, depths[s]);
        }
        for (int s = 0; s < kMerSteps; ++s) {
            const int next = (s + 1) % kMerSteps;
            const float avgD = 0.5f * (depths[s] + depths[next]);
            const WireTone tone = isPrime
                                      ? (avgD >= 0.0f ? WireTone::Peak : WireTone::Dim)
                                      : (avgD >= 0.0f ? WireTone::Mid : WireTone::Grid);
            pushSeg(out.segments, out.count, kMaxEarth3DSegments,
                    pts[s], pts[next], avgD, tone);
        }
    }

    // 3. Polar axis ticks extending slightly past North and South poles.
    float dN0 = 0.0f, dN1 = 0.0f, dS0 = 0.0f, dS1 = 0.0f;
    const Point2i pN0 = project3D(transformGlobe(Vec3{0.0f, 0.96f, 0.0f}), scx, scy, scale, dN0);
    const Point2i pN1 = project3D(transformGlobe(Vec3{0.0f, 1.18f, 0.0f}), scx, scy, scale, dN1);
    const Point2i pS0 = project3D(transformGlobe(Vec3{0.0f, -0.96f, 0.0f}), scx, scy, scale, dS0);
    const Point2i pS1 = project3D(transformGlobe(Vec3{0.0f, -1.18f, 0.0f}), scx, scy, scale, dS1);
    pushSeg(out.segments, out.count, kMaxEarth3DSegments, pN0, pN1, 0.5f * (dN0 + dN1), WireTone::Peak);
    pushSeg(out.segments, out.count, kMaxEarth3DSegments, pS0, pS1, 0.5f * (dS0 + dS1), WireTone::Mid);

    std::sort(out.segments, out.segments + out.count,
              [](const WireSegment& a, const WireSegment& b) { return a.depth < b.depth; });
}

void computeStopwatchDial2D(uint64_t elapsedMs,
                            int cx,
                            int cy,
                            int radius,
                            StopwatchDial2D& out) {
    out.center.x = static_cast<int16_t>(cx);
    out.center.y = static_cast<int16_t>(cy);
    out.radius = static_cast<int16_t>(radius);
    out.subRadius = static_cast<int16_t>(std::max(8, radius * 3 / 10));
    out.subCenter.x = static_cast<int16_t>(cx);
    out.subCenter.y = static_cast<int16_t>(cy - radius * 2 / 5);

    // Smooth continuous sweep for seconds hand (60s per full revolution).
    const float secFrac = static_cast<float>(elapsedMs % 60000ULL) / 60000.0f;
    const float secAng = secFrac * kTwoPi;
    const float secLen = static_cast<float>(radius) * 0.80f;
    const float tailLen = static_cast<float>(radius) * 0.22f;

    out.secTip.x = static_cast<int16_t>(cx + static_cast<int>(std::lround(secLen * std::sin(secAng))));
    out.secTip.y = static_cast<int16_t>(cy - static_cast<int>(std::lround(secLen * std::cos(secAng))));
    out.secTail.x = static_cast<int16_t>(cx - static_cast<int>(std::lround(tailLen * std::sin(secAng))));
    out.secTail.y = static_cast<int16_t>(cy + static_cast<int>(std::lround(tailLen * std::cos(secAng))));

    // Sub-dial tracks minutes (30-minute chronometer sub-dial, smooth sweep).
    const float minFrac = static_cast<float>(elapsedMs % (30ULL * 60000ULL)) / (30.0f * 60000.0f);
    const float minAng = minFrac * kTwoPi;
    const float minLen = static_cast<float>(out.subRadius) * 0.76f;
    out.minTip.x = static_cast<int16_t>(
        out.subCenter.x + static_cast<int>(std::lround(minLen * std::sin(minAng))));
    out.minTip.y = static_cast<int16_t>(
        out.subCenter.y - static_cast<int>(std::lround(minLen * std::cos(minAng))));
}

int computeTimerFilledBlocks(uint64_t remainingMs, uint64_t totalMs) {
    if (totalMs == 0ULL || remainingMs == 0ULL) {
        return 0;
    }
    if (remainingMs >= totalMs) {
        return kTimerTotalBlocks;
    }
    // Ceiling division keeps 1 block lit until remainingMs reaches 0.
    const uint64_t blocks =
        (remainingMs * static_cast<uint64_t>(kTimerTotalBlocks) + totalMs - 1ULL) / totalMs;
    if (blocks > static_cast<uint64_t>(kTimerTotalBlocks)) {
        return kTimerTotalBlocks;
    }
    return static_cast<int>(blocks);
}

}  // namespace clock_app
}  // namespace cardputer_os
