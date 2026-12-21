#include "HidKeyDecoder.h"

#include <cstdio>
#include <cstring>

using namespace cardputer_os;

namespace {

int gFailures = 0;

void expect(bool cond, const char* msg, int line) {
    if (!cond) {
        std::fprintf(stderr, "FAIL line %d: %s\n", line, msg);
        ++gFailures;
    }
}

#define CHECK(cond) expect((cond), #cond, __LINE__)

void testBasicLettersShiftAndCapsLock() {
    HidKeyDecoder dec;
    KeyEvent evs[6];

    // Press 'g' (HID usage 0x0A), no modifiers.
    const uint8_t repG[8] = {0x00, 0x00, 0x0A, 0, 0, 0, 0, 0};
    CHECK(dec.decodeReport(repG, sizeof(repG), evs, 6) == 1);
    CHECK(evs[0].action == KeyAction::Char && evs[0].ch == 'g' && !evs[0].shift && !evs[0].ctrl);

    // Same report repeated while held must NOT emit a duplicate press; hasHeldKey reports 'g'.
    CHECK(dec.decodeReport(repG, sizeof(repG), evs, 6) == 0);
    KeyEvent held{};
    CHECK(dec.hasHeldKey(held) && held.action == KeyAction::Char && held.ch == 'g');

    // Release all keys.
    const uint8_t repEmpty[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    CHECK(dec.decodeReport(repEmpty, sizeof(repEmpty), evs, 6) == 0);
    CHECK(!dec.hasHeldKey(held));

    // Left Shift (0x02) + 'g' -> 'G'.
    const uint8_t repShiftG[8] = {0x02, 0x00, 0x0A, 0, 0, 0, 0, 0};
    CHECK(dec.decodeReport(repShiftG, sizeof(repShiftG), evs, 6) == 1);
    CHECK(evs[0].action == KeyAction::Char && evs[0].ch == 'G' && evs[0].shift);

    // Toggle Caps Lock (0x39), then press 'a' (0x04) -> 'A'.
    const uint8_t repCaps[8] = {0x00, 0x00, 0x39, 0, 0, 0, 0, 0};
    CHECK(dec.decodeReport(repCaps, sizeof(repCaps), evs, 6) == 0);
    CHECK(dec.capsLock());
    CHECK(dec.decodeReport(repEmpty, sizeof(repEmpty), evs, 6) == 0);

    const uint8_t repA[8] = {0x00, 0x00, 0x04, 0, 0, 0, 0, 0};
    CHECK(dec.decodeReport(repA, sizeof(repA), evs, 6) == 1);
    CHECK(evs[0].action == KeyAction::Char && evs[0].ch == 'A');
}

void testCtrlShortcutsAndSpecialKeys() {
    HidKeyDecoder dec;
    KeyEvent evs[6];

    // Ctrl + O (0x12) for Markdown Editor open file -> lowercase 'o' with ctrl=true.
    const uint8_t repCtrlO[8] = {0x01, 0x00, 0x12, 0, 0, 0, 0, 0};
    CHECK(dec.decodeReport(repCtrlO, sizeof(repCtrlO), evs, 6) == 1);
    CHECK(evs[0].action == KeyAction::Char && evs[0].ch == 'o' && evs[0].ctrl);

    // Ctrl + S (0x16) for Markdown Editor save -> lowercase 's' with ctrl=true.
    const uint8_t repCtrlS[8] = {0x01, 0x00, 0x16, 0, 0, 0, 0, 0};
    CHECK(dec.decodeReport(repCtrlS, sizeof(repCtrlS), evs, 6) == 1);
    CHECK(evs[0].action == KeyAction::Char && evs[0].ch == 's' && evs[0].ctrl);

    // PageUp (0x4B) -> Fn+Up (Terminal scrollback up).
    const uint8_t repPgUp[8] = {0x00, 0x00, 0x4B, 0, 0, 0, 0, 0};
    CHECK(dec.decodeReport(repPgUp, sizeof(repPgUp), evs, 6) == 1);
    CHECK(evs[0].action == KeyAction::Up && evs[0].fn);

    // F1 (0x3A) -> Fn+Enter (App menu in Terminal & Markdown Editor).
    const uint8_t repF1[8] = {0x00, 0x00, 0x3A, 0, 0, 0, 0, 0};
    CHECK(dec.decodeReport(repF1, sizeof(repF1), evs, 6) == 1);
    CHECK(evs[0].action == KeyAction::Enter && evs[0].fn);

    // 9-byte report with leading Report ID = 0x01, Shift + '1' -> '!'.
    const uint8_t rep9[9] = {0x01, 0x02, 0x00, 0x1E, 0, 0, 0, 0, 0};
    CHECK(dec.decodeReport(rep9, sizeof(rep9), evs, 6) == 1);
    CHECK(evs[0].action == KeyAction::Char && evs[0].ch == '!' && evs[0].shift);

    // Rollover error frame (0x01) must be ignored cleanly.
    const uint8_t repErr[8] = {0x00, 0x00, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01};
    CHECK(dec.decodeReport(repErr, sizeof(repErr), evs, 6) == 0);
}

}  // namespace

int main() {
    testBasicLettersShiftAndCapsLock();
    testCtrlShortcutsAndSpecialKeys();

    if (gFailures != 0) {
        std::fprintf(stderr, "HID Key Decoder C++ host tests FAILED (%d failures)\n", gFailures);
        return 1;
    }
    std::printf("HID Key Decoder C++ host tests passed!\n");
    return 0;
}
