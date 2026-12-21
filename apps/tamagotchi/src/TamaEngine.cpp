#include "TamaEngine.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace cardputer_os {
namespace tamagotchi_app {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kRadToDeg = 180.0f / kPi;

// Evolution age thresholds (active seconds).
constexpr uint32_t kHatchAgeSec = 20;
constexpr uint32_t kJuvenileAgeSec = 180;
constexpr uint32_t kAdultAgeSec = 600;
constexpr uint32_t kElderAgeSec = 1800;

// Cap offline decay to 6 hours at 25% hibernation rate.
constexpr int64_t kMaxOfflineSec = 6 * 3600;

float clampVital(float v) {
    if (v < 0.0f) return 0.0f;
    if (v > 100.0f) return 100.0f;
    return v;
}

uint32_t nextRng(uint32_t& state) {
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}

float rngUnit(uint32_t& state) {
    return static_cast<float>(nextRng(state) & 0xFFFFu) / 65535.0f;
}

void awardXp(TamaState& state, uint32_t amount) {
    state.stats.xp += amount;
    const uint16_t nextLevel = static_cast<uint16_t>(1 + (state.stats.xp / 50u));
    if (nextLevel > state.stats.level) {
        state.stats.level = nextLevel;
        state.audioAlertPending = true;
    }
}

void startAnim(TamaState& state, TamaAnimMode mode, float durationSec) {
    state.animMode = mode;
    state.animTimerSec = durationSec;
}

void updateNeedsAttention(TamaState& state) {
    if (state.stage == TamaStage::Egg || state.stage == TamaStage::Dead) {
        state.needsAttention = false;
        return;
    }
    const bool prev = state.needsAttention;
    state.needsAttention =
        (state.stats.hunger < 25.0f) ||
        (state.stats.happy < 25.0f) ||
        (state.stats.hygiene < 25.0f) ||
        (state.stats.health < 40.0f) ||
        state.stats.isSick ||
        (state.stats.messCount >= 2);
    if (state.needsAttention && !prev) {
        state.audioAlertPending = true;
    }
}

void evaluateEvolution(TamaState& state) {
    if (state.stage == TamaStage::Dead) return;

    if (state.stage == TamaStage::Egg && state.stats.ageSeconds >= kHatchAgeSec) {
        state.stage = TamaStage::Sprout;
        state.branch = TamaBranch::None;
        startAnim(state, TamaAnimMode::Hatching, 2.5f);
        setStatusMessage(state, "HATCHED! SPROUT FORM");
        awardXp(state, 20);
        state.audioAlertPending = true;
        state.sdDirty = true;
    } else if (state.stage == TamaStage::Sprout && state.stats.ageSeconds >= kJuvenileAgeSec) {
        state.stage = TamaStage::Juvenile;
        if (state.stats.discipline >= 65.0f && state.stats.careScore >= 5) {
            state.branch = TamaBranch::Byte;
        } else if (state.stats.careScore < 0 || state.stats.hygiene < 35.0f) {
            state.branch = TamaBranch::Glitch;
        } else {
            state.branch = TamaBranch::Spark;
        }
        startAnim(state, TamaAnimMode::Evolving, 2.5f);
        setStatusMessage(state, "EVOLVED TO JUVENILE!");
        awardXp(state, 40);
        state.audioAlertPending = true;
        state.sdDirty = true;
    } else if (state.stage == TamaStage::Juvenile && state.stats.ageSeconds >= kAdultAgeSec) {
        state.stage = TamaStage::Adult;
        startAnim(state, TamaAnimMode::Evolving, 2.5f);
        setStatusMessage(state, "EVOLVED TO ADULT!");
        awardXp(state, 75);
        state.audioAlertPending = true;
        state.sdDirty = true;
    } else if (state.stage == TamaStage::Adult && state.stats.ageSeconds >= kElderAgeSec) {
        state.stage = TamaStage::Elder;
        startAnim(state, TamaAnimMode::Evolving, 2.5f);
        setStatusMessage(state, "ASCENDED TO ELDER!");
        awardXp(state, 120);
        state.audioAlertPending = true;
        state.sdDirty = true;
    }
}

void stepOneSecondOfLife(TamaState& state, float rateScale) {
    if (state.stage == TamaStage::Dead) return;

    ++state.stats.ageSeconds;

    if (state.stage == TamaStage::Egg) {
        evaluateEvolution(state);
        return;
    }

    if (state.stats.isSleeping) {
        state.stats.energy = clampVital(state.stats.energy + 0.12f * rateScale);
        state.stats.hunger = clampVital(state.stats.hunger - 0.008f * rateScale);
        state.stats.health = clampVital(state.stats.health + 0.015f * rateScale);
        if (state.stats.energy >= 100.0f) {
            state.stats.isSleeping = false;
            if (state.animMode == TamaAnimMode::Sleeping) {
                state.animMode = TamaAnimMode::Idle;
            }
            setStatusMessage(state, "WOKE UP REFRESHED");
            state.sdDirty = true;
        }
    } else {
        state.stats.hunger = clampVital(state.stats.hunger - 0.024f * rateScale);
        state.stats.happy = clampVital(state.stats.happy - 0.020f * rateScale);
        state.stats.energy = clampVital(state.stats.energy - 0.015f * rateScale);
        state.stats.hygiene = clampVital(state.stats.hygiene - 0.014f * rateScale);
    }

    // Periodic mess spawn when awake and recently fed or low hygiene.
    state.messTimerSec += 1.0f * rateScale;
    if (!state.stats.isSleeping && state.messTimerSec >= 95.0f) {
        state.messTimerSec = 0.0f;
        if (state.stats.messCount < 3) {
            ++state.stats.messCount;
            state.stats.hygiene = clampVital(state.stats.hygiene - 10.0f);
            setStatusMessage(state, "MESS DETECTED ON FLOOR");
            state.sdDirty = true;
        }
    }

    // Health consequences from neglect.
    const bool criticalNeglect =
        (state.stats.hunger < 10.0f) ||
        (state.stats.hygiene < 10.0f) ||
        (state.stats.messCount >= 3);
    if (criticalNeglect) {
        state.stats.health = clampVital(state.stats.health - 0.06f * rateScale);
        if (!state.stats.isSick && state.stats.health < 55.0f) {
            state.stats.isSick = true;
            state.audioAlertPending = true;
            setStatusMessage(state, "PET IS SICK! USE HEAL");
        }
        state.stats.careScore -= 1;
    } else if (state.stats.isSick) {
        state.stats.health = clampVital(state.stats.health - 0.04f * rateScale);
    } else if (state.stats.hunger > 50.0f && state.stats.hygiene > 50.0f) {
        state.stats.health = clampVital(state.stats.health + 0.02f * rateScale);
    }

    if (state.stats.health <= 0.0f) {
        state.stage = TamaStage::Dead;
        state.stats.isSleeping = false;
        state.animMode = TamaAnimMode::Dead;
        state.miniGame.active = false;
        setStatusMessage(state, "SIGNAL LOST. [R] REBIRTH");
        state.audioAlertPending = true;
        state.sdDirty = true;
        return;
    }

    evaluateEvolution(state);
    updateNeedsAttention(state);
}

void tickMiniGame(TamaState& state, float dtSec) {
    TamaMiniGame& mg = state.miniGame;
    if (!mg.active) return;

    mg.timeRemaining -= dtSec;
    mg.spawnTimer -= dtSec;

    if (mg.spawnTimer <= 0.0f) {
        mg.spawnTimer = 0.55f;
        for (size_t i = 0; i < kMaxMiniGameItems; ++i) {
            if (!mg.items[i].active) {
                mg.items[i].active = true;
                mg.items[i].isOrb = (rngUnit(mg.rngState) > 0.30f);
                mg.items[i].x = -0.82f + 1.64f * rngUnit(mg.rngState);
                mg.items[i].z = 3.2f;
                mg.items[i].speed = 1.65f + 0.45f * rngUnit(mg.rngState);
                break;
            }
        }
    }

    for (size_t i = 0; i < kMaxMiniGameItems; ++i) {
        MiniGameItem& item = mg.items[i];
        if (!item.active) continue;
        item.z -= item.speed * dtSec;
        if (item.z <= 0.15f) {
            const float dx = std::fabs(item.x - mg.playerX);
            if (dx < 0.30f) {
                if (item.isOrb) {
                    mg.score += 10;
                    state.audioAlertPending = true;
                } else {
                    if (mg.lives > 0) --mg.lives;
                    state.audioAlertPending = true;
                }
            }
            item.active = false;
        }
    }

    if (mg.lives == 0 || mg.timeRemaining <= 0.0f) {
        exitMiniGame(state, true);
    }
}

bool parseIntField(const char* json, const char* key, int64_t& outVal) {
    char pat[48];
    std::snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char* p = std::strstr(json, pat);
    if (!p) return false;
    p = std::strchr(p, ':');
    if (!p) return false;
    ++p;
    while (*p == ' ' || *p == '\t') ++p;
    if (*p != '-' && (*p < '0' || *p > '9')) return false;
    outVal = std::strtoll(p, nullptr, 10);
    return true;
}

bool parseFloatField(const char* json, const char* key, float& outVal) {
    char pat[48];
    std::snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char* p = std::strstr(json, pat);
    if (!p) return false;
    p = std::strchr(p, ':');
    if (!p) return false;
    ++p;
    while (*p == ' ' || *p == '\t') ++p;
    if (*p != '-' && *p != '.' && (*p < '0' || *p > '9')) return false;
    outVal = std::strtof(p, nullptr);
    return true;
}

bool parseBoolField(const char* json, const char* key, bool& outVal) {
    char pat[48];
    std::snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char* p = std::strstr(json, pat);
    if (!p) return false;
    p = std::strchr(p, ':');
    if (!p) return false;
    ++p;
    while (*p == ' ' || *p == '\t') ++p;
    if (std::strncmp(p, "true", 4) == 0) {
        outVal = true;
        return true;
    }
    if (std::strncmp(p, "false", 5) == 0) {
        outVal = false;
        return true;
    }
    return false;
}

}  // namespace

