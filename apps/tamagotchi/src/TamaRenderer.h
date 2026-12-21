#pragma once

#include <M5GFX.h>
#include <cstdint>

#include "TamaTypes.h"

namespace cardputer_os {
namespace tamagotchi_app {

class TamaRenderer {
public:
    TamaRenderer() = default;
    ~TamaRenderer();

    void begin();
    void invalidateAll();

    void renderExternal(LovyanGFX& d, const TamaState& state);
    void renderInternal(LovyanGFX& d, const TamaState& state);

private:
    void drawExternalStaticChrome(LovyanGFX& d, const TamaState& state);
    void drawInternalStaticChrome(LovyanGFX& d);
    void render3DIntoSprite(LGFX_Sprite& sp,
                            const TamaState& state,
                            float scale,
                            bool showMiniGameHud,
                            bool showAnatomyLabels = false);
    struct ExtCache {
        bool initialized = false;
        TamaViewMode prevMode = TamaViewMode::Normal;
        uint8_t prevHelpPage = 255;
        char prevHeader[48] = {0};
        char prevStatus[42] = {0};
        char prevFooter[56] = {0};
        int prevBars[6] = {-1, -1, -1, -1, -1, -1};
        int prevAction = -1;
        char prevMeta[48] = {0};
    };

    void renderHelpExternal(LovyanGFX& d, const TamaState& state, ExtCache& cache);
    void renderFullScreenExternal(LovyanGFX& d, const TamaState& state, ExtCache& cache);
    void drawVitalBar(LovyanGFX& d,
                      int x,
                      int y,
                      int w,
                      int h,
                      int pct,
                      bool alertLow);

    LGFX_Sprite extSprite_{};
    LGFX_Sprite intSprite_{};
    LGFX_Sprite fullSprite_{};
    bool extSpriteReady_ = false;
    bool intSpriteReady_ = false;
    bool fullSpriteReady_ = false;

    const void* extSurfaces_[2] = {nullptr, nullptr};
    ExtCache extCaches_[2]{};
    ExtCache& extCacheFor(const LovyanGFX& d);

    bool intInit_ = false;
    TamaViewMode prevIntMode_ = TamaViewMode::Normal;

    char prevIntHeader_[42] = {0};
    char prevIntStatus_[42] = {0};
    int prevIntBars_[6] = {-1, -1, -1, -1, -1, -1};
    int prevIntAction_ = -1;
};

}  // namespace tamagotchi_app
}  // namespace cardputer_os
