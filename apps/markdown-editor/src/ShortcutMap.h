#pragma once

#include "EditorTypes.h"

namespace cardputer_os {
namespace markdown_editor {

enum class ShortcutContext : uint8_t {
    TextEdit = 0,       // Editing document body (punctuation types characters)
    ReadOnlyNav = 1,    // Preview / Menu / File Browser (bare ; . , / navigate)
    FilenameInput = 2,  // Filename entry dialog (punctuation types characters)
    DialogConfirm = 3,  // Yes/No confirmation modal
};

enum class EditorCommand : uint8_t {
    None = 0,
    InsertChar,
    Newline,
    Backspace,
    MoveUp,
    MoveDown,
    MoveLeft,
    MoveRight,
    ToggleFocus,
    Escape,
    Confirm,
    NewDoc,
    OpenDoc,
    SaveDoc,
    SaveAsDoc,
    TogglePreview,
    ToggleDual,
    FontDecrease,
    FontIncrease,
    OpenMenu,
    OpenBluetooth,
    ToggleCast,
    ReturnLauncher,
};

struct DecodedShortcut {
    EditorCommand command = EditorCommand::None;
    char ch = '\0';
};

// Decodes Cardputer ADV keyboard events according to M5Cardputer@1.1.1's real
// key matrix behavior, where holding Ctrl shifts value_first -> value_second
// (e.g. Ctrl+'-' reports '_', Ctrl+'=' reports '+', Ctrl+'n' reports 'N').
DecodedShortcut decodeShortcut(const EditorKeyEvent& ev, ShortcutContext context);

}  // namespace markdown_editor
}  // namespace cardputer_os
