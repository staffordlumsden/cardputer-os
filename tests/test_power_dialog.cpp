#include <cassert>
#include <cstdio>

#include "PowerDialogState.h"

using adv_console_ui::PowerDialogAction;
using adv_console_ui::PowerDialogChoice;
using adv_console_ui::PowerDialogState;
using cardputer_os::KeyAction;
using cardputer_os::KeyEvent;

namespace {

KeyEvent makeKey(KeyAction action, char ch = 0) {
    KeyEvent ev;
    ev.action = action;
    ev.ch = ch;
    return ev;
}

}  // namespace

int main() {
    PowerDialogState dialog;

    // Default destructive action is Cancel ([No]) per PHOSPHOR/83.
    assert(dialog.isNoSelected());
    assert(!dialog.isYesSelected());

    // Pressing Enter on default [No] cancels back to ADV Console.
    assert(dialog.handleKey(makeKey(KeyAction::Enter)) == PowerDialogAction::Cancel);
    assert(dialog.isNoSelected());

    // Pressing Right or '/' while on [No] clamps to [No] (no bounce).
    assert(dialog.handleKey(makeKey(KeyAction::Right)) == PowerDialogAction::None);
    assert(dialog.handleKey(makeKey(KeyAction::Char, '/')) == PowerDialogAction::None);
    assert(dialog.isNoSelected());

    // Pressing Left or bare ',' selects [Yes].
    assert(dialog.handleKey(makeKey(KeyAction::Char, ',')) == PowerDialogAction::Changed);
    assert(dialog.isYesSelected());
    assert(!dialog.isNoSelected());

    // Pressing Left again clamps to [Yes].
    assert(dialog.handleKey(makeKey(KeyAction::Left)) == PowerDialogAction::None);
    assert(dialog.isYesSelected());

    // Pressing Enter on [Yes] confirms shutdown.
    assert(dialog.handleKey(makeKey(KeyAction::Enter)) == PowerDialogAction::ConfirmShutdown);

    // Pressing Esc or Back cancels even when [Yes] is selected.
    assert(dialog.handleKey(makeKey(KeyAction::Esc)) == PowerDialogAction::Cancel);
    assert(dialog.handleKey(makeKey(KeyAction::Back)) == PowerDialogAction::Cancel);

    // Pressing Right or '/' returns focus to [No].
    assert(dialog.handleKey(makeKey(KeyAction::Char, '/')) == PowerDialogAction::Changed);
    assert(dialog.isNoSelected());

    // Up/Down/';'/'.' toggles between [No] and [Yes].
    assert(dialog.handleKey(makeKey(KeyAction::Char, ';')) == PowerDialogAction::Changed);
    assert(dialog.isYesSelected());
    assert(dialog.handleKey(makeKey(KeyAction::Char, '.')) == PowerDialogAction::Changed);
    assert(dialog.isNoSelected());

    // Reset restores safe [No] default.
    assert(dialog.handleKey(makeKey(KeyAction::Left)) == PowerDialogAction::Changed);
    assert(dialog.isYesSelected());
    dialog.reset();
    assert(dialog.isNoSelected());

    // Unrelated character keys are ignored.
    assert(dialog.handleKey(makeKey(KeyAction::Char, 'y')) == PowerDialogAction::None);
    assert(dialog.handleKey(makeKey(KeyAction::Char, 'n')) == PowerDialogAction::None);
    assert(dialog.isNoSelected());

    std::printf("Power Dialog C++ host tests passed!\n");
    return 0;
}