const char* stageLabel(TamaStage stage) {
    switch (stage) {
        case TamaStage::Egg: return "EGG";
        case TamaStage::Sprout: return "SPROUT";
        case TamaStage::Juvenile: return "JUVENILE";
        case TamaStage::Adult: return "ADULT";
        case TamaStage::Elder: return "ELDER";
        case TamaStage::Dead: return "MEMORIAL";
        default: return "UNKNOWN";
    }
}

const char* branchLabel(TamaBranch branch) {
    switch (branch) {
        case TamaBranch::Spark: return "SPARK";
        case TamaBranch::Byte: return "BYTE";
        case TamaBranch::Glitch: return "GLITCH";
        default: return "CORE";
    }
}

const char* actionLabel(TamaAction action) {
    switch (action) {
        case TamaAction::Feed: return "FEED";
        case TamaAction::Play: return "PLAY";
        case TamaAction::Clean: return "CLEAN";
        case TamaAction::Heal: return "HEAL";
        case TamaAction::Sleep: return "SLEEP";
        case TamaAction::Train: return "TRAIN";
        default: return "ACT";
    }
}

void initNewGame(TamaState& state,
                 uint16_t generation,
                 uint16_t highScore,
                 bool muted) {
    const bool extReady = state.externalReady;
    const bool sdMounted = state.sdMounted;
    const TamaImuState imu = state.imu;

    state = TamaState{};
    state.externalReady = extReady;
    state.sdMounted = sdMounted;
    state.imu = imu;
    state.stage = TamaStage::Egg;
    state.branch = TamaBranch::None;
    state.stats.generation = generation;
    state.stats.highScore = highScore;
    state.stats.muted = muted;
    state.stats.hunger = 80.0f;
    state.stats.happy = 80.0f;
    state.stats.energy = 90.0f;
    state.stats.hygiene = 95.0f;
    state.stats.health = 100.0f;
    state.stats.discipline = 50.0f;
    state.animMode = TamaAnimMode::Idle;
    setStatusMessage(state, "EGG WARMING... FEED/TRAIN");
}

