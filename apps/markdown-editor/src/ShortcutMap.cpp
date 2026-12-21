#include "ShortcutMap.h"

namespace cardputer_os {
namespace markdown_editor {

namespace {

bool isAsciiLetter(char c, char lowerTarget) {
    return c == lowerTarget || c == static_cast<char>(lowerTarget - 'a' + 'A');
}

}  // namespace

DecodedShortcut decodeShortcut(const EditorKeyEvent& ev, ShortcutContext context) {
    DecodedShortcut out{};

    // Global Tab display-focus convention (ignored inside modal confirm/filename).
    if (ev.action == EditorKeyAction::Tab) {
        if (context == ShortcutContext::TextEdit || context == ShortcutContext::ReadOnlyNav) {
            out.command = EditorCommand::ToggleFocus;
        }
        return out;
    }

    if (ev.action == EditorKeyAction::Esc) {
        out.command = EditorCommand::Escape;
        return out;
    }

    if (ev.action == EditorKeyAction::Enter) {
        if ((ev.fn || ev.ctrl) &&
            (context == ShortcutContext::TextEdit || context == ShortcutContext::ReadOnlyNav)) {
            out.command = EditorCommand::OpenMenu;
            return out;
        }
        out.command = (context == ShortcutContext::TextEdit)
                          ? EditorCommand::Newline
                          : EditorCommand::Confirm;
        return out;
    }

    if (ev.action == EditorKeyAction::Back) {
        out.command = EditorCommand::Backspace;
        return out;
    }

    if (ev.action == EditorKeyAction::Up) {
        out.command = EditorCommand::MoveUp;
        return out;
    }
    if (ev.action == EditorKeyAction::Down) {
        out.command = EditorCommand::MoveDown;
        return out;
    }
    if (ev.action == EditorKeyAction::Left) {
        out.command = EditorCommand::MoveLeft;
        return out;
    }
    if (ev.action == EditorKeyAction::Right) {
        out.command = EditorCommand::MoveRight;
        return out;
    }

    if (ev.action != EditorKeyAction::Char) {
        return out;
    }

    // Cardputer ADV Fn+Shift/Ctrl fallback: if M5Cardputer shifted a Fn arrow
    // key to its value_second (e.g. ':' / '>' / '<' / '?' / '~'), still handle
    // navigation/Esc safely without inserting punctuation.
    if (ev.fn && !ev.ctrl) {
        if (ev.ch == ';' || ev.ch == ':') { out.command = EditorCommand::MoveUp; return out; }
        if (ev.ch == '.' || ev.ch == '>') { out.command = EditorCommand::MoveDown; return out; }
        if (ev.ch == ',' || ev.ch == '<') { out.command = EditorCommand::MoveLeft; return out; }
        if (ev.ch == '/' || ev.ch == '?') { out.command = EditorCommand::MoveRight; return out; }
        if (ev.ch == '`' || ev.ch == '~') { out.command = EditorCommand::Escape; return out; }
    }

    // Ctrl shortcuts take strict precedence over character insertion.
    // Note: M5Cardputer@1.1.1's Keyboard_Class::updateKeysState() pushes
    // value_second when ctrl is held, so Ctrl+'-' reports '_' and Ctrl+'='
    // reports '+'. Match both primary and secondary symbols for reliability
    // across physical hardware and host/simulated key events.
    if (ev.ctrl) {
        if (context == ShortcutContext::FilenameInput ||
            context == ShortcutContext::DialogConfirm) {
            // Never insert characters when Ctrl is held in modals.
            if (isAsciiLetter(ev.ch, 'c') || ev.ch == '`' || ev.ch == '~') {
                out.command = EditorCommand::Escape;
            }
            return out;
        }

        if (isAsciiLetter(ev.ch, 'n')) {
            out.command = EditorCommand::NewDoc;
        } else if (isAsciiLetter(ev.ch, 'o')) {
            out.command = EditorCommand::OpenDoc;
        } else if (isAsciiLetter(ev.ch, 's')) {
            out.command = ev.shift ? EditorCommand::SaveAsDoc : EditorCommand::SaveDoc;
        } else if (isAsciiLetter(ev.ch, 'p')) {
            out.command = EditorCommand::TogglePreview;
        } else if (isAsciiLetter(ev.ch, 'd')) {
            out.command = EditorCommand::ToggleDual;
        } else if (ev.ch == '-' || ev.ch == '_') {
            out.command = EditorCommand::FontDecrease;
        } else if (ev.ch == '=' || ev.ch == '+') {
            out.command = EditorCommand::FontIncrease;
        } else if (isAsciiLetter(ev.ch, 'm')) {
            out.command = EditorCommand::OpenMenu;
        } else if (isAsciiLetter(ev.ch, 'b')) {
            out.command = EditorCommand::OpenBluetooth;
        } else if (isAsciiLetter(ev.ch, 'w')) {
            out.command = EditorCommand::ToggleCast;
        } else if (isAsciiLetter(ev.ch, 'q')) {
            out.command = EditorCommand::ReturnLauncher;
        } else if (ev.fn && (ev.ch == '`' || ev.ch == '~')) {
            out.command = EditorCommand::Escape;
        }
        // Any unmapped Ctrl combination returns EditorCommand::None so it never
        // leaks stray punctuation into the Markdown buffer.
        return out;
    }

    // Bare navigation keys apply ONLY in read-only / menu / modal contexts,
    // preserving normal punctuation typing in TextEdit and FilenameInput.
    if (context == ShortcutContext::ReadOnlyNav || context == ShortcutContext::DialogConfirm) {
        if (ev.ch == ';') { out.command = EditorCommand::MoveUp; return out; }
        if (ev.ch == '.') { out.command = EditorCommand::MoveDown; return out; }
        if (ev.ch == ',') { out.command = EditorCommand::MoveLeft; return out; }
        if (ev.ch == '/') { out.command = EditorCommand::MoveRight; return out; }
    }

    // Printable ASCII character (includes all Markdown syntax punctuation).
    if (ev.ch >= 0x20 && ev.ch <= 0x7E) {
        out.command = EditorCommand::InsertChar;
        out.ch = ev.ch;
    }
    return out;
}

}  // namespace markdown_editor
}  // namespace cardputer_os
