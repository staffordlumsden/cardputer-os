#include "AnsiParser.h"

#include <cstdio>
#include <cstring>

namespace terminal_app {

namespace {

char mapUnicodeToPhosphorAscii(uint32_t cp) {
    if (cp >= 0x20 && cp <= 0x7E) {
        return static_cast<char>(cp);
    }
    switch (cp) {
        case 0x00A0: return ' ';   // NBSP
        case 0x00B7:               // middle dot
        case 0x2022: return '*';   // bullet
        case 0x2013:               // en dash
        case 0x2014:               // em dash
        case 0x2212:               // minus sign
        case 0x2500:               // box horizontal
        case 0x2501:               // heavy horizontal
        case 0x2550: return '-';   // double horizontal
        case 0x2502:               // box vertical
        case 0x2503:
        case 0x2551: return '|';
        case 0x250C: case 0x2510: case 0x2514: case 0x2518:
        case 0x251C: case 0x2524: case 0x252C: case 0x2534:
        case 0x253C: case 0x2554: case 0x2557: case 0x255A:
        case 0x255D: return '+';
        case 0x2018: case 0x2019: return '\'';
        case 0x201C: case 0x201D: return '"';
        case 0x2026: return '.';
        case 0x2190: return '<';
        case 0x2192: return '>';
        case 0x2191: return '^';
        case 0x2193: return 'v';
        case 0x2588: case 0x2593: case 0x2592: case 0x2591: return '#';
        default: return '?';
    }
}

uint8_t recomputeIntensityAttr(uint8_t attr) {
    // Derive effective PHOSPHOR/83 intensity while preserving bold/dim/underline/inverse.
    const bool bold = (attr & kAttrBold) != 0;
    const bool dim = (attr & kAttrDim) != 0;
    if ((attr & kAttrFgExplicit) == 0) {
        AnsiIntensity lvl = AnsiIntensity::Main;
        if (bold && !dim) lvl = AnsiIntensity::Peak;
        else if (dim && !bold) lvl = AnsiIntensity::Dim;
        attr = static_cast<uint8_t>((attr & ~kAttrIntensityMask) | static_cast<uint8_t>(lvl));
    } else if (bold) {
        const uint8_t cur = attr & kAttrIntensityMask;
        if (cur < static_cast<uint8_t>(AnsiIntensity::Peak)) {
            attr = static_cast<uint8_t>((attr & ~kAttrIntensityMask) | (cur + 1u));
        }
    } else if (dim) {
        const uint8_t cur = attr & kAttrIntensityMask;
        if (cur > static_cast<uint8_t>(AnsiIntensity::Dim)) {
            attr = static_cast<uint8_t>((attr & ~kAttrIntensityMask) | (cur - 1u));
        }
    }
    return attr;
}

}  // namespace

AnsiParser::AnsiParser(TerminalBuffer& buffer) : buf_(buffer) {
    reset();
}

void AnsiParser::reset() {
    state_ = State::Ground;
    utf8Codepoint_ = 0;
    utf8Expected_ = 0;
    utf8Seen_ = 0;
    utf8MinValid_ = 0;
    malformedCount_ = 0;
    resetSequenceBuffers();
}

void AnsiParser::resetSequenceBuffers() {
    for (size_t i = 0; i < kMaxCsiParams; ++i) csiParams_[i] = 0;
    csiParamCount_ = 0;
    csiHasDigits_ = false;
    csiPrivate_ = false;
    csiOverflow_ = false;
    csiIntermediate_ = '\0';
    csiRawCount_ = 0;
    oscLen_ = 0;
    oscTotalBytes_ = 0;
    oscBuf_[0] = '\0';
    dcsTotalBytes_ = 0;
}

void AnsiParser::feed(const uint8_t* data, size_t len) {
    if (!data) return;
    for (size_t i = 0; i < len; ++i) {
        feed(data[i]);
    }
}

void AnsiParser::feed(const char* text) {
    if (!text) return;
    while (*text != '\0') {
        feed(static_cast<uint8_t>(*text++));
    }
}

void AnsiParser::flushIncompleteUtf8() {
    if (utf8Expected_ > 0) {
        utf8Expected_ = 0;
        utf8Seen_ = 0;
        utf8Codepoint_ = 0;
        buf_.putChar('?');
    }
}

void AnsiParser::emitUnicodeCodepoint(uint32_t cp) {
    buf_.putChar(mapUnicodeToPhosphorAscii(cp));
}

void AnsiParser::handleC0(uint8_t b) {
    switch (b) {
        case 0x07: buf_.bell(); break;
        case 0x08: buf_.backspace(); break;
        case 0x09: buf_.horizontalTab(); break;
        case 0x0A:
        case 0x0B: buf_.lineFeed(); break;
        case 0x0C: buf_.formFeed(); break;
        case 0x0D: buf_.carriageReturn(); break;
        case 0x18:  // CAN
        case 0x1A:  // SUB
            state_ = State::Ground;
            resetSequenceBuffers();
            break;
        case 0x1B:
            resetSequenceBuffers();
            state_ = State::Esc;
            break;
        default:
            break;
    }
}

void AnsiParser::handleGroundByte(uint8_t b) {
    if (utf8Expected_ > 0) {
        if ((b & 0xC0u) == 0x80u) {
            utf8Codepoint_ = (utf8Codepoint_ << 6) | (b & 0x3Fu);
            ++utf8Seen_;
            if (utf8Seen_ == utf8Expected_) {
                const uint32_t cp = utf8Codepoint_;
                const uint32_t minValid = utf8MinValid_;
                utf8Expected_ = 0;
                utf8Seen_ = 0;
                utf8Codepoint_ = 0;
                if (cp < minValid || cp > 0x10FFFFu || (cp >= 0xD800u && cp <= 0xDFFFu)) {
                    buf_.putChar('?');
                } else {
                    emitUnicodeCodepoint(cp);
                }
            }
            return;
        }
        // Invalid continuation: emit replacement and reprocess current byte.
        flushIncompleteUtf8();
    }

    if (b < 0x20u) {
        handleC0(b);
        return;
    }
    if (b <= 0x7Eu) {
        buf_.putChar(static_cast<char>(b));
        return;
    }
    if (b == 0x7Fu) {
        return;  // Ignore DEL on wire
    }

    // UTF-8 lead byte decoding
    if ((b & 0xE0u) == 0xC0u) {
        utf8Codepoint_ = b & 0x1Fu;
        utf8Expected_ = 2;
        utf8Seen_ = 1;
        utf8MinValid_ = 0x80u;
    } else if ((b & 0xF0u) == 0xE0u) {
        utf8Codepoint_ = b & 0x0Fu;
        utf8Expected_ = 3;
        utf8Seen_ = 1;
        utf8MinValid_ = 0x800u;
    } else if ((b & 0xF8u) == 0xF0u && b <= 0xF4u) {
        utf8Codepoint_ = b & 0x07u;
        utf8Expected_ = 4;
        utf8Seen_ = 1;
        utf8MinValid_ = 0x10000u;
    } else {
        // Unexpected continuation byte or invalid high byte
        buf_.putChar('?');
    }
}

void AnsiParser::feed(uint8_t byte) {
    // CAN/SUB abort any active escape sequence cleanly.
    if ((byte == 0x18u || byte == 0x1Au) && state_ != State::Ground) {
        state_ = State::Ground;
        resetSequenceBuffers();
        return;
    }

    switch (state_) {
        case State::Ground:
            handleGroundByte(byte);
            break;
        case State::Esc:
            handleEscByte(byte);
            break;
        case State::EscCharset:
            // Consume single charset designator byte and return to Ground.
            state_ = State::Ground;
            break;
        case State::CsiEntry:
            handleCsiByte(byte);
            break;
        case State::Osc:
            handleOscByte(byte);
            break;
        case State::OscEsc:
            if (byte == '\\') {
                finishOsc();
                state_ = State::Ground;
            } else {
                // Unexpected byte after ESC inside OSC: abort OSC cleanly.
                ++malformedCount_;
                state_ = State::Ground;
                handleEscByte(byte);
            }
            break;
        case State::DcsSkip:
            handleDcsByte(byte);
            break;
        case State::DcsEsc:
            if (byte == '\\') {
                state_ = State::Ground;
            } else {
                state_ = State::Ground;
            }
            break;
    }
}

void AnsiParser::handleEscByte(uint8_t b) {
    if (b == 0x1Bu) {
        resetSequenceBuffers();
        state_ = State::Esc;
        return;
    }
    if (b < 0x20u) {
        handleC0(b);
        return;
    }

    switch (b) {
        case '[':
            resetSequenceBuffers();
            state_ = State::CsiEntry;
            break;
        case ']':
            resetSequenceBuffers();
            state_ = State::Osc;
            break;
        case 'P':  // DCS
        case '_':  // APC
        case '^':  // PM
            resetSequenceBuffers();
            state_ = State::DcsSkip;
            break;
        case '(':
        case ')':
        case '*':
        case '+':
            state_ = State::EscCharset;
            break;
        case '7':
            buf_.saveCursor();
            state_ = State::Ground;
            break;
        case '8':
            buf_.restoreCursor();
            state_ = State::Ground;
            break;
        case 'D':
            buf_.lineFeed();
            state_ = State::Ground;
            break;
        case 'E':
            buf_.carriageReturn();
            buf_.lineFeed();
            state_ = State::Ground;
            break;
        case 'M':
            buf_.reverseIndex();
            state_ = State::Ground;
            break;
        case 'c':
            buf_.reset();
            state_ = State::Ground;
            break;
        case '=':
        case '>':
            // Keypad modes: accepted and ignored cleanly.
            state_ = State::Ground;
            break;
        default:
            ++malformedCount_;
            state_ = State::Ground;
            break;
    }
}

void AnsiParser::handleCsiByte(uint8_t b) {
    if (b == 0x1Bu) {
        ++malformedCount_;
        resetSequenceBuffers();
        state_ = State::Esc;
        return;
    }
    if (b < 0x20u) {
        // C0 controls execute inside CSI per VT100
        handleC0(b);
        return;
    }

    ++csiRawCount_;
    if (csiRawCount_ > kMaxCsiBytes) {
        csiOverflow_ = true;
    }

    if (b >= '0' && b <= '9') {
        if (!csiOverflow_) {
            if (csiParamCount_ == 0) {
                csiParamCount_ = 1;
                csiParams_[0] = 0;
            }
            const size_t idx = csiParamCount_ - 1;
            if (idx < kMaxCsiParams) {
                int v = csiParams_[idx];
                if (v < 9999) {
                    csiParams_[idx] = v * 10 + (b - '0');
                }
            }
            csiHasDigits_ = true;
        }
        return;
    }

    if (b == ';') {
        if (!csiOverflow_) {
            if (csiParamCount_ == 0) {
                csiParamCount_ = 1;
                csiParams_[0] = 0;
            }
            if (csiParamCount_ < kMaxCsiParams) {
                csiParams_[csiParamCount_++] = 0;
            } else {
                csiOverflow_ = true;
            }
            csiHasDigits_ = false;
        }
        return;
    }

    if (b == '?' && csiRawCount_ == 1) {
        csiPrivate_ = true;
        return;
    }

    if (b >= 0x20u && b <= 0x2Fu) {
        csiIntermediate_ = static_cast<char>(b);
        return;
    }

    if (b >= 0x3Cu && b <= 0x3Fu) {
        // Private prefix in invalid position -> mark malformed, keep waiting for final byte
        csiOverflow_ = true;
        return;
    }

    if (b >= 0x40u && b <= 0x7Eu) {
        if (csiOverflow_) {
            ++malformedCount_;
        } else {
            dispatchCsi(static_cast<char>(b));
        }
        state_ = State::Ground;
        resetSequenceBuffers();
        return;
    }

    // Invalid byte in CSI
    ++malformedCount_;
    state_ = State::Ground;
    resetSequenceBuffers();
}

int AnsiParser::paramOrDefault(size_t index, int defVal) const {
    if (index >= csiParamCount_) return defVal;
    const int v = csiParams_[index];
    return v == 0 ? defVal : v;
}

void AnsiParser::dispatchCsi(char finalByte) {
    if (csiPrivate_) {
        if (finalByte == 'h') {
            dispatchDecPrivateMode(true);
        } else if (finalByte == 'l') {
            dispatchDecPrivateMode(false);
        }
        return;
    }

    if (csiIntermediate_ != '\0') {
        // Ignore sequences with intermediates (e.g. DECSCUSR) cleanly.
        return;
    }

    switch (finalByte) {
        case 'A': buf_.moveCursorUp(paramOrDefault(0, 1)); break;
        case 'B': buf_.moveCursorDown(paramOrDefault(0, 1)); break;
        case 'C': buf_.moveCursorRight(paramOrDefault(0, 1)); break;
        case 'D': buf_.moveCursorLeft(paramOrDefault(0, 1)); break;
        case 'E':
            buf_.moveCursorDown(paramOrDefault(0, 1));
            buf_.carriageReturn();
            break;
        case 'F':
            buf_.moveCursorUp(paramOrDefault(0, 1));
            buf_.carriageReturn();
            break;
        case 'G':
        case '`':
            buf_.setCursorCol(paramOrDefault(0, 1));
            break;
        case 'd':
            buf_.setCursorRow(paramOrDefault(0, 1));
            break;
        case 'H':
        case 'f':
            buf_.setCursorPos(paramOrDefault(0, 1), paramOrDefault(1, 1));
            break;
        case 'J':
            buf_.eraseDisplay(csiParamCount_ > 0 ? csiParams_[0] : 0);
            break;
        case 'K':
            buf_.eraseLine(csiParamCount_ > 0 ? csiParams_[0] : 0);
            break;
        case 'L':
            buf_.insertLines(paramOrDefault(0, 1));
            break;
        case 'M':
            buf_.deleteLines(paramOrDefault(0, 1));
            break;
        case '@':
            buf_.insertChars(paramOrDefault(0, 1));
            break;
        case 'P':
            buf_.deleteChars(paramOrDefault(0, 1));
            break;
        case 'X':
            buf_.eraseChars(paramOrDefault(0, 1));
            break;
        case 'S':
            buf_.scrollUp(paramOrDefault(0, 1));
            break;
        case 'T':
            buf_.scrollDown(paramOrDefault(0, 1));
            break;
        case 'r':
            buf_.setScrollRegion(paramOrDefault(0, 1), paramOrDefault(1, buf_.rows()));
            break;
        case 's':
            buf_.saveCursor();
            break;
        case 'u':
            buf_.restoreCursor();
            break;
        case 'm':
            dispatchSgr();
            break;
        case 'n':
            if (replyCb_) {
                const int code = csiParamCount_ > 0 ? csiParams_[0] : 0;
                if (code == 5) {
                    const char ok[] = "\x1b[0n";
                    replyCb_(ok, sizeof(ok) - 1, replyCtx_);
                } else if (code == 6) {
                    char reply[24] = {};
                    const int len = std::snprintf(
                        reply, sizeof(reply), "\x1b[%d;%dR",
                        buf_.cursorRow() + 1, buf_.cursorCol() + 1);
                    if (len > 0) {
                        replyCb_(reply, static_cast<size_t>(len), replyCtx_);
                    }
                }
            }
            break;
        default:
            break;
    }
}

void AnsiParser::dispatchSgr() {
    if (csiParamCount_ == 0) {
        buf_.resetAttr();
        return;
    }

    uint8_t attr = buf_.currentAttr();
    for (size_t i = 0; i < csiParamCount_; ++i) {
        const int p = csiParams_[i];
        switch (p) {
            case 0:
                attr = kDefaultCellAttr;
                break;
            case 1:
                attr = static_cast<uint8_t>((attr | kAttrBold) & ~kAttrDim);
                attr = recomputeIntensityAttr(attr);
                break;
            case 2:
                attr = static_cast<uint8_t>((attr | kAttrDim) & ~kAttrBold);
                attr = recomputeIntensityAttr(attr);
                break;
            case 4:
                attr |= kAttrUnderline;
                break;
            case 7:
                attr |= kAttrInverse;
                break;
            case 22:
                attr = static_cast<uint8_t>(attr & ~(kAttrBold | kAttrDim));
                attr = recomputeIntensityAttr(attr);
                break;
            case 24:
                attr = static_cast<uint8_t>(attr & ~kAttrUnderline);
                break;
            case 27:
                attr = static_cast<uint8_t>(attr & ~kAttrInverse);
                break;
            case 30:  // Black -> Dim (mapped to monochrome amber intensity)
                attr = static_cast<uint8_t>((attr & ~kAttrIntensityMask) | static_cast<uint8_t>(AnsiIntensity::Dim) | kAttrFgExplicit);
                attr = recomputeIntensityAttr(attr);
                break;
            case 31: case 32: case 34: case 35: case 36:  // Basic mid-tier ANSI hues -> Mid
                attr = static_cast<uint8_t>((attr & ~kAttrIntensityMask) | static_cast<uint8_t>(AnsiIntensity::Mid) | kAttrFgExplicit);
                attr = recomputeIntensityAttr(attr);
                break;
            case 33: case 37:  // Yellow / White -> Main
                attr = static_cast<uint8_t>((attr & ~kAttrIntensityMask) | static_cast<uint8_t>(AnsiIntensity::Main) | kAttrFgExplicit);
                attr = recomputeIntensityAttr(attr);
                break;
            case 39:  // Default fg
                attr = static_cast<uint8_t>((attr & ~(kAttrIntensityMask | kAttrFgExplicit)) | static_cast<uint8_t>(AnsiIntensity::Main));
                attr = recomputeIntensityAttr(attr);
                break;
            case 90:  // Bright black -> Mid
                attr = static_cast<uint8_t>((attr & ~kAttrIntensityMask) | static_cast<uint8_t>(AnsiIntensity::Mid) | kAttrFgExplicit);
                break;
            case 91: case 92: case 93: case 94: case 95: case 96: case 97:  // Bright colors -> Peak
                attr = static_cast<uint8_t>((attr & ~kAttrIntensityMask) | static_cast<uint8_t>(AnsiIntensity::Peak) | kAttrFgExplicit);
                break;
            case 40: case 49:  // Black/default bg -> normal video (do not clear explicit inverse)
                break;
            case 41: case 42: case 43: case 44: case 45: case 46: case 47:
            case 100: case 101: case 102: case 103: case 104: case 105: case 106: case 107:
                // Non-black background highlights map cleanly to inverse amber highlight.
                attr |= kAttrInverse;
                break;
            case 38:
            case 48:
                // Extended 256-color (38;5;n) or truecolor (38;2;r;g;b): consume safely.
                if (i + 1 < csiParamCount_) {
                    const int mode = csiParams_[i + 1];
                    if (mode == 5 && i + 2 < csiParamCount_) {
                        if (p == 38) {
                            const int idx = csiParams_[i + 2];
                            AnsiIntensity lvl = AnsiIntensity::Main;
                            if (idx == 0 || (idx >= 232 && idx <= 239)) lvl = AnsiIntensity::Dim;
                            else if (idx <= 6 || (idx >= 240 && idx <= 247)) lvl = AnsiIntensity::Mid;
                            else if (idx == 15 || idx >= 248) lvl = AnsiIntensity::Peak;
                            attr = static_cast<uint8_t>((attr & ~kAttrIntensityMask) | static_cast<uint8_t>(lvl) | kAttrFgExplicit);
                        } else if (csiParams_[i + 2] != 0) {
                            attr |= kAttrInverse;
                        }
                        i += 2;
                    } else if (mode == 2 && i + 4 < csiParamCount_) {
                        if (p == 38) {
                            const int lum = (csiParams_[i + 2] + csiParams_[i + 3] + csiParams_[i + 4]) / 3;
                            AnsiIntensity lvl = AnsiIntensity::Main;
                            if (lum < 64) lvl = AnsiIntensity::Dim;
                            else if (lum < 140) lvl = AnsiIntensity::Mid;
                            else if (lum > 215) lvl = AnsiIntensity::Peak;
                            attr = static_cast<uint8_t>((attr & ~kAttrIntensityMask) | static_cast<uint8_t>(lvl) | kAttrFgExplicit);
                        } else if (csiParams_[i + 2] + csiParams_[i + 3] + csiParams_[i + 4] > 60) {
                            attr |= kAttrInverse;
                        }
                        i += 4;
                    }
                }
                break;
            default:
                break;
        }
    }
    buf_.setCurrentAttr(attr);
}

void AnsiParser::dispatchDecPrivateMode(bool enable) {
    for (size_t i = 0; i < csiParamCount_; ++i) {
        const int mode = csiParams_[i];
        switch (mode) {
            case 1:
                buf_.setAppCursorKeys(enable);
                break;
            case 6:
                buf_.setOriginMode(enable);
                break;
            case 7:
                buf_.setAutoWrap(enable);
                break;
            case 25:
                buf_.setCursorVisible(enable);
                break;
            case 47:
            case 1047:
                if (enable) buf_.enterAltScreen(false);
                else buf_.leaveAltScreen(false);
                break;
            case 1049:
                if (enable) buf_.enterAltScreen(true);
                else buf_.leaveAltScreen(true);
                break;
            default:
                break;
        }
    }
}

void AnsiParser::handleOscByte(uint8_t b) {
    if (b == 0x07u) {
        finishOsc();
        state_ = State::Ground;
        return;
    }
    if (b == 0x1Bu) {
        state_ = State::OscEsc;
        return;
    }
    ++oscTotalBytes_;
    if (oscTotalBytes_ > kMaxOscTotalBytes) {
        ++malformedCount_;
        state_ = State::Ground;
        resetSequenceBuffers();
        return;
    }
    if (oscLen_ < kMaxOscBuf && b >= 0x20u && b <= 0x7Eu) {
        oscBuf_[oscLen_++] = static_cast<char>(b);
        oscBuf_[oscLen_] = '\0';
    }
}

void AnsiParser::finishOsc() {
    // Parse "0;title" or "2;title"
    if (oscLen_ >= 2 && (oscBuf_[0] == '0' || oscBuf_[0] == '2') && oscBuf_[1] == ';') {
        buf_.setTitle(oscBuf_ + 2);
    }
}

void AnsiParser::handleDcsByte(uint8_t b) {
    if (b == 0x07u) {
        state_ = State::Ground;
        return;
    }
    if (b == 0x1Bu) {
        state_ = State::DcsEsc;
        return;
    }
    ++dcsTotalBytes_;
    if (dcsTotalBytes_ > kMaxDcsTotalBytes) {
        ++malformedCount_;
        state_ = State::Ground;
    }
}

}  // namespace terminal_app