void setStatusMessage(TamaState& state, const char* msg) {
    if (!msg) return;
    std::snprintf(state.statusMsg, sizeof(state.statusMsg), "%s", msg);
}

void tickSimulation(TamaState& state, float dtSec) {
    if (dtSec <= 0.0f) return;
    if (dtSec > 0.5f) dtSec = 0.5f;

    state.simClockSec += dtSec;

    if (state.miniGame.active) {
        tickMiniGame(state, dtSec);
        return;
    }

    if (state.animTimerSec > 0.0f) {
        state.animTimerSec -= dtSec;
        if (state.animTimerSec <= 0.0f) {
            state.animTimerSec = 0.0f;
            if (state.stage == TamaStage::Dead) {
                state.animMode = TamaAnimMode::Dead;
            } else if (state.stats.isSleeping) {
                state.animMode = TamaAnimMode::Sleeping;
            } else {
                state.animMode = TamaAnimMode::Idle;
            }
        }
    }

    state.decayAccumSec += dtSec;
    while (state.decayAccumSec >= 1.0f) {
        state.decayAccumSec -= 1.0f;
        stepOneSecondOfLife(state, 1.0f);
    }
}

bool performAction(TamaState& state, TamaAction action) {
    if (state.stage == TamaStage::Dead) {
        setStatusMessage(state, "PRESS [R] FOR REBIRTH");
        return false;
    }

    if (state.stage == TamaStage::Egg) {
        // Interacting warms the egg faster!
        state.stats.ageSeconds += 5;
        startAnim(state, TamaAnimMode::Hatching, 0.8f);
        setStatusMessage(state, "WARMING EGG...");
        evaluateEvolution(state);
        state.sdDirty = true;
        return true;
    }

    if (state.stats.isSleeping && action != TamaAction::Sleep) {
        setStatusMessage(state, "SLEEPING! [5] TO WAKE");
        return false;
    }

    switch (action) {
        case TamaAction::Feed:
            state.stats.hunger = clampVital(state.stats.hunger + 28.0f);
            state.stats.happy = clampVital(state.stats.happy + 5.0f);
            state.stats.hygiene = clampVital(state.stats.hygiene - 4.0f);
            state.stats.careScore += 2;
            awardXp(state, 8);
            startAnim(state, TamaAnimMode::Eating, 2.2f);
            setStatusMessage(state, "FED DATA-CUBE (+28 HNG)");
            break;

        case TamaAction::Play:
            if (state.stats.isSick) {
                setStatusMessage(state, "TOO SICK TO PLAY! HEAL");
                return false;
            }
            if (state.stats.energy < 12.0f) {
                setStatusMessage(state, "LOW ENERGY! SLEEP FIRST");
                return false;
            }
            state.miniGame = TamaMiniGame{};
            state.miniGame.active = true;
            state.miniGame.rngState = 0x9E3779B9u ^ (state.stats.ageSeconds + 1u);
            state.animMode = TamaAnimMode::Playing;
            setStatusMessage(state, "ORBIT CATCH: ,// STEER");
            return true;

        case TamaAction::Clean:
            state.stats.messCount = 0;
            state.stats.hygiene = 100.0f;
            state.stats.happy = clampVital(state.stats.happy + 6.0f);
            state.stats.careScore += 2;
            awardXp(state, 8);
            startAnim(state, TamaAnimMode::Cleaning, 2.0f);
            setStatusMessage(state, "FLOOR PURGED (100% HYG)");
            break;

        case TamaAction::Heal:
            state.stats.isSick = false;
            state.stats.health = clampVital(state.stats.health + 38.0f);
            state.stats.happy = clampVital(state.stats.happy - 4.0f);
            state.stats.careScore += 2;
            awardXp(state, 10);
            startAnim(state, TamaAnimMode::Healing, 2.2f);
            setStatusMessage(state, "MED HELIX APPLIED (+HLT)");
            break;

        case TamaAction::Sleep:
            state.stats.isSleeping = !state.stats.isSleeping;
            if (state.stats.isSleeping) {
                state.animMode = TamaAnimMode::Sleeping;
                setStatusMessage(state, "LIGHTS OFF (RESTORING)");
            } else {
                state.animMode = TamaAnimMode::Idle;
                setStatusMessage(state, "LIGHTS ON (AWAKE)");
            }
            break;

        case TamaAction::Train:
            if (state.stats.energy < 10.0f) {
                setStatusMessage(state, "TOO TIRED TO TRAIN");
                return false;
            }
            state.stats.discipline = clampVital(state.stats.discipline + 14.0f);
            state.stats.energy = clampVital(state.stats.energy - 9.0f);
            state.stats.hunger = clampVital(state.stats.hunger - 5.0f);
            state.stats.careScore += 3;
            awardXp(state, 14);
            startAnim(state, TamaAnimMode::Training, 2.2f);
            setStatusMessage(state, "LOGIC DRILL (+14 DSC)");
            break;

        default:
            return false;
    }

    updateNeedsAttention(state);
    state.sdDirty = true;
    return true;
}

