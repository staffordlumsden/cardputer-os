#pragma once

#include <cstdint>
#include <cstring>

namespace yssy {

constexpr int kExtW = 320;
constexpr int kExtH = 240;
constexpr int kIntW = 240;
constexpr int kIntH = 135;

constexpr int kHorizonY = 178;   // Botany Bay waterline
constexpr int kMinPlaneY = 26;
constexpr int kMaxPlaneY = 166;
constexpr int kRunwayY = 186;    // Runway surface during final approach

constexpr int kMaxEntities = 22;
constexpr int kMaxParticles = 44;
constexpr int kMaxPopups = 8;
constexpr int kTrailLen = 14;

enum class GameMode : uint8_t {
    Title = 0,
    Playing = 1,
    Landing = 2,
    SectorClear = 3,
    Paused = 4,
    GameOver = 5
};

enum class EntityKind : uint8_t {
    None = 0,
    CargoPod,       // Parachute priority crate (+150 * combo)
    FuelCell,       // Emerald fuel cell (+28 fuel)
    ChronoRing,     // Horology dive-bezel ring (+400)
    StormCloud,     // Thunderhead hazard with lightning
    BirdFlock,      // Animated V-formation birds
    RogueDrone      // Fast crimson-eyed drone
};

struct Entity {
    bool active = false;
    EntityKind kind = EntityKind::None;
    float x = 0.0f;
    float y = 0.0f;
    float vx = 0.0f;
    float vy = 0.0f;
    float phase = 0.0f;
    int8_t radius = 10;
    bool scored = false;
    uint8_t variant = 0;
};

struct Particle {
    bool active = false;
    float x = 0.0f;
    float y = 0.0f;
    float vx = 0.0f;
    float vy = 0.0f;
    float life = 0.0f;
    float maxLife = 0.5f;
    uint16_t color = 0xFFFF;
    uint8_t size = 2;
};

struct Popup {
    bool active = false;
    float x = 0.0f;
    float y = 0.0f;
    float life = 0.0f;
    uint16_t color = 0xFFFF;
    char text[12] = {0};
};

struct TrailPoint {
    float x = 0.0f;
    float y = 0.0f;
    bool valid = false;
};

struct InputState {
    bool left = false;
    bool right = false;
    bool up = false;
    bool down = false;
    bool firePressed = false;   // edge-triggered Space/Enter
    bool pausePressed = false;  // edge-triggered P
    bool mutePressed = false;   // edge-triggered M
    bool exitPressed = false;   // edge-triggered Esc/Q
};

struct GameState {
    GameMode mode = GameMode::Title;

    // Player Boeing 747-8F
    float planeX = 68.0f;
    float planeY = 104.0f;
    float planeVx = 0.0f;
    float planeVy = 0.0f;
    float pitch = 0.0f;         // -1 (climb) .. +1 (dive)
    int   hull = 4;
    int   maxHull = 4;
    float fuel = 100.0f;
    float invulnTimer = 0.0f;
    float flareCharge = 100.0f; // 100 = ready
    float flareWaveR = 0.0f;    // >0 while expanding
    float flareWaveX = 0.0f;
    float flareWaveY = 0.0f;

    // Progression & scoring
    uint32_t score = 0;
    uint32_t highScore = 0;
    uint32_t sector = 1;
    uint8_t  themeIdx = 0;      // 0..3 cycling time of day
    uint8_t  combo = 1;
    float    comboTimer = 0.0f;
    uint32_t cargoDelivered = 0;
    uint32_t bestSector = 1;
    float    sectorDist = 0.0f;
    float    sectorLength = 1400.0f;

    // Landing phase
    float runwayX = 340.0f;
    bool  touchedDown = false;
    float touchdownQuality = 0.0f; // 0..1
    float landingTimer = 0.0f;
    char  landingGrade[14] = {0};

