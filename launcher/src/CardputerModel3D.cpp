#include "CardputerModel3D.h"

#include <algorithm>
#include <cmath>

namespace adv_console_ui {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kRadToDeg = 180.0f / kPi;

struct Vec3 {
    float x;
    float y;
    float z;
};

// Local coordinates of Cardputer ADV:
//   X: left (-1.25) -> right (+1.25)
//   Y: front keyboard edge (-0.78) -> rear EXT edge (+0.78)
//   Z: bottom base (-0.34) -> raised top deck (+0.30)
Vec3 rotateEuler(const Vec3& v, float pitchRad, float rollRad, float yawRad) {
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

// Resting 3/4 isometric-perspective view matching the iconic Cardputer ADV product angle.
Point2i projectPoint(const Vec3& v, int cx, int cy, float scale, float& outDepth) {
    // Azimuth -26 deg around Z, elevation 36 deg above horizontal.
    constexpr float kCamAz = -26.0f * kDegToRad;
    constexpr float kCamEl = 36.0f * kDegToRad;

    const float caz = std::cos(kCamAz);
    const float saz = std::sin(kCamAz);
    const float x1 = v.x * caz - v.y * saz;
    const float y1 = v.x * saz + v.y * caz;
    const float z1 = v.z;

    const float cel = std::cos(kCamEl);
    const float sel = std::sin(kCamEl);
    // Screen X = x1; Screen Y(up) = y1*sin(el) + z1*cos(el); Depth(toward camera) = -y1*cos(el) + z1*sin(el)
    const float screenX = x1;
    const float screenY = y1 * sel + z1 * cel;
    const float depth = -y1 * cel + z1 * sel;

    constexpr float kCamDist = 6.2f;
    const float denom = std::max(1.8f, kCamDist - depth);
    const float persp = kCamDist / denom;

    outDepth = depth;
    Point2i pt;
    pt.x = static_cast<int16_t>(cx + static_cast<int>(std::lround(screenX * scale * persp)));
    pt.y = static_cast<int16_t>(cy - static_cast<int>(std::lround(screenY * scale * persp)));
    return pt;
}

struct Projector {
    float pRad;
    float rRad;
    float yRad;
    int cx;
    int cy;
    float scale;
    ProjectedCardputer3D* out;

    void seg(const Vec3& a, const Vec3& b, ModelTone tone, float depthBias = 0.0f) const {
        if (out->count >= kMaxCardputerSegments) return;
        float da = 0.0f;
        float db = 0.0f;
        const Point2i pa = projectPoint(rotateEuler(a, pRad, rRad, yRad), cx, cy, scale, da);
        const Point2i pb = projectPoint(rotateEuler(b, pRad, rRad, yRad), cx, cy, scale, db);
        ModelSegment& s = out->segments[out->count++];
        s.a = pa;
        s.b = pb;
        s.depth = 0.5f * (da + db) + depthBias;
        s.tone = tone;
    }

    void rectXY(float x0, float y0, float x1, float y1, float z,
                ModelTone tone, float depthBias = 0.02f) const {
        seg(Vec3{x0, y0, z}, Vec3{x1, y0, z}, tone, depthBias);
        seg(Vec3{x1, y0, z}, Vec3{x1, y1, z}, tone, depthBias);
        seg(Vec3{x1, y1, z}, Vec3{x0, y1, z}, tone, depthBias);
        seg(Vec3{x0, y1, z}, Vec3{x0, y0, z}, tone, depthBias);
    }

    void rectYZ(float x, float y0, float z0, float y1, float z1,
                ModelTone tone, float depthBias = 0.02f) const {
        seg(Vec3{x, y0, z0}, Vec3{x, y1, z0}, tone, depthBias);
        seg(Vec3{x, y1, z0}, Vec3{x, y1, z1}, tone, depthBias);
        seg(Vec3{x, y1, z1}, Vec3{x, y0, z1}, tone, depthBias);
        seg(Vec3{x, y0, z1}, Vec3{x, y0, z0}, tone, depthBias);
    }

    void rectXZ(float x0, float z0, float x1, float z1, float y,
                ModelTone tone, float depthBias = 0.02f) const {
        seg(Vec3{x0, y, z0}, Vec3{x1, y, z0}, tone, depthBias);
        seg(Vec3{x1, y, z0}, Vec3{x1, y, z1}, tone, depthBias);
        seg(Vec3{x1, y, z1}, Vec3{x0, y, z1}, tone, depthBias);
        seg(Vec3{x0, y, z1}, Vec3{x0, y, z0}, tone, depthBias);
    }

    void box(float x0, float y0, float z0, float x1, float y1, float z1,
             ModelTone bottomTone, ModelTone sideTone, ModelTone topTone) const {
        rectXY(x0, y0, x1, y1, z0, bottomTone, 0.0f);
        rectXY(x0, y0, x1, y1, z1, topTone, 0.01f);
        seg(Vec3{x0, y0, z0}, Vec3{x0, y0, z1}, sideTone);
        seg(Vec3{x1, y0, z0}, Vec3{x1, y0, z1}, sideTone);
        seg(Vec3{x1, y1, z0}, Vec3{x1, y1, z1}, sideTone);
        seg(Vec3{x0, y1, z0}, Vec3{x0, y1, z1}, sideTone);
    }
};

}  // namespace

void updateLauncherImu(LauncherImuState& st,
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

void resetLauncherImuYaw(LauncherImuState& st) {
    st.yawDeg = 0.0f;
}

void projectCardputerAdv3D(float pitchDeg,
                           float rollDeg,
                           float yawDeg,
                           float swayX,
                           float swayY,
                           int cx,
                           int cy,
                           float scale,
                           ProjectedCardputer3D& out) {
    out.count = 0;

    const float pRad = std::max(-70.0f, std::min(70.0f, pitchDeg)) * kDegToRad;
    const float rRad = std::max(-70.0f, std::min(70.0f, rollDeg)) * kDegToRad;
    const float yRad = yawDeg * kDegToRad;

    const int scx = cx + static_cast<int>(std::lround(-swayX * 10.0f));
    const int scy = cy + static_cast<int>(std::lround(swayY * 8.0f));

    Projector proj{pRad, rRad, yRad, scx, scy, scale, &out};

    // Proportions matching M5Stack Cardputer ADV (~84 x 54 x 20 mm):
    constexpr float kHx = 1.26f;
    constexpr float kHy = 0.80f;
    constexpr float kZBot = -0.34f;
    constexpr float kZSeam = -0.06f;  // dark lower battery base / light upper housing seam
    constexpr float kZKb = 0.14f;     // front keyboard deck top surface
    constexpr float kZTop = 0.28f;    // raised rear screen / ADV / Stamp S3A step
    constexpr float kYStep = 0.18f;   // step line separating keyboard deck from top ridge

    // 1. Lower dark-grey battery base shell.
    proj.box(-kHx, -kHy, kZBot, kHx, kHy, kZSeam,
             ModelTone::Dim, ModelTone::Dim, ModelTone::Mid);

    // 2. Light-grey upper keyboard deck shell (front section + seam walls).
    proj.rectXY(-kHx, -kHy, kHx, kYStep, kZKb, ModelTone::Main, 0.02f);
    proj.seg(Vec3{-kHx, -kHy, kZSeam}, Vec3{-kHx, -kHy, kZKb}, ModelTone::Main);
    proj.seg(Vec3{ kHx, -kHy, kZSeam}, Vec3{ kHx, -kHy, kZKb}, ModelTone::Main);
    proj.seg(Vec3{-kHx, kYStep, kZSeam}, Vec3{-kHx, kYStep, kZKb}, ModelTone::Mid);
    proj.seg(Vec3{ kHx, kYStep, kZSeam}, Vec3{ kHx, kYStep, kZKb}, ModelTone::Mid);

    // 3. Raised rear top-deck step (houses ADV badge, 1.14" screen & Stamp S3A).
    proj.rectXY(-kHx, kYStep, kHx, kHy, kZTop, ModelTone::Peak, 0.03f);
    proj.seg(Vec3{-kHx, kYStep, kZKb}, Vec3{-kHx, kYStep, kZTop}, ModelTone::Main, 0.02f);
    proj.seg(Vec3{ kHx, kYStep, kZKb}, Vec3{ kHx, kYStep, kZTop}, ModelTone::Main, 0.02f);
    proj.seg(Vec3{-kHx, kHy, kZSeam}, Vec3{-kHx, kHy, kZTop}, ModelTone::Mid);
    proj.seg(Vec3{ kHx, kHy, kZSeam}, Vec3{ kHx, kHy, kZTop}, ModelTone::Mid);

    // 4. Left top-deck "ADV" badge panel + crisp vector "ADV" strokes.
    proj.rectXY(-1.18f, 0.26f, -0.66f, 0.72f, kZTop, ModelTone::Mid, 0.04f);
    // 'A'
    proj.seg(Vec3{-1.12f, 0.36f, kZTop}, Vec3{-1.06f, 0.62f, kZTop}, ModelTone::Peak, 0.05f);
    proj.seg(Vec3{-1.06f, 0.62f, kZTop}, Vec3{-1.00f, 0.36f, kZTop}, ModelTone::Peak, 0.05f);
    proj.seg(Vec3{-1.10f, 0.45f, kZTop}, Vec3{-1.02f, 0.45f, kZTop}, ModelTone::Peak, 0.05f);
    // 'D'
    proj.seg(Vec3{-0.95f, 0.36f, kZTop}, Vec3{-0.95f, 0.62f, kZTop}, ModelTone::Peak, 0.05f);
    proj.seg(Vec3{-0.95f, 0.62f, kZTop}, Vec3{-0.86f, 0.56f, kZTop}, ModelTone::Peak, 0.05f);
    proj.seg(Vec3{-0.86f, 0.56f, kZTop}, Vec3{-0.86f, 0.42f, kZTop}, ModelTone::Peak, 0.05f);
    proj.seg(Vec3{-0.86f, 0.42f, kZTop}, Vec3{-0.95f, 0.36f, kZTop}, ModelTone::Peak, 0.05f);
    // 'V'
    proj.seg(Vec3{-0.81f, 0.62f, kZTop}, Vec3{-0.75f, 0.36f, kZTop}, ModelTone::Peak, 0.05f);
    proj.seg(Vec3{-0.75f, 0.36f, kZTop}, Vec3{-0.69f, 0.62f, kZTop}, ModelTone::Peak, 0.05f);

    // 5. Center 1.14" internal LCD bezel + inner active display frame.
    proj.rectXY(-0.56f, 0.25f, 0.24f, 0.73f, kZTop, ModelTone::Peak, 0.04f);
    proj.rectXY(-0.48f, 0.31f, 0.16f, 0.67f, kZTop, ModelTone::Main, 0.05f);
    // Tiny ADV Console header divider inside the miniature internal screen.
    proj.seg(Vec3{-0.48f, 0.56f, kZTop}, Vec3{0.16f, 0.56f, kZTop}, ModelTone::Mid, 0.05f);

    // 6. Right exposed Stamp S3A module bay + inner MCU shield + pin edge ticks.
    constexpr float kZStamp = kZTop + 0.03f;
    proj.rectXY(0.42f, 0.24f, 1.18f, 0.74f, kZStamp, ModelTone::Peak, 0.05f);
    proj.rectXY(0.56f, 0.34f, 1.04f, 0.64f, kZStamp, ModelTone::Main, 0.06f);
    // Castellated pin ticks along bottom & top edges of Stamp S3A.
    for (int p = 0; p < 5; ++p) {
        const float px = 0.50f + static_cast<float>(p) * 0.15f;
        proj.seg(Vec3{px, 0.24f, kZStamp}, Vec3{px, 0.29f, kZStamp}, ModelTone::Mid, 0.05f);
        proj.seg(Vec3{px, 0.69f, kZStamp}, Vec3{px, 0.74f, kZStamp}, ModelTone::Mid, 0.05f);
    }

    // 7. Signature 4 x 14 miniature QWERTY keyboard (56 crisp keycap bars).
    constexpr int kKbRows = 4;
    constexpr int kKbCols = 14;
    for (int r = 0; r < kKbRows; ++r) {
        // Row 0 near screen (y=+0.05), Row 3 near front edge (y=-0.64).
        const float ky = 0.04f - static_cast<float>(r) * 0.22f;
        for (int c = 0; c < kKbCols; ++c) {
            const float kx0 = -1.16f + static_cast<float>(c) * 0.168f;
            const float kx1 = kx0 + 0.112f;
            // Highlight accent keys (Esc, Fn, OK/Enter, Space) in Peak; others Main.
            const bool accent = (r == 0 && c == 0) || (r == 0 && c == 13) ||
                                (r == 2 && c == 0) || (r == 2 && c == 13) ||
                                (r == 3 && c == 13);
            proj.seg(Vec3{kx0, ky, kZKb + 0.02f}, Vec3{kx1, ky, kZKb + 0.02f},
                     accent ? ModelTone::Peak : ModelTone::Main, 0.04f);
        }
    }

    // 8. Right-side USB-C port (under Stamp S3A) & 3.5mm audio jack on dark base.
    proj.rectYZ(kHx, 0.36f, 0.04f, 0.62f, 0.20f, ModelTone::Peak, 0.03f);
    proj.rectYZ(kHx, 0.43f, -0.25f, 0.55f, -0.13f, ModelTone::Mid, 0.02f);

    // 9. Rear-edge 14-pin EXT expansion bus header & microSD card slot.
    proj.rectXZ(-0.34f, -0.26f, 0.34f, -0.10f, kHy, ModelTone::Mid, 0.01f);
    proj.seg(Vec3{-0.82f, kHy, 0.04f}, Vec3{-0.46f, kHy, 0.04f}, ModelTone::Main, 0.01f);
    proj.seg(Vec3{-0.82f, kHy, 0.10f}, Vec3{-0.46f, kHy, 0.10f}, ModelTone::Main, 0.01f);

    // Painter's algorithm: paint farthest segments first, closest on top.
    std::sort(out.segments, out.segments + out.count,
              [](const ModelSegment& a, const ModelSegment& b) { return a.depth < b.depth; });
}

}  // namespace adv_console_ui