void steerMiniGame(TamaState& state, float deltaX) {
    if (!state.miniGame.active) return;
    state.miniGame.playerX = std::max(-0.88f, std::min(0.88f, state.miniGame.playerX + deltaX));
}

void exitMiniGame(TamaState& state, bool completed) {
    if (!state.miniGame.active) return;
    const uint16_t score = state.miniGame.score;
    state.miniGame.active = false;
    state.animMode = TamaAnimMode::Idle;

    if (completed || score > 0) {
        const float happyGain = std::min(40.0f, 10.0f + static_cast<float>(score) * 0.25f);
        state.stats.happy = clampVital(state.stats.happy + happyGain);
        state.stats.energy = clampVital(state.stats.energy - 12.0f);
        state.stats.hunger = clampVital(state.stats.hunger - 6.0f);
        state.stats.careScore += 3;
        awardXp(state, 10u + (score / 5u));
        if (score > state.stats.highScore) {
            state.stats.highScore = score;
        }
        char msg[40];
        std::snprintf(msg, sizeof(msg), "GAME OVER: %u PTS", static_cast<unsigned>(score));
        setStatusMessage(state, msg);
        state.sdDirty = true;
    } else {
        setStatusMessage(state, "MINI-GAME CANCELLED");
    }
    updateNeedsAttention(state);
}

