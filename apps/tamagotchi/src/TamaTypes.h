#pragma once

#include <cstddef>
#include <cstdint>

namespace cardputer_os {
namespace tamagotchi_app {

// Strictly constrained 4-colour Orange Phosphor palette + black background.
namespace phosphor {
constexpr uint16_t Peak  = 0xFE6C;
constexpr uint16_t Main  = 0xFD80;  // #FFB000
constexpr uint16_t Mid   = 0xC3C3;
constexpr uint16_t Dim   = 0x7A21;
constexpr uint16_t Black = 0x0000;
}  // namespace phosphor

enum class TamaStage : uint8_t {
    Egg = 0,
    Sprout = 1,
    Juvenile = 2,
    Adult = 3,
    Elder = 4,
    Dead = 5,
};

enum class TamaBranch : uint8_t {
    None = 0,
    Spark = 1,   // Balanced / high care
    Byte = 2,    // High discipline / study
    Glitch = 3,  // Chaotic / neglected
};

enum class TamaAction : uint8_t {
    Feed = 0,
    Play = 1,
    Clean = 2,
    Heal = 3,
    Sleep = 4,
    Train = 5,
    Count = 6,
};

enum class TamaAnimMode : uint8_t {
    Idle = 0,
    Eating = 1,
    Playing = 2,
    Cleaning = 3,
    Healing = 4,
    Sleeping = 5,
    Training = 6,
    Hatching = 7,
    Evolving = 8,
    Dead = 9,
};

enum class TamaViewMode : uint8_t {
    Normal = 0,
    FullScreen3D = 1,
    Help = 2,
};

struct MiniGameItem {
    bool active = false;
    bool isOrb = true;   // true = Energy Orb (catch), false = Glitch Spike (dodge)
    float x = 0.0f;      // -0.9 .. +0.9
    float z = 3.2f;      // +3.2 -> 0.0
    float speed = 1.6f;
};

static constexpr size_t kMaxMiniGameItems = 6;

struct TamaMiniGame {
    bool active = false;
    float playerX = 0.0f;       // -0.9 .. +0.9
    float timeRemaining = 25.0f;
    uint16_t score = 0;
    uint8_t lives = 3;
    float spawnTimer = 0.4f;
    uint32_t rngState = 0x51A7F00Du;
    MiniGameItem items[kMaxMiniGameItems]{};
};

struct TamaStats {
    float hunger = 80.0f;
    float happy = 80.0f;
    float energy = 90.0f;
    float hygiene = 90.0f;
    float health = 100.0f;
    float discipline = 50.0f;

    uint32_t xp = 0;
    uint16_t level = 1;
    int32_t careScore = 0;
    uint32_t ageSeconds = 0;
    uint16_t generation = 1;
    uint8_t messCount = 0;

    bool isSick = false;
    bool isSleeping = false;
    bool muted = false;
    uint16_t highScore = 0;
    int64_t lastSavedEpoch = 0;
};

struct TamaImuState {
    bool available = false;
    bool initialized = false;
    float pitchDeg = 0.0f;
    float rollDeg = 0.0f;
    float yawDeg = 0.0f;
    float swayX = 0.0f;
    float swayY = 0.0f;
};

struct TamaState {
    TamaStage stage = TamaStage::Egg;
    TamaBranch branch = TamaBranch::None;
    TamaStats stats{};
    TamaAction selectedAction = TamaAction::Feed;
    TamaAnimMode animMode = TamaAnimMode::Idle;
    TamaViewMode viewMode = TamaViewMode::Normal;
    uint8_t helpPage = 0;
    float animTimerSec = 0.0f;
    float simClockSec = 0.0f;
    float decayAccumSec = 0.0f;
    float messTimerSec = 0.0f;

    TamaMiniGame miniGame{};
    TamaImuState imu{};

    bool sdMounted = false;
    bool sdLoaded = false;
    bool sdDirty = false;
    bool externalReady = false;
    bool needsAttention = false;
    bool audioAlertPending = false;
    char statusMsg[40] = "READY";
};

struct Point2i {
    int16_t x = 0;
    int16_t y = 0;
};

enum class WireTone : uint8_t {
    Dim = 1,
    Mid = 2,
    Main = 3,
    Peak = 4,
};

struct WireEdge {
    Point2i a{};
    Point2i b{};
    float depth = 0.0f;
    WireTone tone = WireTone::Main;
};

static constexpr size_t kMaxWireEdges = 160;

struct ProjectedScene3D {
    WireEdge edges[kMaxWireEdges]{};
    size_t edgeCount = 0;
};

}  // namespace tamagotchi_app
}  // namespace cardputer_os
