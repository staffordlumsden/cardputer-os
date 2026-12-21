#include "Tama3D.h"

#include <algorithm>
#include <cmath>

namespace cardputer_os {
namespace tamagotchi_app {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;

struct Vec3 {
    float x;
    float y;
    float z;
};

Vec3 rotateXYZ(const Vec3& v, float pitchRad, float rollRad, float yawRad) {
    const float cp = std::cos(pitchRad);
    const float sp = std::sin(pitchRad);
    const float y1 = v.y * cp - v.z * sp;
    const float z1 = v.y * sp + v.z * cp;
    const float x1 = v.x;

    const float cr = std::cos(rollRad);
    const float sr = std::sin(rollRad);
    const float x2 = x1 * cr + z1 * sr;
    const float z2 = -x1 * sr + z1 * cr;
    const float y2 = y1;

    const float cy = std::cos(yawRad);
    const float sy = std::sin(yawRad);
    return Vec3{x2 * cy - y2 * sy, x2 * sy + y2 * cy, z2};
}

Point2i projectPoint(const Vec3& v, int cx, int cy, float scale, float& outDepth) {
    // Camera looking slightly down at the 3D stage (-22 deg yaw, +18 deg pitch).
    constexpr float kCamYaw = -20.0f * kDegToRad;
    constexpr float kCamPitch = 18.0f * kDegToRad;

    const float cyaw = std::cos(kCamYaw);
    const float syaw = std::sin(kCamYaw);
    const float vx = v.x * cyaw - v.y * syaw;
    const float vy = v.x * syaw + v.y * cyaw;
    const float vz = v.z;

    const float cp = std::cos(kCamPitch);
    const float sp = std::sin(kCamPitch);
    const float camX = vx;
    const float camY = vy * cp - vz * sp;
    const float camZ = vy * sp + vz * cp;

    constexpr float kCamDist = 5.2f;
    const float denom = std::max(1.2f, kCamDist - camY);
    const float persp = kCamDist / denom;

    outDepth = camY;
    Point2i pt;
    pt.x = static_cast<int16_t>(cx + static_cast<int>(std::lround(camX * scale * persp)));
    pt.y = static_cast<int16_t>(cy - static_cast<int>(std::lround(camZ * scale * persp)));
    return pt;
}

void pushEdge(const Vec3& a,
              const Vec3& b,
              float pRad,
              float rRad,
              float yRad,
              int cx,
              int cy,
              float scale,
              WireTone tone,
              ProjectedScene3D& out) {
    if (out.edgeCount >= kMaxWireEdges) return;
    const Vec3 ra = rotateXYZ(a, pRad, rRad, yRad);
    const Vec3 rb = rotateXYZ(b, pRad, rRad, yRad);
    float da = 0.0f;
    float db = 0.0f;
    WireEdge& e = out.edges[out.edgeCount++];
    e.a = projectPoint(ra, cx, cy, scale, da);
    e.b = projectPoint(rb, cx, cy, scale, db);
    e.depth = 0.5f * (da + db);
    e.tone = tone;
}

void appendBox(const Vec3& center,
               float hx,
               float hy,
               float hz,
               float pRad,
               float rRad,
               float yRad,
               int cx,
               int cy,
               float scale,
               WireTone frontTone,
               WireTone backTone,
               ProjectedScene3D& out) {
    const Vec3 v[8] = {
        {center.x - hx, center.y - hy, center.z - hz},
        {center.x + hx, center.y - hy, center.z - hz},
        {center.x + hx, center.y + hy, center.z - hz},
        {center.x - hx, center.y + hy, center.z - hz},
        {center.x - hx, center.y - hy, center.z + hz},
        {center.x + hx, center.y - hy, center.z + hz},
        {center.x + hx, center.y + hy, center.z + hz},
        {center.x - hx, center.y + hy, center.z + hz},
    };
    static constexpr uint8_t kPairs[12][2] = {
        {0, 1}, {1, 2}, {2, 3}, {3, 0},
        {4, 5}, {5, 6}, {6, 7}, {7, 4},
        {0, 4}, {1, 5}, {2, 6}, {3, 7},
    };
    for (int i = 0; i < 12; ++i) {
        const WireTone t = (i >= 4 && i <= 7) ? frontTone : backTone;
        pushEdge(v[kPairs[i][0]], v[kPairs[i][1]], pRad, rRad, yRad, cx, cy, scale, t, out);
    }
}

void appendOctahedron(const Vec3& center,
                      float rx,
                      float ry,
                      float rz,
                      float spinRad,
                      float pRad,
                      float rRad,
                      float yRad,
                      int cx,
                      int cy,
                      float scale,
                      WireTone tone,
                      ProjectedScene3D& out) {
    const float cs = std::cos(spinRad);
    const float sn = std::sin(spinRad);
    auto rotLocal = [&](float lx, float ly, float lz) -> Vec3 {
        return Vec3{center.x + lx * cs - ly * sn, center.y + lx * sn + ly * cs, center.z + lz};
    };
    const Vec3 top = rotLocal(0.0f, 0.0f, rz);
    const Vec3 bot = rotLocal(0.0f, 0.0f, -rz);
    const Vec3 ring[4] = {
        rotLocal(rx, 0.0f, 0.0f),
        rotLocal(0.0f, ry, 0.0f),
        rotLocal(-rx, 0.0f, 0.0f),
        rotLocal(0.0f, -ry, 0.0f),
    };
    for (int i = 0; i < 4; ++i) {
        const int next = (i + 1) % 4;
        pushEdge(ring[i], ring[next], pRad, rRad, yRad, cx, cy, scale, tone, out);
        pushEdge(top, ring[i], pRad, rRad, yRad, cx, cy, scale, tone, out);
        pushEdge(bot, ring[i], pRad, rRad, yRad, cx, cy, scale, tone, out);
    }
}

void appendPyramid(const Vec3& baseCenter,
                   float rx,
                   float ry,
                   float height,
                   float spinRad,
                   float pRad,
                   float rRad,
                   float yRad,
                   int cx,
                   int cy,
                   float scale,
                   WireTone baseTone,
                   WireTone apexTone,
                   ProjectedScene3D& out) {
    const float cs = std::cos(spinRad);
    const float sn = std::sin(spinRad);
    auto rotLocal = [&](float lx, float ly, float lz) -> Vec3 {
        return Vec3{baseCenter.x + lx * cs - ly * sn,
                    baseCenter.y + lx * sn + ly * cs,
                    baseCenter.z + lz};
    };
    const Vec3 apex = rotLocal(0.0f, 0.0f, height);
    const Vec3 base[4] = {
        rotLocal(-rx, -ry, 0.0f),
        rotLocal( rx, -ry, 0.0f),
        rotLocal( rx,  ry, 0.0f),
        rotLocal(-rx,  ry, 0.0f),
    };
    for (int i = 0; i < 4; ++i) {
        pushEdge(base[i], base[(i + 1) % 4], pRad, rRad, yRad, cx, cy, scale, baseTone, out);
        pushEdge(base[i], apex, pRad, rRad, yRad, cx, cy, scale, apexTone, out);
    }
}

void appendRing(const Vec3& center,
                float radius,
                int segments,
                float tiltX,
                float spinZ,
                float pRad,
                float rRad,
                float yRad,
                int cx,
                int cy,
                float scale,
                WireTone tone,
                ProjectedScene3D& out) {
    const float ct = std::cos(tiltX);
    const float st = std::sin(tiltX);
    Vec3 prev{};
    for (int i = 0; i <= segments; ++i) {
        const float a = spinZ + (2.0f * kPi * static_cast<float>(i)) / static_cast<float>(segments);
        const float lx = radius * std::cos(a);
        const float ly = radius * std::sin(a);
        const Vec3 pt{center.x + lx, center.y + ly * ct, center.z + ly * st};
        if (i > 0) {
            pushEdge(prev, pt, pRad, rRad, yRad, cx, cy, scale, tone, out);
        }
        prev = pt;
    }
}

void drawFaceEyes(const Vec3& headCenter,
                  float faceY,
                  float eyeZ,
                  float eyeSpacing,
                  bool blink,
                  bool sick,
                  bool sleeping,
                  float pRad,
                  float rRad,
                  float yRad,
                  int cx,
                  int cy,
                  float scale,
                  ProjectedScene3D& out) {
    for (int side = -1; side <= 1; side += 2) {
        const float ex = headCenter.x + static_cast<float>(side) * eyeSpacing;
        if (sleeping || blink) {
            pushEdge({ex - 0.06f, faceY, eyeZ}, {ex + 0.06f, faceY, eyeZ},
                     pRad, rRad, yRad, cx, cy, scale, WireTone::Mid, out);
        } else if (sick) {
            pushEdge({ex - 0.05f, faceY, eyeZ - 0.05f}, {ex + 0.05f, faceY, eyeZ + 0.05f},
                     pRad, rRad, yRad, cx, cy, scale, WireTone::Peak, out);
            pushEdge({ex - 0.05f, faceY, eyeZ + 0.05f}, {ex + 0.05f, faceY, eyeZ - 0.05f},
                     pRad, rRad, yRad, cx, cy, scale, WireTone::Peak, out);
        } else {
            // Bright Peak eye diamond/square
            pushEdge({ex - 0.04f, faceY, eyeZ}, {ex + 0.04f, faceY, eyeZ},
                     pRad, rRad, yRad, cx, cy, scale, WireTone::Peak, out);
            pushEdge({ex, faceY, eyeZ - 0.05f}, {ex, faceY, eyeZ + 0.05f},
                     pRad, rRad, yRad, cx, cy, scale, WireTone::Peak, out);
        }
    }
}

void buildFloorGrid(float pRad, float rRad, float yRad, int cx, int cy, float scale, ProjectedScene3D& out) {
    constexpr float kFloorZ = -0.95f;
    for (int i = -2; i <= 2; ++i) {
        const float v = static_cast<float>(i) * 0.55f;
        pushEdge({-1.1f, v, kFloorZ}, {1.1f, v, kFloorZ}, pRad, rRad, yRad, cx, cy, scale, WireTone::Dim, out);
        pushEdge({v, -1.1f, kFloorZ}, {v, 1.1f, kFloorZ}, pRad, rRad, yRad, cx, cy, scale, WireTone::Dim, out);
    }
}

void buildEggMesh(const TamaState& state, float t, float pRad, float rRad, float yRad, int cx, int cy, float scale, ProjectedScene3D& out) {
    const float wobble = std::sin(t * 4.5f) * (state.animMode == TamaAnimMode::Hatching ? 0.18f : 0.05f);
    const float r = rRad + wobble;
    const float spin = t * 0.6f;

    // 3D faceted ovoid shell (two rings + top/bottom poles)
    Vec3 top{0.0f, 0.0f, 0.62f};
    Vec3 bot{0.0f, 0.0f, -0.58f};
    Vec3 upper[6], lower[6];
    for (int i = 0; i < 6; ++i) {
        const float a = spin + (2.0f * kPi * static_cast<float>(i)) / 6.0f;
        upper[i] = {0.36f * std::cos(a), 0.36f * std::sin(a), 0.22f};
        lower[i] = {0.44f * std::cos(a + 0.3f), 0.44f * std::sin(a + 0.3f), -0.22f};
    }
    for (int i = 0; i < 6; ++i) {
        const int nxt = (i + 1) % 6;
        pushEdge(top, upper[i], pRad, r, yRad, cx, cy, scale, WireTone::Peak, out);
        pushEdge(upper[i], upper[nxt], pRad, r, yRad, cx, cy, scale, WireTone::Main, out);
        pushEdge(upper[i], lower[i], pRad, r, yRad, cx, cy, scale, WireTone::Main, out);
        pushEdge(lower[i], lower[nxt], pRad, r, yRad, cx, cy, scale, WireTone::Mid, out);
        pushEdge(bot, lower[i], pRad, r, yRad, cx, cy, scale, WireTone::Mid, out);
    }
    // Pulsing inner core
    const float coreScale = 0.16f + 0.04f * std::sin(t * 5.0f);
    appendOctahedron({0.0f, 0.0f, 0.0f}, coreScale, coreScale, coreScale * 1.3f, -t * 1.4f,
                     pRad, r, yRad, cx, cy, scale, WireTone::Peak, out);
}

void buildCreatureMesh(const TamaState& state, float t, float pRad, float rRad, float yRad, int cx, int cy, float scale, ProjectedScene3D& out) {
    const float bob = state.stats.isSleeping
                          ? 0.02f * std::sin(t * 1.5f)
                          : (0.07f * std::sin(t * 3.2f) +
                             (state.animMode == TamaAnimMode::Eating ? 0.08f * std::fabs(std::sin(t * 9.0f)) : 0.0f));
    const float spin = (state.animMode == TamaAnimMode::Evolving) ? t * 3.0f : std::sin(t * 0.7f) * 0.22f;
    const float yaw = yRad + spin;
    const bool blink = (std::fmod(t, 4.2f) > 4.02f);
    const bool sick = state.stats.isSick;
    const bool sleeping = state.stats.isSleeping;

    const float px = state.miniGame.active ? state.miniGame.playerX : 0.0f;

    if (state.stage == TamaStage::Dead) {
        // 3D Memorial Monolith
        appendBox({0.0f, 0.0f, -0.25f}, 0.34f, 0.24f, 0.56f, pRad, rRad, yRad + t * 0.3f,
                  cx, cy, scale, WireTone::Mid, WireTone::Dim, out);
        appendOctahedron({0.0f, 0.0f, 0.56f + 0.06f * std::sin(t * 2.0f)},
                         0.16f, 0.16f, 0.22f, t * 1.1f, pRad, rRad, yRad,
                         cx, cy, scale, WireTone::Peak, out);
        return;
    }

    if (state.stage == TamaStage::Sprout) {
        // Cute 3D Sprout critter
        const Vec3 body{px, 0.0f, -0.25f + bob};
        appendBox(body, 0.34f, 0.28f, 0.30f, pRad, rRad, yaw,
                  cx, cy, scale, WireTone::Main, WireTone::Mid, out);
        // Antennae
        pushEdge({px - 0.12f, 0.0f, body.z + 0.30f}, {px - 0.22f, 0.0f, body.z + 0.55f},
                 pRad, rRad, yaw, cx, cy, scale, WireTone::Peak, out);
        pushEdge({px + 0.12f, 0.0f, body.z + 0.30f}, {px + 0.22f, 0.0f, body.z + 0.55f},
                 pRad, rRad, yaw, cx, cy, scale, WireTone::Peak, out);
        drawFaceEyes(body, -0.29f, body.z + 0.06f, 0.13f, blink, sick, sleeping,
                     pRad, rRad, yaw, cx, cy, scale, out);
        return;
    }

    // Juvenile, Adult, Elder
    const float bodyScale = (state.stage == TamaStage::Juvenile) ? 0.85f : 1.0f;
    const Vec3 torso{px, 0.0f, -0.28f + bob};
    const Vec3 head{px, 0.0f, 0.24f * bodyScale + bob};

    appendBox(torso, 0.34f * bodyScale, 0.24f * bodyScale, 0.28f * bodyScale,
              pRad, rRad, yaw, cx, cy, scale, WireTone::Main, WireTone::Mid, out);
    appendBox(head, 0.28f * bodyScale, 0.24f * bodyScale, 0.22f * bodyScale,
              pRad, rRad, yaw, cx, cy, scale, WireTone::Peak, WireTone::Main, out);

    drawFaceEyes(head, -0.25f * bodyScale, head.z + 0.02f, 0.11f * bodyScale,
                 blink, sick, sleeping, pRad, rRad, yaw, cx, cy, scale, out);

    if (state.branch == TamaBranch::Spark || state.branch == TamaBranch::None) {
        // Twin swept-back ears / wings
        const float flap = (state.stage >= TamaStage::Adult) ? 0.12f * std::sin(t * 5.0f) : 0.0f;
        pushEdge({px - 0.28f * bodyScale, 0.0f, head.z + 0.12f},
                 {px - 0.45f * bodyScale, 0.12f, head.z + 0.42f},
                 pRad, rRad, yaw, cx, cy, scale, WireTone::Peak, out);
        pushEdge({px + 0.28f * bodyScale, 0.0f, head.z + 0.12f},
                 {px + 0.45f * bodyScale, 0.12f, head.z + 0.42f},
                 pRad, rRad, yaw, cx, cy, scale, WireTone::Peak, out);
        if (state.stage >= TamaStage::Adult) {
            for (int side = -1; side <= 1; side += 2) {
                const float sx = static_cast<float>(side);
                pushEdge({px + sx * 0.34f, 0.05f, torso.z + 0.10f},
                         {px + sx * 0.85f, 0.18f, torso.z + 0.35f + flap},
                         pRad, rRad, yaw, cx, cy, scale, WireTone::Main, out);
                pushEdge({px + sx * 0.85f, 0.18f, torso.z + 0.35f + flap},
                         {px + sx * 0.65f, 0.12f, torso.z - 0.20f + flap},
                         pRad, rRad, yaw, cx, cy, scale, WireTone::Mid, out);
                pushEdge({px + sx * 0.65f, 0.12f, torso.z - 0.20f + flap},
                         {px + sx * 0.34f, 0.05f, torso.z - 0.12f},
                         pRad, rRad, yaw, cx, cy, scale, WireTone::Mid, out);
            }
        }
    } else if (state.branch == TamaBranch::Byte) {
        // Cyber-Owl crest + orbital logic ring
        appendPyramid({head.x, head.y, head.z + 0.22f * bodyScale},
                      0.14f, 0.14f, 0.22f, t * 1.2f, pRad, rRad, yaw,
                      cx, cy, scale, WireTone::Main, WireTone::Peak, out);
        appendRing({torso.x, torso.y, torso.z}, 0.56f * bodyScale, 10, 0.35f, t * 1.8f,
                   pRad, rRad, yaw, cx, cy, scale, WireTone::Mid, out);
    } else if (state.branch == TamaBranch::Glitch) {
        // Asymmetric spiked Glitch / Quad-Walker
        pushEdge({head.x, head.y, head.z + 0.22f}, {head.x + 0.18f, head.y - 0.1f, head.z + 0.52f},
                 pRad, rRad, yaw, cx, cy, scale, WireTone::Peak, out);
        for (int side = -1; side <= 1; side += 2) {
            const float sx = static_cast<float>(side);
            const float legSwing = 0.08f * std::sin(t * 4.5f + sx);
            pushEdge({px + sx * 0.34f, -0.15f, torso.z - 0.10f},
                     {px + sx * 0.62f, -0.28f + legSwing, -0.88f},
                     pRad, rRad, yaw, cx, cy, scale, WireTone::Main, out);
            pushEdge({px + sx * 0.34f, 0.15f, torso.z - 0.10f},
                     {px + sx * 0.62f, 0.28f - legSwing, -0.88f},
                     pRad, rRad, yaw, cx, cy, scale, WireTone::Mid, out);
        }
    }

    if (state.stage == TamaStage::Elder) {
        appendRing({head.x, head.y, head.z + 0.38f}, 0.34f, 12, 0.18f, t * 1.5f,
                   pRad, rRad, yaw, cx, cy, scale, WireTone::Peak, out);
    }
}

void buildInteractiveProps(const TamaState& state, float t, float pRad, float rRad, float yRad, int cx, int cy, float scale, ProjectedScene3D& out) {
    // 1. Mess / poop pyramids on the floor
    for (uint8_t m = 0; m < state.stats.messCount && m < 3; ++m) {
        const float mx = -0.78f + static_cast<float>(m) * 0.78f;
        const float my = 0.55f;
        appendPyramid({mx, my, -0.92f}, 0.16f, 0.16f, 0.28f, t * 0.5f + m,
                      pRad, rRad, yRad, cx, cy, scale, WireTone::Dim, WireTone::Mid, out);
    }

    // 2. Action-specific 3D interactive objects
    switch (state.animMode) {
        case TamaAnimMode::Eating: {
            const float shrink = std::max(0.25f, state.animTimerSec / 2.2f);
            appendBox({0.0f, -0.68f, -0.15f + 0.08f * std::sin(t * 6.0f)},
                      0.18f * shrink, 0.18f * shrink, 0.18f * shrink,
                      pRad, rRad, yRad + t * 2.8f, cx, cy, scale, WireTone::Peak, WireTone::Main, out);
            break;
        }
        case TamaAnimMode::Cleaning: {
            const float sweepX = -0.95f + 1.90f * std::fmod(t * 1.4f, 1.0f);
            pushEdge({sweepX, -0.95f, -0.90f}, {sweepX, 0.95f, -0.90f},
                     pRad, rRad, yRad, cx, cy, scale, WireTone::Peak, out);
            pushEdge({sweepX, -0.95f, -0.45f}, {sweepX, 0.95f, -0.45f},
                     pRad, rRad, yRad, cx, cy, scale, WireTone::Main, out);
            break;
        }
        case TamaAnimMode::Healing: {
            // Orbiting 3D Medical Cross
            const Vec3 medPos{0.62f * std::cos(t * 2.5f), 0.62f * std::sin(t * 2.5f), 0.20f};
            appendBox(medPos, 0.18f, 0.06f, 0.06f, pRad, rRad, yRad, cx, cy, scale, WireTone::Peak, WireTone::Main, out);
            appendBox(medPos, 0.06f, 0.06f, 0.18f, pRad, rRad, yRad, cx, cy, scale, WireTone::Peak, WireTone::Main, out);
            break;
        }
        case TamaAnimMode::Training: {
            // Spinning 3D Logic Octahedron above pet
            appendOctahedron({0.0f, 0.0f, 0.78f}, 0.20f, 0.20f, 0.24f, t * 3.2f,
                             pRad, rRad, yRad, cx, cy, scale, WireTone::Peak, out);
            break;
        }
        case TamaAnimMode::Sleeping: {
            // Rising 3D 'Z' wireframes
            for (int k = 0; k < 2; ++k) {
                const float phase = std::fmod(t * 0.6f + k * 0.5f, 1.0f);
                const float zx = 0.42f + 0.12f * k;
                const float zz = 0.15f + phase * 0.75f;
                const float s = 0.10f + 0.04f * k;
                pushEdge({zx - s, 0.0f, zz + s}, {zx + s, 0.0f, zz + s}, pRad, rRad, yRad, cx, cy, scale, WireTone::Mid, out);
                pushEdge({zx + s, 0.0f, zz + s}, {zx - s, 0.0f, zz - s}, pRad, rRad, yRad, cx, cy, scale, WireTone::Mid, out);
                pushEdge({zx - s, 0.0f, zz - s}, {zx + s, 0.0f, zz - s}, pRad, rRad, yRad, cx, cy, scale, WireTone::Mid, out);
            }
            break;
        }
        case TamaAnimMode::Playing: {
            // 3D Mini-game items flying down the Z-corridor!
            for (size_t i = 0; i < kMaxMiniGameItems; ++i) {
                const MiniGameItem& item = state.miniGame.items[i];
                if (!item.active) continue;
                const float yPos = -item.z * 0.45f;
                const float zPos = 0.10f + item.z * 0.15f;
                if (item.isOrb) {
                    appendOctahedron({item.x, yPos, zPos}, 0.14f, 0.14f, 0.16f, t * 4.0f,
                                     pRad, rRad, yRad, cx, cy, scale, WireTone::Peak, out);
                } else {
                    appendPyramid({item.x, yPos, zPos - 0.10f}, 0.15f, 0.15f, 0.26f, -t * 3.5f,
                                  pRad, rRad, yRad, cx, cy, scale, WireTone::Mid, WireTone::Main, out);
                }
            }
            break;
        }
        default:
            break;
    }
}

}  // namespace

void projectTamaScene3D(const TamaState& state,
                        int cx,
                        int cy,
                        float scale,
                        ProjectedScene3D& out) {
    out.edgeCount = 0;

    const float pRad = state.imu.pitchDeg * 0.45f * kDegToRad;
    const float rRad = state.imu.rollDeg * 0.45f * kDegToRad;
    const float yRad = state.imu.yawDeg * 0.55f * kDegToRad;

    const int shiftedCx = cx + static_cast<int>(std::lround(-state.imu.swayX * 8.0f));
    const int shiftedCy = cy + static_cast<int>(std::lround(state.imu.swayY * 6.0f));

    buildFloorGrid(pRad, rRad, yRad, shiftedCx, shiftedCy, scale, out);

    if (state.stage == TamaStage::Egg) {
        buildEggMesh(state, state.simClockSec, pRad, rRad, yRad, shiftedCx, shiftedCy, scale, out);
    } else {
        buildCreatureMesh(state, state.simClockSec, pRad, rRad, yRad, shiftedCx, shiftedCy, scale, out);
    }

    buildInteractiveProps(state, state.simClockSec, pRad, rRad, yRad, shiftedCx, shiftedCy, scale, out);

    std::sort(out.edges, out.edges + out.edgeCount,
              [](const WireEdge& a, const WireEdge& b) { return a.depth < b.depth; });
}

}  // namespace tamagotchi_app
}  // namespace cardputer_os
