#pragma once

#include "TamaTypes.h"

namespace cardputer_os {
namespace tamagotchi_app {

// Projects the 3D wireframe Tamagotchi scene (floor grid, creature mesh,
// mess objects, and interactive 3D props/mini-game) sorted back-to-front.
void projectTamaScene3D(const TamaState& state,
                        int cx,
                        int cy,
                        float scale,
                        ProjectedScene3D& out);

}  // namespace tamagotchi_app
}  // namespace cardputer_os