bool rebirthPet(TamaState& state) {
    if (state.stage != TamaStage::Dead) return false;
    const uint16_t nextGen = static_cast<uint16_t>(state.stats.generation + 1u);
    initNewGame(state, nextGen, state.stats.highScore, state.stats.muted);
    state.sdDirty = true;
    setStatusMessage(state, "REBIRTH! NEW EGG READY");
    return true;
}

void applyOfflineElapsed(TamaState& state, int64_t elapsedSec) {
    if (elapsedSec <= 5 || state.stage == TamaStage::Dead) return;
    const int64_t capped = std::min<int64_t>(elapsedSec, kMaxOfflineSec);
    // Simulate in 30-second chunks at 25% hibernation rate.
    const int64_t steps = capped / 30;
    for (int64_t i = 0; i < steps; ++i) {
        stepOneSecondOfLife(state, 7.5f);
        if (state.stage == TamaStage::Dead) break;
    }
    state.sdDirty = true;
}

void updateTamaImu(TamaImuState& state,
                   float ax,
                   float ay,
                   float az,
                   float gx,
                   float gy,
                   float gz,
                   float dtSec) {
    if (dtSec < 0.001f) dtSec = 0.001f;
    if (dtSec > 0.25f) dtSec = 0.25f;

    const float accelRoll = std::atan2(-ax, std::sqrt(ay * ay + az * az)) * kRadToDeg;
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

    constexpr float kAlpha = 0.85f;
    state.pitchDeg = kAlpha * (state.pitchDeg + gx * dtSec) + (1.0f - kAlpha) * accelPitch;
    state.rollDeg = kAlpha * (state.rollDeg + gy * dtSec) + (1.0f - kAlpha) * accelRoll;

    const float gzClean = (std::fabs(gz) < 1.2f) ? 0.0f : gz;
    state.yawDeg += gzClean * dtSec;
    while (state.yawDeg > 180.0f) state.yawDeg -= 360.0f;
    while (state.yawDeg < -180.0f) state.yawDeg += 360.0f;

    state.swayX = 0.78f * state.swayX + 0.22f * clampedAx;
    state.swayY = 0.78f * state.swayY + 0.22f * clampedAy;
}

void resetTamaImuYaw(TamaImuState& state) {
    state.yawDeg = 0.0f;
}

size_t serializeSaveJson(const TamaState& state, char* outBuf, size_t cap) {
    if (!outBuf || cap == 0) return 0;
    const int n = std::snprintf(
        outBuf,
        cap,
        "{\n"
        "  \"schema\": 1,\n"
        "  \"stage\": %u,\n"
        "  \"branch\": %u,\n"
        "  \"hunger\": %.2f,\n"
        "  \"happy\": %.2f,\n"
        "  \"energy\": %.2f,\n"
        "  \"hygiene\": %.2f,\n"
        "  \"health\": %.2f,\n"
        "  \"discipline\": %.2f,\n"
        "  \"xp\": %lu,\n"
        "  \"level\": %u,\n"
        "  \"careScore\": %ld,\n"
        "  \"ageSeconds\": %lu,\n"
        "  \"generation\": %u,\n"
        "  \"messCount\": %u,\n"
        "  \"isSick\": %s,\n"
        "  \"isSleeping\": %s,\n"
        "  \"muted\": %s,\n"
        "  \"highScore\": %u,\n"
        "  \"lastSavedEpoch\": %lld\n"
        "}\n",
        static_cast<unsigned>(state.stage),
        static_cast<unsigned>(state.branch),
        state.stats.hunger,
        state.stats.happy,
        state.stats.energy,
        state.stats.hygiene,
        state.stats.health,
        state.stats.discipline,
        static_cast<unsigned long>(state.stats.xp),
        static_cast<unsigned>(state.stats.level),
        static_cast<long>(state.stats.careScore),
        static_cast<unsigned long>(state.stats.ageSeconds),
        static_cast<unsigned>(state.stats.generation),
        static_cast<unsigned>(state.stats.messCount),
        state.stats.isSick ? "true" : "false",
        state.stats.isSleeping ? "true" : "false",
        state.stats.muted ? "true" : "false",
        static_cast<unsigned>(state.stats.highScore),
        static_cast<long long>(state.stats.lastSavedEpoch));
    if (n < 0) {
        outBuf[0] = '\0';
        return 0;
    }
    return std::min(static_cast<size_t>(n), cap - 1);
}

