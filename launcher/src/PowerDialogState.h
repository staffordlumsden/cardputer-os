#pragma once

#include <cstdint>

#include "KeyEvent.h"

namespace adv_console_ui {

enum class PowerDialogChoice : uint8_t {
    Yes = 0,
    No = 1,
};

enum class PowerDialogAction : uint8_t {
    None = 0,
    Changed,
    Cancel,
    ConfirmShutdown,
};

struct PowerDialogState {
    // PHOSPHOR/83: default destructive action is Cancel ([No]).
    PowerDialogChoice choice = PowerDialogChoice::No;

    void reset() { choice = PowerDialogChoice::No; }

    bool isYesSelected() const { return choice == PowerDialogChoice::Yes; }
    bool isNoSelected() const { return choice == PowerDialogChoice::No; }

    PowerDialogAction handleKey(const cardputer_os::KeyEvent& event) {
        using cardputer_os::KeyAction;
        if (event.action == KeyAction::Esc || event.action == KeyAction::Back) {
            return PowerDialogAction::Cancel;
        }
        const bool moveLeft = event.action == KeyAction::Left ||
                              (event.action == KeyAction::Char && event.ch == ',');
        const bool moveRight = event.action == KeyAction::Right ||
                               (event.action == KeyAction::Char && event.ch == '/');
        const bool toggle = event.action == KeyAction::Up ||
                            event.action == KeyAction::Down ||
                            (event.action == KeyAction::Char &&
                             (event.ch == ';' || event.ch == '.'));
        if (moveLeft) {
            if (choice != PowerDialogChoice::Yes) {
                choice = PowerDialogChoice::Yes;
                return PowerDialogAction::Changed;
            }
            return PowerDialogAction::None;
        }
        if (moveRight) {
            if (choice != PowerDialogChoice::No) {
                choice = PowerDialogChoice::No;
                return PowerDialogAction::Changed;
            }
            return PowerDialogAction::None;
        }
        if (toggle) {
            choice = (choice == PowerDialogChoice::Yes) ? PowerDialogChoice::No
                                                        : PowerDialogChoice::Yes;
            return PowerDialogAction::Changed;
        }
        if (event.action == KeyAction::Enter) {
            return (choice == PowerDialogChoice::Yes)
                       ? PowerDialogAction::ConfirmShutdown
                       : PowerDialogAction::Cancel;
        }
        return PowerDialogAction::None;
    }
};

}  // namespace adv_console_ui