    // Scrolling & animation
    float scrollDist = 0.0f;
    float animTime = 0.0f;
    float spawnTimer = 0.8f;
    float hazardTimer = 1.6f;
    float lightningFlash = 0.0f;
    float shakeTimer = 0.0f;
    float shakeMag = 0.0f;
    float hitFlash = 0.0f;
    float hitStop = 0.0f;
    float modeTimer = 0.0f;

    // Persistent flags
    bool muted = false;
    bool sdMounted = false;
    bool highScoreDirty = false;
    bool externalReady = false;

    // Pools (zero heap churn)
    Entity entities[kMaxEntities]{};
    Particle particles[kMaxParticles]{};
    Popup popups[kMaxPopups]{};
    TrailPoint trail[kTrailLen]{};
    uint8_t trailHead = 0;
    float trailAccum = 0.0f;

    // Simple deterministic LCG RNG
    uint32_t rngState = 0x748F341Cu;

    // Audio event flags consumed by main loop
    enum AudioEvent : uint8_t {
        SfxNone = 0,
        SfxStart,
        SfxCargo,
        SfxFuel,
        SfxRing,
        SfxFlare,
        SfxHit,
        SfxThunder,
        SfxTouchdown,
        SfxGameOver,
        SfxPause
    };
    AudioEvent pendingSfx = SfxNone;
    uint8_t    pendingSfxArg = 0;

    float rand01() {
        rngState = rngState * 1664525u + 1013904223u;
        return static_cast<float>((rngState >> 8) & 0xFFFFu) / 65536.0f;
    }

    float randRange(float a, float b) {
        return a + (b - a) * rand01();
    }

    void triggerSfx(AudioEvent ev, uint8_t arg = 0) {
        // Higher-priority events don't get overwritten by minor pickups in the same frame
        if (pendingSfx == SfxNone || ev >= pendingSfx) {
            pendingSfx = ev;
            pendingSfxArg = arg;
        }
    }

    void addPopup(float x, float y, const char* txt, uint16_t color) {
        for (int i = 0; i < kMaxPopups; ++i) {
            if (!popups[i].active) {
                popups[i].active = true;
                popups[i].x = x;
                popups[i].y = y;
                popups[i].life = 1.0f;
                popups[i].color = color;
                std::strncpy(popups[i].text, txt, sizeof(popups[i].text) - 1);
                popups[i].text[sizeof(popups[i].text) - 1] = '\0';
                return;
            }
        }
    }

    void spawnBurst(float x, float y, uint16_t color, int count, float speed, uint8_t sz = 2) {
        int spawned = 0;
        for (int i = 0; i < kMaxParticles && spawned < count; ++i) {
            if (!particles[i].active) {
                const float ang = randRange(0.0f, 6.28318f);
                const float spd = randRange(speed * 0.35f, speed);
                particles[i].active = true;
                particles[i].x = x;
                particles[i].y = y;
                particles[i].vx = cosf(ang) * spd;
                particles[i].vy = sinf(ang) * spd;
                particles[i].maxLife = randRange(0.28f, 0.65f);
                particles[i].life = particles[i].maxLife;
                particles[i].color = color;
                particles[i].size = sz;
                ++spawned;
            }
        }
    }

    void addScore(uint32_t pts) {
        score += pts;
        if (score > highScore) {
            highScore = score;
            highScoreDirty = true;
        }
    }

    // Returns how many of the 4 PAPI lights are RED (0 = too high, 2 = on glide slope, 4 = too low)
    int papiRedCount() const {
        // Ideal glideslope descends smoothly toward runwayY - 12
        const float idealY = 166.0f;
        const float dy = planeY - idealY; // positive = lower than ideal
        if (dy < -36.0f) return 0; // W W W W (very high)
        if (dy < -14.0f) return 1; // R W W W (slightly high)
        if (dy <  12.0f) return 2; // R R W W (on slope!)
        if (dy <  26.0f) return 3; // R R R W (slightly low)
        return 4;                  // R R R R (low)
    }
};

} // namespace yssy
