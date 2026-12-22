#pragma once

#include <M5Cardputer.h>
#include <cstdint>

#include "GameTypes.h"

namespace yssy {

// Non-blocking chiptune SFX sequencer driven from loop() — zero delay() calls!
class SoundEngine {
public:
    static constexpr int kMaxSteps = 10;

    struct Step {
        float freqHz;
        uint16_t durMs;
        uint16_t gapMs;
    };

    void begin() {
        M5Cardputer.Speaker.setVolume(88);
        active_ = false;
        stepCount_ = 0;
        stepIdx_ = 0;
    }

    void setMuted(bool m) {
        muted_ = m;
        if (muted_) {
            M5Cardputer.Speaker.stop();
            active_ = false;
        }
    }

    void play(GameState::AudioEvent ev, uint8_t arg = 0) {
        if (muted_ || ev == GameState::SfxNone) return;

        switch (ev) {
            case GameState::SfxStart: {
                // Crisp 16-bit takeoff major-9 arpeggio
                const Step seq[] = {
                    {392.0f, 55, 10}, {493.9f, 55, 10},
                    {587.3f, 55, 10}, {784.0f, 80, 12},
                    {987.8f, 140, 0}
                };
                startSeq(seq, 5);
                break;
            }
            case GameState::SfxCargo: {
                // Rising pitch with combo level!
                const float base = 523.3f + (arg > 1 ? (arg - 1) * 85.0f : 0.0f);
                const Step seq[] = {
                    {base, 42, 8},
                    {base * 1.25f, 65, 0}
                };
                startSeq(seq, 2);
                break;
            }
            case GameState::SfxFuel: {
                const Step seq[] = {
                    {440.0f, 45, 6}, {554.4f, 45, 6}, {659.3f, 75, 0}
                };
                startSeq(seq, 3);
                break;
            }
            case GameState::SfxRing: {
                // Horology chime! Crisp bell-like high fifth
                const Step seq[] = {
                    {880.0f, 50, 6}, {1318.5f, 95, 0}
                };
                startSeq(seq, 2);
                break;
            }
            case GameState::SfxFlare: {
                // Dazzling pulse sweep
                const Step seq[] = {
                    {1200.0f, 25, 4}, {900.0f, 28, 4},
                    {620.0f, 35, 4},  {410.0f, 50, 0}
                };
                startSeq(seq, 4);
                break;
            }
            case GameState::SfxHit: {
                const Step seq[] = {
                    {210.0f, 55, 8}, {135.0f, 75, 8}, {92.0f, 95, 0}
                };
                startSeq(seq, 3);
                break;
            }
            case GameState::SfxThunder: {
                const Step seq[] = {
                    {185.0f, 35, 10}, {110.0f, 55, 10}, {75.0f, 80, 0}
                };
                startSeq(seq, 3);
                break;
            }
            case GameState::SfxTouchdown: {
                // Triumphant YSSY runway touchdown fanfare
                const Step seq[] = {
                    {523.3f, 65, 12}, {659.3f, 65, 12},
                    {784.0f, 65, 12}, {1046.5f, 180, 0}
                };
                startSeq(seq, 4);
                break;
            }
            case GameState::SfxGameOver: {
                const Step seq[] = {
                    {392.0f, 95, 18}, {349.2f, 95, 18},
                    {311.1f, 110, 18}, {261.6f, 240, 0}
                };
                startSeq(seq, 4);
                break;
            }
            case GameState::SfxPause: {
                const Step seq[] = {
                    {659.3f, 35, 12}, {493.9f, 45, 0}
                };
                startSeq(seq, 2);
                break;
            }
            default:
                break;
        }
    }

    void update(uint32_t nowMs) {
        if (!active_ || muted_) return;
        if (nowMs >= nextStepMs_) {
            ++stepIdx_;
            if (stepIdx_ >= stepCount_) {
                active_ = false;
                return;
            }
            triggerCurrent(nowMs);
        }
    }

private:
    void startSeq(const Step* steps, int count) {
        if (count > kMaxSteps) count = kMaxSteps;
        for (int i = 0; i < count; ++i) {
            steps_[i] = steps[i];
        }
        stepCount_ = count;
        stepIdx_ = 0;
        active_ = true;
        triggerCurrent(millis());
    }

    void triggerCurrent(uint32_t nowMs) {
        const Step& s = steps_[stepIdx_];
        if (s.freqHz > 0.0f) {
            M5Cardputer.Speaker.tone(s.freqHz, s.durMs);
        }
        nextStepMs_ = nowMs + s.durMs + s.gapMs;
    }

    Step steps_[kMaxSteps]{};
    int stepCount_ = 0;
    int stepIdx_ = 0;
    bool active_ = false;
    bool muted_ = false;
    uint32_t nextStepMs_ = 0;
};

} // namespace yssy
