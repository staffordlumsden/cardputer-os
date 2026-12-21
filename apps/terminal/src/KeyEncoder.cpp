#include "KeyEncoder.h"

namespace terminal_app {

namespace {

void setSeq(EncodedKeyOutput& out, const char* seq, size_t len) {
    out.length = (len <= sizeof(out.bytes)) ? len : sizeof(out.bytes);
    for (size_t i = 0; i < out.length; ++i) {
        out.bytes[i] = static_cast<uint8_t>(seq[i]);
    }
}

void setByte(EncodedKeyOutput& out, uint8_t b) {
    out.bytes[0] = b;
    out.length = 1;
}

}  // namespace

EncodedKeyOutput KeyEncoder::encodeTerminalKey(const TerminalKeyInput& ev,
                                               const TerminalSettings& settings,
                                               bool appCursorKeys,
                                               bool altScreenActive) {
    EncodedKeyOutput out{};

    if (ev.action == KeyInputAction::None) {
        return out;
    }

    // Persistent local text zoom. Accept shifted and unshifted forms because
    // keyboard firmware/layouts may report either member of each key pair.
    if (ev.action == KeyInputAction::Char && ev.ctrl &&
        (ev.ch == '-' || ev.ch == '_' || ev.ch == '=' || ev.ch == '+')) {
        if (ev.isRepeat) {
            out.suppressedRepeat = true;
            return out;
        }
        out.localAction = (ev.ch == '-' || ev.ch == '_')
                              ? LocalKeyAction::TextSmaller
                              : LocalKeyAction::TextLarger;
        return out;
    }

    // Local command chord: Fn+Enter (or Ctrl+Enter) opens the local command menu.
    if (ev.action == KeyInputAction::Enter && (ev.fn || ev.ctrl)) {
        if (ev.isRepeat) {
            out.suppressedRepeat = true;
            return out;
        }
        out.localAction = LocalKeyAction::OpenLocalMenu;
        return out;
    }

    // Display focus toggle inside active terminal: Fn+Tab or Ctrl+Tab.
    // Bare Tab reaches the remote shell for tab completion.
    if (ev.action == KeyInputAction::Tab && (ev.fn || ev.ctrl)) {
        if (ev.isRepeat) {
            out.suppressedRepeat = true;
            return out;
        }
        out.localAction = LocalKeyAction::ToggleFocus;
        return out;
    }

    // Remote Up/Down arrows (bash history / line navigation):
    // Ctrl+; / Ctrl+. (2-key, M5Cardputer shifts these to ':' / '>') or Ctrl+Fn+; / Ctrl+Fn+.
    if (ev.ctrl) {
        if (ev.action == KeyInputAction::Up ||
            (ev.action == KeyInputAction::Char && (ev.ch == ';' || ev.ch == ':'))) {
            setSeq(out, appCursorKeys ? "\x1bOA" : "\x1b[A", 3);
            return out;
        }
        if (ev.action == KeyInputAction::Down ||
            (ev.action == KeyInputAction::Char && (ev.ch == '.' || ev.ch == '>'))) {
            setSeq(out, appCursorKeys ? "\x1bOB" : "\x1b[B", 3);
            return out;
        }
        if (ev.action == KeyInputAction::Left) {
            out.localAction = LocalKeyAction::PanLeft;
            return out;
        }
        if (ev.action == KeyInputAction::Right) {
            out.localAction = LocalKeyAction::PanRight;
            return out;
        }
    }

    // Fn + Up/Down (Fn+; / Fn+.): local scrollback on the primary shell screen,
    // or remote Up/Down arrows inside full-screen alt-screen apps (nano/vim/less).
    if (ev.action == KeyInputAction::Up) {
        if (!altScreenActive) {
            out.localAction = LocalKeyAction::ScrollUp;
            return out;
        }
        setSeq(out, appCursorKeys ? "\x1bOA" : "\x1b[A", 3);
        return out;
    }
    if (ev.action == KeyInputAction::Down) {
        if (!altScreenActive) {
            out.localAction = LocalKeyAction::ScrollDown;
            return out;
        }
        setSeq(out, appCursorKeys ? "\x1bOB" : "\x1b[B", 3);
        return out;
    }
    if (ev.action == KeyInputAction::Right) {
        setSeq(out, appCursorKeys ? "\x1bOC" : "\x1b[C", 3);
        return out;
    }
    if (ev.action == KeyInputAction::Left) {
        setSeq(out, appCursorKeys ? "\x1bOD" : "\x1b[D", 3);
        return out;
    }

    // Backspace supports repeat for ergonomic line editing.
    if (ev.action == KeyInputAction::Back) {
        setByte(out, settings.backspaceMode == BackspaceMode::Del ? 0x7Fu : 0x08u);
        return out;
    }

    // Suppress repeat on Enter, Tab, Esc to avoid flooding remote commands.
    if (ev.action == KeyInputAction::Enter) {
        if (ev.isRepeat) {
            out.suppressedRepeat = true;
            return out;
        }
        if (settings.enterMode == EnterMode::CrLf) {
            setSeq(out, "\r\n", 2);
        } else {
            setByte(out, '\r');
        }
        return out;
    }

    if (ev.action == KeyInputAction::Tab) {
        if (ev.isRepeat) {
            out.suppressedRepeat = true;
            return out;
        }
        setByte(out, 0x09u);
        return out;
    }

    if (ev.action == KeyInputAction::Esc) {
        if (ev.isRepeat) {
            out.suppressedRepeat = true;
            return out;
        }
        setByte(out, 0x1Bu);
        return out;
    }

    if (ev.action == KeyInputAction::Char) {
        const uint8_t ch = static_cast<uint8_t>(ev.ch);
        if (ev.ctrl) {
            if (ev.isRepeat) {
                out.suppressedRepeat = true;
                return out;
            }
            if (ch >= 'a' && ch <= 'z') {
                setByte(out, static_cast<uint8_t>(ch - 'a' + 1));
                return out;
            }
            if (ch >= 'A' && ch <= 'Z') {
                setByte(out, static_cast<uint8_t>(ch - 'A' + 1));
                return out;
            }
            switch (ev.ch) {
                case '@':
                case ' ':
                case '2':
                    setByte(out, 0x00u);
                    return out;
                case '[':
                case '3':
                    setByte(out, 0x1Bu);
                    return out;
                case '\\':
                case '4':
                    setByte(out, 0x1Cu);
                    return out;
                case ']':
                case '5':
                    setByte(out, 0x1Du);
                    return out;
                case '^':
                case '6':
                    setByte(out, 0x1Eu);
                    return out;
                case '_':
                case '-':
                case '7':
                    setByte(out, 0x1Fu);
                    return out;
                case '?':
                case '8':
                    setByte(out, 0x7Fu);
                    return out;
                default:
                    return out;
            }
        }

        // Ordinary printable ASCII (including punctuation , . ; / `) passes through verbatim.
        if (ch >= 0x20u && ch <= 0x7Eu) {
            setByte(out, ch);
            return out;
        }
    }

    return out;
}

}  // namespace terminal_app
