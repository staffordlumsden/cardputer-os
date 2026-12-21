#pragma once

#include <cstddef>
#include <cstdint>

#include "TamaTypes.h"

namespace cardputer_os {
namespace tamagotchi_app {

const char* stageLabel(TamaStage stage);
const char* branchLabel(TamaBranch branch);
const char* actionLabel(TamaAction action);

void initNewGame(TamaState& state,
                 uint16_t generation = 1,
                 uint16_t highScore = 0,
                 bool muted = false);

void setStatusMessage(TamaState& state, const char* msg);

// Advances simulation, vital decay, evolution, and mini-game physics by dtSec.
void tickSimulation(TamaState& state, float dtSec);

// Executes a care action (Feed, Play, Clean, Heal, Sleep, Train).
// Returns true if state changed and should be saved.
bool performAction(TamaState& state, TamaAction action);

// Steers the pet during the 3D mini-game (-1.0 = left, +1.0 = right).
void steerMiniGame(TamaState& state, float deltaX);
void exitMiniGame(TamaState& state, bool completed);

// Triggers rebirth when Stage == Dead, incrementing generation & keeping highScore.
bool rebirthPet(TamaState& state);

// Applies bounded offline elapsed time (seconds) loaded from SD save.
void applyOfflineElapsed(TamaState& state, int64_t elapsedSec);

// Updates pitch, roll, yaw and sway from BMI270 accel (g) & gyro (dps).
void updateTamaImu(TamaImuState& state,
                   float ax,
                   float ay,
                   float az,
                   float gx,
                   float gy,
                   float gz,
                   float dtSec);
void resetTamaImuYaw(TamaImuState& state);

// Pure C++ deterministic JSON save/load for SD persistence (/data/tamagotchi/save.json).
size_t serializeSaveJson(const TamaState& state, char* outBuf, size_t cap);
bool deserializeSaveJson(const char* json, TamaState& state);

}  // namespace tamagotchi_app
}  // namespace cardputer_os
