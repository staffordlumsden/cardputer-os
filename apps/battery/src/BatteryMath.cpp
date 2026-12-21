#include "BatteryMath.h"

#include <algorithm>
#include <cmath>

namespace cardputer_os {
namespace battery_app {

namespace {

constexpr float kPi = 3.14159265358979323846f;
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

// Perspective-enhanced 3D projection with gentle isometric base viewing angle
// so the battery reads unmistakably as 3D even when the Cardputer sits flat.
Point2i projectPoint(const Vec3& v, int cx, int cy, float scale, float& outDepth) {
    // Apply fixed camera tilt: azimuth -28 deg around Z, elevation +22 deg around X.
    constexpr float kCamYaw = -28.0f * kDegToRad;
    constexpr float kCamPitch = 22.0f * kDegToRad;

    const float cyaw = std::cos(kCamYaw);
    const float syaw = std::sin(kCamYaw);
    const float vx = v.x * cyaw - v.y * syaw;
    const float vy = v.x * syaw + v.y * cyaw;
    const float vz = v.z;

    const float cp = std::cos(kCamPitch);
    const float sp = std::sin(kCamPitch);
    const float camX = vx;
    const float camY = vy * cp - vz * sp;   // depth axis (into/out of screen)
    const float camZ = vy * sp + vz * cp;   // vertical screen axis (up)

    // Mild perspective divide (camera distance = 5.4 units).
    constexpr float kCamDist = 5.4f;
    const float denom = std::max(1.5f, kCamDist - camY);
    const float persp = kCamDist / denom;

    outDepth = camY;
    Point2i pt;
    pt.x = static_cast<int16_t>(cx + static_cast<int>(std::lround(camX * scale * persp)));
    pt.y = static_cast<int16_t>(cy - static_cast<int>(std::lround(camZ * scale * persp)));
    return pt;
}

void appendBoxEdges(const Vec3 localVerts[8],
                    float pitchRad,
                    float rollRad,
                    float yawRad,
                    int cx,
                    int cy,
                    float scale,
                    WireEdgeKind kind,
                    bool topHighlight,
                    ProjectedBattery3D& out) {
    static constexpr uint8_t kPairs[12][2] = {
        {0, 1}, {1, 2}, {2, 3}, {3, 0},  // bottom face (z-)
        {4, 5}, {5, 6}, {6, 7}, {7, 4},  // top face (z+)
        {0, 4}, {1, 5}, {2, 6}, {3, 7},  // verticals
    };

    Point2i projected[8];
    float depths[8];
    for (int i = 0; i < 8; ++i) {
        const Vec3 rv = rotateXYZ(localVerts[i], pitchRad, rollRad, yawRad);
        projected[i] = projectPoint(rv, cx, cy, scale, depths[i]);
    }

    for (int i = 0; i < 12; ++i) {
        if (out.edgeCount >= kMaxBatteryWireEdges) break;
        const uint8_t ia = kPairs[i][0];
        const uint8_t ib = kPairs[i][1];
        WireEdge& edge = out.edges[out.edgeCount++];
        edge.a = projected[ia];
        edge.b = projected[ib];
        edge.depth = 0.5f * (depths[ia] + depths[ib]);
        edge.kind = kind;
        edge.highlight = topHighlight && (i >= 4 && i <= 7);
    }
}

void makeBoxVerts(float hx, float hy, float zMin, float zMax, Vec3 outVerts[8]) {
    outVerts[0] = Vec3{-hx, -hy, zMin};
    outVerts[1] = Vec3{ hx, -hy, zMin};
    outVerts[2] = Vec3{ hx,  hy, zMin};
    outVerts[3] = Vec3{-hx,  hy, zMin};
    outVerts[4] = Vec3{-hx, -hy, zMax};
    outVerts[5] = Vec3{ hx, -hy, zMax};
    outVerts[6] = Vec3{ hx,  hy, zMax};
    outVerts[7] = Vec3{-hx,  hy, zMax};
}

}  // namespace

uint16_t computeAveragedAdcMv(const uint16_t* samples, size_t count) {
    if (!samples || count == 0) return 0;
    constexpr size_t kMaxScratch = 32;
    const size_t n = std::min(count, kMaxScratch);
    uint16_t sorted[kMaxScratch];
    for (size_t i = 0; i < n; ++i) {
        sorted[i] = samples[i];
    }
    std::sort(sorted, sorted + n);

    const size_t trim = (n >= 6) ? 2u : 0u;
    uint32_t sum = 0;
    const size_t kept = n - 2u * trim;
    for (size_t i = trim; i < n - trim; ++i) {
        sum += sorted[i];
    }
    return static_cast<uint16_t>((sum + kept / 2u) / kept);
}

int32_t computeLinearBatteryPercent(int32_t batteryMv) {
    const int32_t level = static_cast<int32_t>((static_cast<float>(batteryMv - 3300) * 100.0f) /
                                               static_cast<float>(4150 - 3350));
    if (level < 0) return 0;
    if (level >= 100) return 100;
    return level;
}

int32_t computeLipoOcvPercent(int32_t batteryMv) {
    // Standard single-cell Li-Po open-circuit voltage lookup table (mV -> %).
    struct LutPoint {
        int32_t mv;
        int32_t pct;
    };
    static constexpr LutPoint kLut[] = {
        {3300, 0},
        {3500, 5},
        {3600, 10},
        {3680, 20},
        {3740, 30},
        {3790, 40},
        {3830, 50},
        {3870, 60},
        {3920, 70},
        {3980, 80},
        {4060, 90},
        {4150, 96},
        {4200, 100},
    };
    constexpr size_t kCount = sizeof(kLut) / sizeof(kLut[0]);
    if (batteryMv <= kLut[0].mv) return 0;
    if (batteryMv >= kLut[kCount - 1].mv) return 100;

    for (size_t i = 1; i < kCount; ++i) {
        if (batteryMv <= kLut[i].mv) {
            const int32_t mv0 = kLut[i - 1].mv;
            const int32_t mv1 = kLut[i].mv;
            const int32_t p0 = kLut[i - 1].pct;
            const int32_t p1 = kLut[i].pct;
            const int32_t span = mv1 - mv0;
            if (span <= 0) return p1;
            const int32_t num = (batteryMv - mv0) * (p1 - p0) + (span / 2);
            return p0 + num / span;
        }
    }
    return 100;
}

void updateBatteryTelemetry(BatteryTelemetry& telemetry,
                            uint16_t rawPinInstMv,
                            uint16_t rawPinAvgMv,
                            int32_t apiVoltageMv,
                            int32_t apiLevelPct) {
    telemetry.rawPinInstMv = rawPinInstMv;
    telemetry.rawPinAvgMv = rawPinAvgMv;
    telemetry.apiVoltageMv = apiVoltageMv;
    telemetry.avgVoltageMv = static_cast<int32_t>(rawPinAvgMv) * 2;
    telemetry.apiLevelPct = std::max<int32_t>(0, std::min<int32_t>(100, apiLevelPct));

    // Use averaged battery voltage for smooth Li-Po OCV estimate when available.
    const int32_t refMv = (telemetry.avgVoltageMv > 0) ? telemetry.avgVoltageMv : apiVoltageMv;
    telemetry.lipoOcvPct = computeLipoOcvPercent(refMv);

    if (!telemetry.valid || telemetry.sampleCount == 0) {
        telemetry.minVoltageMv = apiVoltageMv;
        telemetry.maxVoltageMv = apiVoltageMv;
    } else {
        if (apiVoltageMv < telemetry.minVoltageMv) telemetry.minVoltageMv = apiVoltageMv;
        if (apiVoltageMv > telemetry.maxVoltageMv) telemetry.maxVoltageMv = apiVoltageMv;
    }
    telemetry.valid = true;
    ++telemetry.sampleCount;
}

void resetTelemetryMinMax(BatteryTelemetry& telemetry) {
    telemetry.minVoltageMv = telemetry.apiVoltageMv;
    telemetry.maxVoltageMv = telemetry.apiVoltageMv;
}

void updateTiltFromImu(ImuTiltState& state,
                       float ax,
                       float ay,
                       float az,
                       float gx,
                       float gy,
                       float gz,
                       float dtSec) {
    if (dtSec < 0.001f) dtSec = 0.001f;
    if (dtSec > 0.25f) dtSec = 0.25f;

    state.ax = ax;
    state.ay = ay;
    state.az = az;
    state.gx = gx;
    state.gy = gy;
    state.gz = gz;

    const float accelRoll =
        std::atan2(-ax, std::sqrt(ay * ay + az * az)) * kRadToDeg;
    const float accelPitch = std::atan2(ay, az) * kRadToDeg;

    const float clampedAx = std::max(-1.0f, std::min(1.0f, ax));
    const float clampedAy = std::max(-1.0f, std::min(1.0f, ay));

    if (!state.initialized) {
        state.pitchDeg = accelPitch;
        state.rollDeg = accelRoll;
        state.yawDeg = 0.0f;
        state.swayX = clampedAx;
        state.swayY = clampedAy;
        state.initialized = true;
        return;
    }

    // Complementary filter: responsive accelerometer gravity vector + smooth gyro tracking.
    constexpr float kAlpha = 0.85f;
    state.pitchDeg = kAlpha * (state.pitchDeg + gx * dtSec) + (1.0f - kAlpha) * accelPitch;
    state.rollDeg = kAlpha * (state.rollDeg + gy * dtSec) + (1.0f - kAlpha) * accelRoll;

    const float gzClean = (std::fabs(gz) < 1.2f) ? 0.0f : gz;
    state.yawDeg += gzClean * dtSec;
    while (state.yawDeg > 180.0f) state.yawDeg -= 360.0f;
    while (state.yawDeg < -180.0f) state.yawDeg += 360.0f;

    // Gentle low-pass sway from accelerometer lateral tilt.
    state.swayX = 0.78f * state.swayX + 0.22f * clampedAx;
    state.swayY = 0.78f * state.swayY + 0.22f * clampedAy;
}

void resetTiltYaw(ImuTiltState& state) {
    state.yawDeg = 0.0f;
}

void projectBattery3D(float pitchDeg,
                      float rollDeg,
                      float yawDeg,
                      float swayX,
                      float swayY,
                      int32_t levelPct,
                      int cx,
                      int cy,
                      float scale,
                      ProjectedBattery3D& out) {
    out.edgeCount = 0;
    out.hasCharge = false;

    const float pRad = pitchDeg * kDegToRad;
    const float rRad = rollDeg * kDegToRad;
    const float yRad = yawDeg * kDegToRad;

    // Slight physical translation with accelerometer tilt so the battery
    // shifts smoothly inside the viewport as you tilt the Cardputer ADV.
    const int shiftedCx = cx + static_cast<int>(std::lround(-swayX * 10.0f));
    const int shiftedCy = cy + static_cast<int>(std::lround(swayY * 8.0f));

    // Floor reference crosshairs underneath the battery (static camera space).
    float dummyDepth = 0.0f;
    out.floorCrossA0 = projectPoint(Vec3{-1.05f, 0.0f, -1.18f}, cx, cy, scale, dummyDepth);
    out.floorCrossA1 = projectPoint(Vec3{ 1.05f, 0.0f, -1.18f}, cx, cy, scale, dummyDepth);
    out.floorCrossB0 = projectPoint(Vec3{ 0.0f, -1.05f, -1.18f}, cx, cy, scale, dummyDepth);
    out.floorCrossB1 = projectPoint(Vec3{ 0.0f,  1.05f, -1.18f}, cx, cy, scale, dummyDepth);

    // 1. Outer classic battery casing (upright rectangular cell).
    constexpr float kBodyHx = 0.56f;
    constexpr float kBodyHy = 0.36f;
    constexpr float kBodyZMin = -0.92f;
    constexpr float kBodyZMax = 0.88f;
    Vec3 bodyVerts[8];
    makeBoxVerts(kBodyHx, kBodyHy, kBodyZMin, kBodyZMax, bodyVerts);
    appendBoxEdges(bodyVerts, pRad, rRad, yRad, shiftedCx, shiftedCy, scale,
                   WireEdgeKind::Body, true, out);

    // 2. Positive terminal cap on top of the battery.
    constexpr float kCapHx = 0.24f;
    constexpr float kCapHy = 0.16f;
    constexpr float kCapZMin = kBodyZMax;
    constexpr float kCapZMax = 1.12f;
    Vec3 capVerts[8];
    makeBoxVerts(kCapHx, kCapHy, kCapZMin, kCapZMax, capVerts);
    appendBoxEdges(capVerts, pRad, rRad, yRad, shiftedCx, shiftedCy, scale,
                   WireEdgeKind::Terminal, true, out);

    // 3. Projected '+' terminal indicator centered above the positive cap.
    const Vec3 plusWorld = rotateXYZ(Vec3{0.0f, 0.0f, kCapZMax + 0.16f}, pRad, rRad, yRad);
    out.plusCenter = projectPoint(plusWorld, shiftedCx, shiftedCy, scale, dummyDepth);

    // 4. Inner 3D charge volume scaled by levelPct (0..100%).
    const int32_t clampedPct = std::max<int32_t>(0, std::min<int32_t>(100, levelPct));
    if (clampedPct > 0) {
        out.hasCharge = true;
        constexpr float kInnerHx = 0.44f;
        constexpr float kInnerHy = 0.25f;
        constexpr float kInnerZMin = -0.80f;
        constexpr float kInnerZSpan = 1.56f;  // up to +0.76
        const float fillZMax = kInnerZMin + std::max(0.08f, kInnerZSpan * (static_cast<float>(clampedPct) / 100.0f));
        Vec3 chargeVerts[8];
        makeBoxVerts(kInnerHx, kInnerHy, kInnerZMin, fillZMax, chargeVerts);
        appendBoxEdges(chargeVerts, pRad, rRad, yRad, shiftedCx, shiftedCy, scale,
                       WireEdgeKind::Charge, true, out);
    }

    // 5. Subtle 25% / 50% / 75% front-side calibration tick lines on the battery casing.
    for (int t = 1; t <= 3 && out.edgeCount + 1 < kMaxBatteryWireEdges; ++t) {
        const float zTick = kBodyZMin + (kBodyZMax - kBodyZMin) * (static_cast<float>(t) * 0.25f);
        const Vec3 pL = rotateXYZ(Vec3{-kBodyHx, kBodyHy, zTick}, pRad, rRad, yRad);
        const Vec3 pR = rotateXYZ(Vec3{-kBodyHx + 0.14f, kBodyHy, zTick}, pRad, rRad, yRad);
        float dL = 0.0f;
        float dR = 0.0f;
        WireEdge& tick = out.edges[out.edgeCount++];
        tick.a = projectPoint(pL, shiftedCx, shiftedCy, scale, dL);
        tick.b = projectPoint(pR, shiftedCx, shiftedCy, scale, dR);
        tick.depth = 0.5f * (dL + dR);
        tick.kind = WireEdgeKind::Tick;
        tick.highlight = false;
    }

    // Painter's algorithm: sort edges back-to-front (smallest camY = farthest away).
    std::sort(out.edges, out.edges + out.edgeCount,
              [](const WireEdge& lhs, const WireEdge& rhs) { return lhs.depth < rhs.depth; });
}

}  // namespace battery_app
}  // namespace cardputer_os
