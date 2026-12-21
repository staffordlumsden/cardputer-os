#include <cassert>
#include <cstdio>
#include <cstring>

#include "Tama3D.h"
#include "TamaEngine.h"

using namespace cardputer_os::tamagotchi_app;

int main() {
    // 1. Egg hatching & evolution
    TamaState s;
    initNewGame(s, 1, 0, false);
    assert(s.stage == TamaStage::Egg);
    for (int i = 0; i < 4; ++i) {
        performAction(s, TamaAction::Feed);  // warms egg +5s each
    }
    assert(s.stage == TamaStage::Sprout);

    // 2. Feeding, training, cleaning, healing, sleeping
    s.stats.hunger = 40.0f;
    assert(performAction(s, TamaAction::Feed));
    assert(s.stats.hunger > 65.0f);
    assert(s.animMode == TamaAnimMode::Eating);

    s.stats.messCount = 2;
    s.stats.hygiene = 30.0f;
    assert(performAction(s, TamaAction::Clean));
    assert(s.stats.messCount == 0);
    assert(s.stats.hygiene == 100.0f);

    s.stats.isSick = true;
    s.stats.health = 45.0f;
    assert(performAction(s, TamaAction::Heal));
    assert(!s.stats.isSick);
    assert(s.stats.health > 80.0f);

    assert(performAction(s, TamaAction::Train));
    assert(s.stats.discipline > 60.0f);

    // 3. Mini-game start, steer, and completion
    assert(performAction(s, TamaAction::Play));
    assert(s.miniGame.active);
    steerMiniGame(s, 0.35f);
    assert(s.miniGame.playerX > 0.30f);
    s.miniGame.score = 40;
    exitMiniGame(s, true);
    assert(!s.miniGame.active);
    assert(s.stats.highScore == 40);

    // 4. 3D wireframe projection produces depth-sorted bounded edges
    ProjectedScene3D scene{};
    projectTamaScene3D(s, 73, 97, 46.0f, scene);
    assert(scene.edgeCount > 15 && scene.edgeCount <= kMaxWireEdges);
    for (size_t i = 1; i < scene.edgeCount; ++i) {
        assert(scene.edges[i - 1].depth <= scene.edges[i].depth + 1e-5f);
    }

    // 5. SD JSON round-trip persistence
    s.stats.generation = 3;
    s.stats.ageSeconds = 250;
    s.stats.lastSavedEpoch = 1796500000;
    char jsonBuf[768];
    const size_t n = serializeSaveJson(s, jsonBuf, sizeof(jsonBuf));
    assert(n > 50);

    TamaState loaded;
    assert(deserializeSaveJson(jsonBuf, loaded));
    assert(loaded.sdLoaded);
    assert(loaded.stats.generation == 3);
    assert(loaded.stats.ageSeconds == 250);
    assert(loaded.stats.highScore == 40);
    assert(loaded.stats.lastSavedEpoch == 1796500000);

    // 6. Rebirth preserves generation & high score
    loaded.stage = TamaStage::Dead;
    assert(rebirthPet(loaded));
    assert(loaded.stage == TamaStage::Egg);
    assert(loaded.stats.generation == 4);
    assert(loaded.stats.highScore == 40);

    std::printf("Tamagotchi App C++ host tests passed!\n");
    return 0;
}
