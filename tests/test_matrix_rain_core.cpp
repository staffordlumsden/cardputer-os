#include <cassert>
#include <cstdio>
#include <cstring>

#include "MatrixLockModel.h"

using namespace cardputer_os;
using namespace cardputer_os::matrix_rain_app;

namespace {

KeyEvent keyChar(char ch, bool repeat = false) {
    KeyEvent ev;
    ev.action = KeyAction::Char;
    ev.ch = ch;
    ev.isRepeat = repeat;
    return ev;
}

KeyEvent keyAction(KeyAction action, bool repeat = false) {
    KeyEvent ev;
    ev.action = action;
    ev.isRepeat = repeat;
    return ev;
}

}  // namespace

int main() {
    // 1. Matrix rain seeds, ticks, respawns, and stays in bounds across 1000 frames.
    MatrixRainState rain;
    rain.reset(kMaxCols, kMaxRows, 0x12345678u);
    for (int frame = 0; frame < 1000; ++frame) {
        rain.tick(kMaxCols, kMaxRows);
        for (int c = 0; c < kMaxCols; ++c) {
            for (int r = 0; r < kMaxRows; ++r) {
                const uint8_t inten = rain.intensityAt(c, r);
                assert(inten <= 3);
                const char g = rain.glyphAt(c, r);
                assert(g >= 33 && g <= 126);
            }
        }
    }
    assert(rain.respawnCount > 500);

    // 2. Non-digit keys (including Q, Esc, Enter) NEVER unlock the lock screen.
    PinLockState pin;
    pin.reset();
    assert(!pin.unlocked);
    assert(pin.handleKey(keyChar('q'), 100) == PinEventResult::Ignored);
    assert(pin.handleKey(keyChar('Q'), 110) == PinEventResult::Ignored);
    assert(pin.handleKey(keyAction(KeyAction::Esc), 120) == PinEventResult::Ignored);
    assert(pin.handleKey(keyAction(KeyAction::Enter), 130) == PinEventResult::Ignored);
    assert(!pin.unlocked);

    // 3. Typing partial digits shows compact [****]-style slots, Back removes last, Esc clears.
    assert(pin.handleKey(keyChar('0'), 200) == PinEventResult::Updated);
    assert(pin.handleKey(keyChar('1'), 220) == PinEventResult::Updated);
    char masked[16] = {0};
    pin.formatMasked(masked, sizeof(masked));
    assert(std::strcmp(masked, "[**__]") == 0);

    assert(pin.handleKey(keyAction(KeyAction::Back), 240) == PinEventResult::Updated);
    pin.formatMasked(masked, sizeof(masked));
    assert(std::strcmp(masked, "[*___]") == 0);

    assert(pin.handleKey(keyAction(KeyAction::Esc), 260) == PinEventResult::Updated);
    assert(pin.count == 0);
    pin.formatMasked(masked, sizeof(masked));
    assert(std::strcmp(masked, "[____]") == 0);
    assert(!pin.unlocked);

    // 4. Wrong 4-digit PIN rejects, triggers wrong flash lockout, then clears.
    assert(pin.handleKey(keyChar('1'), 1000) == PinEventResult::Updated);
    assert(pin.handleKey(keyChar('2'), 1010) == PinEventResult::Updated);
    assert(pin.handleKey(keyChar('3'), 1020) == PinEventResult::Updated);
    assert(pin.handleKey(keyChar('4'), 1030) == PinEventResult::WrongPin);
    assert(pin.wrongActive);
    assert(!pin.unlocked);
    assert(pin.count == 0);

    // Keys during wrong-PIN flash are ignored.
    assert(pin.handleKey(keyChar('0'), 1200) == PinEventResult::Ignored);
    assert(pin.wrongActive);

    // After flash expires, update clears wrongActive.
    assert(pin.update(1030 + kWrongPinFlashMs));
    assert(!pin.wrongActive);

    // 5. Idle timeout clears abandoned partial PIN entry.
    assert(pin.handleKey(keyChar('0'), 3000) == PinEventResult::Updated);
    assert(pin.count == 1);
    assert(!pin.update(3000 + kPinIdleTimeoutMs - 1));
    assert(pin.count == 1);
    assert(pin.update(3000 + kPinIdleTimeoutMs));
    assert(pin.count == 0);

    // 6. Key repeat is ignored so holding '0' does not auto-unlock.
    assert(pin.handleKey(keyChar('0', false), 9000) == PinEventResult::Updated);
    assert(pin.handleKey(keyChar('0', true), 9050) == PinEventResult::Ignored);
    assert(pin.count == 1);

    // 7. Typing the remaining three '0's unlocks immediately on the 4th digit and formats [****].
    assert(pin.handleKey(keyChar('0', false), 9100) == PinEventResult::Updated);
    assert(pin.handleKey(keyChar('0', false), 9150) == PinEventResult::Updated);
    assert(pin.handleKey(keyChar('0', false), 9200) == PinEventResult::Unlocked);
    assert(pin.unlocked);
    pin.formatMasked(masked, sizeof(masked));
    assert(std::strcmp(masked, "[****]") == 0);

    std::printf("Matrix Rain C++ host tests passed!\n");
    return 0;
}