bool deserializeSaveJson(const char* json, TamaState& state) {
    if (!json || json[0] == '\0') return false;

    int64_t schema = 0;
    if (!parseIntField(json, "schema", schema) || schema != 1) {
        return false;
    }

    int64_t stageVal = 0;
    int64_t branchVal = 0;
    if (!parseIntField(json, "stage", stageVal)) return false;
    if (stageVal < 0 || stageVal > static_cast<int64_t>(TamaStage::Dead)) return false;

    TamaState loaded{};
    loaded.externalReady = state.externalReady;
    loaded.sdMounted = state.sdMounted;
    loaded.imu = state.imu;
    loaded.stage = static_cast<TamaStage>(stageVal);

    if (parseIntField(json, "branch", branchVal) &&
        branchVal >= 0 && branchVal <= static_cast<int64_t>(TamaBranch::Glitch)) {
        loaded.branch = static_cast<TamaBranch>(branchVal);
    }

    parseFloatField(json, "hunger", loaded.stats.hunger);
    parseFloatField(json, "happy", loaded.stats.happy);
    parseFloatField(json, "energy", loaded.stats.energy);
    parseFloatField(json, "hygiene", loaded.stats.hygiene);
    parseFloatField(json, "health", loaded.stats.health);
    parseFloatField(json, "discipline", loaded.stats.discipline);

    loaded.stats.hunger = clampVital(loaded.stats.hunger);
    loaded.stats.happy = clampVital(loaded.stats.happy);
    loaded.stats.energy = clampVital(loaded.stats.energy);
    loaded.stats.hygiene = clampVital(loaded.stats.hygiene);
    loaded.stats.health = clampVital(loaded.stats.health);
    loaded.stats.discipline = clampVital(loaded.stats.discipline);

    int64_t tmp = 0;
    if (parseIntField(json, "xp", tmp) && tmp >= 0) loaded.stats.xp = static_cast<uint32_t>(tmp);
    if (parseIntField(json, "level", tmp) && tmp >= 1) loaded.stats.level = static_cast<uint16_t>(tmp);
    if (parseIntField(json, "careScore", tmp)) loaded.stats.careScore = static_cast<int32_t>(tmp);
    if (parseIntField(json, "ageSeconds", tmp) && tmp >= 0) loaded.stats.ageSeconds = static_cast<uint32_t>(tmp);
    if (parseIntField(json, "generation", tmp) && tmp >= 1) loaded.stats.generation = static_cast<uint16_t>(tmp);
    if (parseIntField(json, "messCount", tmp) && tmp >= 0 && tmp <= 3) loaded.stats.messCount = static_cast<uint8_t>(tmp);
    if (parseIntField(json, "highScore", tmp) && tmp >= 0) loaded.stats.highScore = static_cast<uint16_t>(tmp);
    if (parseIntField(json, "lastSavedEpoch", tmp) && tmp >= 0) loaded.stats.lastSavedEpoch = tmp;

    parseBoolField(json, "isSick", loaded.stats.isSick);
    parseBoolField(json, "isSleeping", loaded.stats.isSleeping);
    parseBoolField(json, "muted", loaded.stats.muted);

    if (loaded.stage == TamaStage::Dead) {
        loaded.animMode = TamaAnimMode::Dead;
        setStatusMessage(loaded, "MEMORIAL LOADED [R] REBIRTH");
    } else if (loaded.stats.isSleeping) {
        loaded.animMode = TamaAnimMode::Sleeping;
        setStatusMessage(loaded, "SD SAVE LOADED (SLEEP)");
    } else {
        loaded.animMode = TamaAnimMode::Idle;
        setStatusMessage(loaded, "SD SAVE LOADED");
    }

    loaded.sdLoaded = true;
    updateNeedsAttention(loaded);
    state = loaded;
    return true;
}

}  // namespace tamagotchi_app
}  // namespace cardputer_os
