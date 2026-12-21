#include <cassert>
#include <cstdio>
#include <cstring>

#include "AnsiParser.h"
#include "ConnectionState.h"
#include "HostProfile.h"
#include "KeyEncoder.h"
#include "MockSshTransport.h"
#include "PasswordBuffer.h"
#include "RingBuffer.h"
#include "TerminalBuffer.h"
#include "TerminalController.h"
#include "TerminalTypes.h"

using namespace terminal_app;

namespace {

static const char* kKeyA =
    "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
static const char* kKeyB =
    "fedcba9876543210fedcba9876543210fedcba9876543210fedcba9876543210";

void assertRowPrefix(const TerminalBuffer& buf, int row, const char* expected, size_t scrollOff = 0) {
    const size_t len = std::strlen(expected);
    for (size_t c = 0; c < len; ++c) {
        const char actual = buf.cellAt(row, static_cast<int>(c), scrollOff).ch;
        if (actual != expected[c]) {
            std::fprintf(stderr, "Row %d col %zu mismatch: expected '%c' got '%c'\n",
                         row, c, expected[c], actual);
            assert(false);
        }
    }
}

void testPrintableTextAndWrapping() {
    TerminalBuffer buf;
    AnsiParser parser(buf);

    // Fill an exact 50-char line: cursor should stay on row 0 col 49 (delayed xenl wrap)
    for (int i = 0; i < kTermCols; ++i) {
        parser.feed(static_cast<uint8_t>('A' + (i % 26)));
    }
    assert(buf.cursorRow() == 0);
    assert(buf.cursorCol() == kTermCols - 1);
    assert(buf.cellAt(0, 0).ch == 'A');
    assert(buf.cellAt(0, kTermCols - 1).ch == static_cast<char>('A' + ((kTermCols - 1) % 26)));

    // Next printable char wraps cleanly onto row 1 col 0
    parser.feed("Z");
    assert(buf.cursorRow() == 1);
    assert(buf.cursorCol() == 1);
    assert(buf.cellAt(1, 0).ch == 'Z');

    // Disable autowrap (?7l): writing past right margin overwrites last cell
    parser.feed("\x1b[?7l\x1b[1;50H123");
    assert(buf.cursorRow() == 0);
    assert(buf.cursorCol() == kTermCols - 1);
    assert(buf.cellAt(0, kTermCols - 1).ch == '3');
    parser.feed("\x1b[?7h");
}

void testCrLfBackspaceTabBellFormFeed() {
    TerminalBuffer buf;
    AnsiParser parser(buf);

    parser.feed("Hello\r\nWorld");
    assertRowPrefix(buf, 0, "Hello");
    assertRowPrefix(buf, 1, "World");
    assert(buf.cursorRow() == 1);
    assert(buf.cursorCol() == 5);

    // CR without LF overwrites start of same line
    parser.feed("\rHi");
    assertRowPrefix(buf, 1, "Hirld");

    // Backspace moves left without erasing
    parser.feed("\b!");
    assertRowPrefix(buf, 1, "H!rld");

    // Horizontal tab advances to next multiple of 8
    parser.feed("\r\nA\tB");
    assert(buf.cellAt(2, 0).ch == 'A');
    assert(buf.cellAt(2, 8).ch == 'B');

    // Bell increments bell counter, form feed advances line
    const uint32_t bellsBefore = buf.bellCount();
    parser.feed("\x07\x0cX");
    assert(buf.bellCount() == bellsBefore + 1);
    assert(buf.cellAt(3, 9).ch == 'X');
}

void testCursorMovementSaveRestore() {
    TerminalBuffer buf;
    AnsiParser parser(buf);

    parser.feed("\x1b[5;10H");
    assert(buf.cursorRow() == 4);
    assert(buf.cursorCol() == 9);

    parser.feed("\x1b[2A");  // up 2 -> row 2
    assert(buf.cursorRow() == 2);
    parser.feed("\x1b[3B");  // down 3 -> row 5
    assert(buf.cursorRow() == 5);
    parser.feed("\x1b[4C");  // right 4 -> col 13
    assert(buf.cursorCol() == 13);
    parser.feed("\x1b[6D");  // left 6 -> col 7
    assert(buf.cursorCol() == 7);

    // Save/restore via ESC 7 / ESC 8 and CSI s / u
    parser.feed("\x1b[1m\x1b" "7");
    parser.feed("\x1b[1;1H\x1b[0m");
    assert(buf.cursorRow() == 0 && buf.cursorCol() == 0);
    assert((buf.currentAttr() & kAttrBold) == 0);

    parser.feed("\x1b" "8");
    assert(buf.cursorRow() == 5 && buf.cursorCol() == 7);
    assert((buf.currentAttr() & kAttrBold) != 0);

    parser.feed("\x1b[s\x1b[10;20H\x1b[u");
    assert(buf.cursorRow() == 5 && buf.cursorCol() == 7);

    // Cursor visibility DECTCEM
    parser.feed("\x1b[?25l");
    assert(!buf.cursorVisible());
    parser.feed("\x1b[?25h");
    assert(buf.cursorVisible());
}

void testEraseAndEditCommands() {
    TerminalBuffer buf;
    AnsiParser parser(buf);

    parser.feed("ABCDEFGH");
    // Move to col 3 ('C'), erase to end of line (EL 0)
    parser.feed("\x1b[1;3H\x1b[K");
    assertRowPrefix(buf, 0, "AB      ");

    // Insert & delete characters
    parser.feed("\x1b[1;1H123456");
    parser.feed("\x1b[1;3H\x1b[2@");  // insert 2 blanks at col 2
    assertRowPrefix(buf, 0, "12  3456");
    parser.feed("\x1b[1;3H\x1b[2P");  // delete 2 chars at col 2
    assertRowPrefix(buf, 0, "123456  ");

    // Erase line modes 1 (start->cursor) and 2 (entire line)
    parser.feed("\x1b[1;3H\x1b[1K");
    assertRowPrefix(buf, 0, "   456");
    parser.feed("\x1b[2K");
    assertRowPrefix(buf, 0, "      ");

    // Erase display modes 0, 1, 2
    parser.feed("\x1b[1;1HLINE0\r\nLINE1\r\nLINE2");
    parser.feed("\x1b[2;3H\x1b[0J");
    assertRowPrefix(buf, 0, "LINE0");
    assertRowPrefix(buf, 1, "LI   ");
    assertRowPrefix(buf, 2, "     ");

    parser.feed("\x1b[2;3H\x1b[1J");
    assertRowPrefix(buf, 0, "     ");
    assertRowPrefix(buf, 1, "     ");

    parser.feed("\x1b[1;1HKEEP\x1b[2J");
    assertRowPrefix(buf, 0, "    ");
}

void testSgrAttributesAndMonochromeMapping() {
    TerminalBuffer buf;
    AnsiParser parser(buf);

    parser.feed("\x1b[1;4;7mA\x1b[22;2;24;27mB\x1b[0mC\x1b[91mD\x1b[30mE");
    const TerminalCell a = buf.cellAt(0, 0);
    const TerminalCell b = buf.cellAt(0, 1);
    const TerminalCell c = buf.cellAt(0, 2);
    const TerminalCell d = buf.cellAt(0, 3);
    const TerminalCell e = buf.cellAt(0, 4);

    assert(a.ch == 'A' && a.bold() && a.underline() && a.inverse());
    assert(a.intensity() == AnsiIntensity::Peak);

    assert(b.ch == 'B' && !b.bold() && b.dim() && !b.underline() && !b.inverse());
    assert(b.intensity() == AnsiIntensity::Dim);

    assert(c.ch == 'C' && !c.bold() && !c.dim() && !c.underline() && !c.inverse());
    assert(c.intensity() == AnsiIntensity::Main);

    assert(d.ch == 'D' && d.intensity() == AnsiIntensity::Peak);
    assert(e.ch == 'E' && e.intensity() == AnsiIntensity::Dim);

    // Extended 256-color and truecolor sequences must be consumed without corrupting following text
    parser.feed("\x1b[38;5;196;4mX\x1b[38;2;250;250;250mY\x1b[0mZ");
    assert(buf.cellAt(0, 5).ch == 'X' && buf.cellAt(0, 5).underline());
    assert(buf.cellAt(0, 6).ch == 'Y' && buf.cellAt(0, 6).intensity() == AnsiIntensity::Peak);
    assert(buf.cellAt(0, 7).ch == 'Z' && buf.cellAt(0, 7).intensity() == AnsiIntensity::Main);
}

void testAlternateScreen() {
    TerminalBuffer buf;
    AnsiParser parser(buf);

    parser.feed("PRIMARY-LINE");
    assert(!buf.altScreenActive());
    const int savedCol = buf.cursorCol();

    parser.feed("\x1b[?1049h");
    assert(buf.altScreenActive());
    assert(buf.cursorRow() == 0 && buf.cursorCol() == 0);
    assertRowPrefix(buf, 0, "            ");
    parser.feed("ALT-CONTENT");
    assertRowPrefix(buf, 0, "ALT-CONTENT");

    parser.feed("\x1b[?1049l");
    assert(!buf.altScreenActive());
    assertRowPrefix(buf, 0, "PRIMARY-LINE");
    assert(buf.cursorRow() == 0 && buf.cursorCol() == savedCol);
}

void testScrollRegionsAndScrollback() {
    TerminalBuffer buf;
    AnsiParser parser(buf);

    // Emit more lines than screen height + scrollback capacity to verify fixed bounding
    const int totalLines = kTermRows + static_cast<int>(kScrollbackLines) + 15;
    for (int i = 0; i < totalLines; ++i) {
        char line[32];
        std::snprintf(line, sizeof(line), "L%03d", i);
        parser.feed(line);
        if (i + 1 < totalLines) parser.feed("\r\n");
    }
    assert(buf.scrollbackCount() == kScrollbackLines);

    // Live screen bottom row should contain last emitted line
    char expectedLast[16];
    std::snprintf(expectedLast, sizeof(expectedLast), "L%03d", totalLines - 1);
    assertRowPrefix(buf, kTermRows - 1, expectedLast, 0);

    // Top of scrollback (scrollOffset == kScrollbackLines) should contain oldest retained line
    const int oldestIndex = totalLines - kTermRows - static_cast<int>(kScrollbackLines);
    char expectedOldest[16];
    std::snprintf(expectedOldest, sizeof(expectedOldest), "L%03d", oldestIndex);
    assertRowPrefix(buf, 0, expectedOldest, kScrollbackLines);

    // Test bounded scroll region (rows 3..6) with insert/delete lines & scrolling
    buf.reset();
    buf.clearScrollback();
    for (int r = 0; r < 8; ++r) {
        char line[16];
        std::snprintf(line, sizeof(line), "ROW%d", r);
        parser.feed(line);
        if (r < 7) parser.feed("\r\n");
    }
    parser.feed("\x1b[3;6r");  // 1-based rows 3..6 => 0-based rows 2..5
    parser.feed("\x1b[6;1H\n");  // LF at bottom of scroll region scrolls rows 2..5 only
    assertRowPrefix(buf, 0, "ROW0");
    assertRowPrefix(buf, 1, "ROW1");
    assertRowPrefix(buf, 2, "ROW3");
    assertRowPrefix(buf, 3, "ROW4");
    assertRowPrefix(buf, 4, "ROW5");
    assertRowPrefix(buf, 5, "    ");
    assertRowPrefix(buf, 6, "ROW6");
    // Regional scrolls must not pollute full-screen scrollback
    assert(buf.scrollbackCount() == 0);

    // Insert line inside scroll region
    parser.feed("\x1b[3;1H\x1b[1LNEW");
    assertRowPrefix(buf, 2, "NEW ");
    assertRowPrefix(buf, 3, "ROW3");
    assertRowPrefix(buf, 6, "ROW6");

    // Delete line inside scroll region
    parser.feed("\x1b[3;1H\x1b[1M");
    assertRowPrefix(buf, 2, "ROW3");
    assertRowPrefix(buf, 6, "ROW6");
}

void testFragmentedMalformedAndOversizedSequences() {
    TerminalBuffer buf;
    AnsiParser parser(buf);

    // Feed CSI cursor position + SGR + OSC title 1 byte at a time
    const char* seq = "\x1b]2;ssh-host\x07\x1b[2;4H\x1b[1mOK";
    for (size_t i = 0; seq[i] != '\0'; ++i) {
        parser.feed(static_cast<uint8_t>(seq[i]));
    }
    assert(std::strcmp(buf.title(), "ssh-host") == 0);
    assert(buf.cellAt(1, 3).ch == 'O' && buf.cellAt(1, 3).bold());
    assert(buf.cellAt(1, 4).ch == 'K' && buf.cellAt(1, 4).bold());

    // Oversized CSI sequence (>64 bytes) must not overflow or wedge parser
    parser.feed("\x1b[");
    for (int i = 0; i < 120; ++i) parser.feed('9');
    parser.feed("mAFTER");
    assert(parser.malformedSequenceCount() >= 1);
    assert(buf.cellAt(1, 5).ch == 'A');
    assert(buf.cellAt(1, 9).ch == 'R');

    // Unterminated / oversized OSC must abort cleanly and resume text
    parser.feed("\x1b]2;");
    for (int i = 0; i < 300; ++i) parser.feed('x');
    parser.feed("DONE");
    assert(parser.malformedSequenceCount() >= 2);
    // Title should not have been overwritten by aborted oversized OSC
    assert(std::strcmp(buf.title(), "ssh-host") == 0);

    // OSC with ST terminator (ESC \)
    parser.feed("\x1b]0;clean-title\x1b\\");
    assert(std::strcmp(buf.title(), "clean-title") == 0);
}

void testUtf8FragmentationAndReplacement() {
    TerminalBuffer buf;
    AnsiParser parser(buf);

    // Valid UTF-8 box horizontal U+2500 (E2 94 80) fed 1 byte at a time -> '-'
    parser.feed(0xE2);
    parser.feed(0x94);
    parser.feed(0x80);
    assert(buf.cellAt(0, 0).ch == '-');

    // Unsupported 4-byte emoji U+1F600 (F0 9F 98 80) -> single replacement '?'
    const uint8_t emoji[] = {0xF0, 0x9F, 0x98, 0x80};
    for (size_t i = 0; i < sizeof(emoji); ++i) parser.feed(emoji[i]);
    assert(buf.cellAt(0, 1).ch == '?');
    assert(buf.cursorCol() == 2);

    // Truncated 3-byte sequence followed by ASCII 'A' -> emits '?' then 'A'
    parser.feed(0xE2);
    parser.feed(0x94);
    parser.feed('A');
    assert(buf.cellAt(0, 2).ch == '?');
    assert(buf.cellAt(0, 3).ch == 'A');

    // Overlong 2-byte encoding of '/' (C0 AF) -> rejected as '?'
    parser.feed(0xC0);
    parser.feed(0xAF);
    assert(buf.cellAt(0, 4).ch == '?');
}

void testKeyboardEncodingAndCtrlCombinations() {
    TerminalSettings s{};
    s.backspaceMode = BackspaceMode::Del;
    s.enterMode = EnterMode::Cr;

    // Printable punctuation remains printable
    const char punct[] = ",.;/`~!@#$%^&*()_+-=[]{}\\|:'\"<>?";
    for (size_t i = 0; punct[i] != '\0'; ++i) {
        TerminalKeyInput ev{};
        ev.action = KeyInputAction::Char;
        ev.ch = punct[i];
        const EncodedKeyOutput out = KeyEncoder::encodeTerminalKey(ev, s, false);
        assert(out.localAction == LocalKeyAction::None);
        assert(out.length == 1 && out.bytes[0] == static_cast<uint8_t>(punct[i]));
    }

    // Fn+Up/Down -> local scrollback on primary screen, remote arrows on alt screen
    TerminalKeyInput up{};
    up.action = KeyInputAction::Up;
    up.fn = true;
    EncodedKeyOutput out = KeyEncoder::encodeTerminalKey(up, s, false, false);
    assert(out.length == 0 && out.localAction == LocalKeyAction::ScrollUp);
    out = KeyEncoder::encodeTerminalKey(up, s, false, true);
    assert(out.length == 3 && std::memcmp(out.bytes, "\x1b[A", 3) == 0);
    out = KeyEncoder::encodeTerminalKey(up, s, true, true);
    assert(out.length == 3 && std::memcmp(out.bytes, "\x1bOA", 3) == 0);

    TerminalKeyInput down{};
    down.action = KeyInputAction::Down;
    down.fn = true;
    out = KeyEncoder::encodeTerminalKey(down, s, false, false);
    assert(out.length == 0 && out.localAction == LocalKeyAction::ScrollDown);
    out = KeyEncoder::encodeTerminalKey(down, s, false, true);
    assert(out.length == 3 && std::memcmp(out.bytes, "\x1b[B", 3) == 0);

    // Ctrl+; / Ctrl+: / Ctrl+Up and Ctrl+. / Ctrl+> / Ctrl+Down -> remote Up/Down arrows
    TerminalKeyInput ctrlUp = up;
    ctrlUp.ctrl = true;
    out = KeyEncoder::encodeTerminalKey(ctrlUp, s, false, false);
    assert(out.length == 3 && std::memcmp(out.bytes, "\x1b[A", 3) == 0);
    out = KeyEncoder::encodeTerminalKey(ctrlUp, s, true, false);
    assert(out.length == 3 && std::memcmp(out.bytes, "\x1bOA", 3) == 0);

    const char ctrlUpChars[] = ";:";
    for (size_t i = 0; ctrlUpChars[i] != '\0'; ++i) {
        TerminalKeyInput k{};
        k.action = KeyInputAction::Char;
        k.ch = ctrlUpChars[i];
        k.ctrl = true;
        out = KeyEncoder::encodeTerminalKey(k, s, false, false);
        assert(out.length == 3 && std::memcmp(out.bytes, "\x1b[A", 3) == 0);
    }
    const char ctrlDownChars[] = ".>";
    for (size_t i = 0; ctrlDownChars[i] != '\0'; ++i) {
        TerminalKeyInput k{};
        k.action = KeyInputAction::Char;
        k.ch = ctrlDownChars[i];
        k.ctrl = true;
        out = KeyEncoder::encodeTerminalKey(k, s, false, false);
        assert(out.length == 3 && std::memcmp(out.bytes, "\x1b[B", 3) == 0);
    }

    // Fn+Left / Fn+Right still send remote horizontal arrows
    TerminalKeyInput right{};
    right.action = KeyInputAction::Right;
    right.fn = true;
    out = KeyEncoder::encodeTerminalKey(right, s, false, false);
    assert(out.length == 3 && std::memcmp(out.bytes, "\x1b[C", 3) == 0);

    // Backspace DEL vs BS
    TerminalKeyInput bs{};
    bs.action = KeyInputAction::Back;
    bs.isRepeat = true;  // repeat allowed for backspace
    out = KeyEncoder::encodeTerminalKey(bs, s, false);
    assert(out.length == 1 && out.bytes[0] == 0x7Fu);
    s.backspaceMode = BackspaceMode::Bs;
    out = KeyEncoder::encodeTerminalKey(bs, s, false);
    assert(out.length == 1 && out.bytes[0] == 0x08u);

    // Enter CR vs CRLF + repeat suppression
    TerminalKeyInput ent{};
    ent.action = KeyInputAction::Enter;
    out = KeyEncoder::encodeTerminalKey(ent, s, false);
    assert(out.length == 1 && out.bytes[0] == '\r');
    s.enterMode = EnterMode::CrLf;
    out = KeyEncoder::encodeTerminalKey(ent, s, false);
    assert(out.length == 2 && out.bytes[0] == '\r' && out.bytes[1] == '\n');
    ent.isRepeat = true;
    out = KeyEncoder::encodeTerminalKey(ent, s, false);
    assert(out.length == 0 && out.suppressedRepeat);

    // Fn+Enter and Ctrl+Enter both open local menu
    TerminalKeyInput fnMenuChord{};
    fnMenuChord.action = KeyInputAction::Enter;
    fnMenuChord.fn = true;
    out = KeyEncoder::encodeTerminalKey(fnMenuChord, s, false);
    assert(out.localAction == LocalKeyAction::OpenLocalMenu && out.length == 0);

    TerminalKeyInput ctrlMenuChord{};
    ctrlMenuChord.action = KeyInputAction::Enter;
    ctrlMenuChord.ctrl = true;
    out = KeyEncoder::encodeTerminalKey(ctrlMenuChord, s, false);
    assert(out.localAction == LocalKeyAction::OpenLocalMenu && out.length == 0);

    // Ctrl+C -> 0x03, Ctrl+D -> 0x04, Ctrl+L -> 0x0C, Ctrl+Z -> 0x1A, Ctrl+[ -> 0x1B
    auto checkCtrl = [&](char ch, uint8_t expected) {
        TerminalKeyInput k{};
        k.action = KeyInputAction::Char;
        k.ch = ch;
        k.ctrl = true;
        const EncodedKeyOutput r = KeyEncoder::encodeTerminalKey(k, s, false);
        assert(r.length == 1 && r.bytes[0] == expected);
    };
    checkCtrl('c', 0x03);
    checkCtrl('C', 0x03);
    checkCtrl('d', 0x04);
    checkCtrl('l', 0x0C);
    checkCtrl('z', 0x1A);
    checkCtrl('[', 0x1B);
    checkCtrl('@', 0x00);

    // Ctrl+-/_ and Ctrl+=/+ are local text zoom controls, never remote bytes.
    const char zoomOutKeys[] = "-_";
    for (size_t i = 0; zoomOutKeys[i] != '\0'; ++i) {
        TerminalKeyInput zoom{};
        zoom.action = KeyInputAction::Char;
        zoom.ch = zoomOutKeys[i];
        zoom.ctrl = true;
        out = KeyEncoder::encodeTerminalKey(zoom, s, false);
        assert(out.length == 0 && out.localAction == LocalKeyAction::TextSmaller);
    }
    const char zoomInKeys[] = "=+";
    for (size_t i = 0; zoomInKeys[i] != '\0'; ++i) {
        TerminalKeyInput zoom{};
        zoom.action = KeyInputAction::Char;
        zoom.ch = zoomInKeys[i];
        zoom.ctrl = true;
        out = KeyEncoder::encodeTerminalKey(zoom, s, false);
        assert(out.length == 0 && out.localAction == LocalKeyAction::TextLarger);
    }
    TerminalKeyInput zoomRepeat{};
    zoomRepeat.action = KeyInputAction::Char;
    zoomRepeat.ch = '=';
    zoomRepeat.ctrl = true;
    zoomRepeat.isRepeat = true;
    out = KeyEncoder::encodeTerminalKey(zoomRepeat, s, false);
    assert(out.length == 0 && out.localAction == LocalKeyAction::None && out.suppressedRepeat);

    // Bare Tab sends 0x09; Fn+Tab toggles display focus
    TerminalKeyInput tab{};
    tab.action = KeyInputAction::Tab;
    out = KeyEncoder::encodeTerminalKey(tab, s, false);
    assert(out.length == 1 && out.bytes[0] == 0x09 && out.localAction == LocalKeyAction::None);
    tab.fn = true;
    out = KeyEncoder::encodeTerminalKey(tab, s, false);
    assert(out.length == 0 && out.localAction == LocalKeyAction::ToggleFocus);
}

void testProfileValidationAndHostKeyChecks() {
    HostProfile p{};
    char err[80] = {};

    // Reject empty fields
    assert(!validateHostProfile(p, err, sizeof(err)));

    copyBounded(p.name, sizeof(p.name), "Pi Lab");
    copyBounded(p.host, sizeof(p.host), "192.0.2.42");
    p.port = 22;
    copyBounded(p.username, sizeof(p.username), "demo");
    assert(validateHostProfile(p, err, sizeof(err)));

    // Valid DNS host
    copyBounded(p.host, sizeof(p.host), "ssh.example-host.local");
    assert(validateHostProfile(p, err, sizeof(err)));

    // Invalid IPv4 octet (>255)
    copyBounded(p.host, sizeof(p.host), "192.0.2.999");
    assert(!validateHostProfile(p, err, sizeof(err)));

    // Invalid host characters / leading hyphen
    copyBounded(p.host, sizeof(p.host), "-bad.host");
    assert(!validateHostProfile(p, err, sizeof(err)));
    copyBounded(p.host, sizeof(p.host), "host with space");
    assert(!validateHostProfile(p, err, sizeof(err)));
    copyBounded(p.host, sizeof(p.host), "10.0.0.5");

    // Port bounds
    uint16_t port = 0;
    assert(!parsePortString("", port));
    assert(!parsePortString("0", port));
    assert(!parsePortString("65536", port));
    assert(!parsePortString("22a", port));
    assert(parsePortString("1", port) && port == 1);
    assert(parsePortString("22", port) && port == 22);
    assert(parsePortString("65535", port) && port == 65535);

    p.port = 0;
    assert(!validateHostProfile(p, err, sizeof(err)));
    p.port = 2222;
    assert(validateHostProfile(p, err, sizeof(err)));

    // Username bounds & whitespace rejection
    copyBounded(p.username, sizeof(p.username), "bad user");
    assert(!validateHostProfile(p, err, sizeof(err)));
    copyBounded(p.username, sizeof(p.username), "admin_01");
    assert(validateHostProfile(p, err, sizeof(err)));

    // Catalog capacity bound (kMaxProfiles == 8)
    ProfileCatalog cat;
    for (size_t i = 0; i < kMaxProfiles; ++i) {
        std::snprintf(p.name, sizeof(p.name), "Host %zu", i);
        assert(cat.add(p, err, sizeof(err)));
    }
    assert(cat.full());
    assert(!cat.add(p, err, sizeof(err)));

    // Host-key verification: first-use, match (case-insensitive), mismatch, invalid
    assert(evaluateHostKey("", kKeyA) == HostKeyCheckResult::FirstUse);
    assert(evaluateHostKey(kKeyA, kKeyA) == HostKeyCheckResult::Match);
    assert(evaluateHostKey(
               "0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF",
               kKeyA) == HostKeyCheckResult::Match);
    assert(evaluateHostKey(kKeyA, kKeyB) == HostKeyCheckResult::Mismatch);
    assert(evaluateHostKey(kKeyA, "not-a-valid-hex") == HostKeyCheckResult::Invalid);

    // Fingerprint 2-line formatter fits both internal (38 cols) and external (50 cols)
    char l1[40] = {}, l2[40] = {};
    formatFingerprintTwoLines(kKeyA, l1, sizeof(l1), l2, sizeof(l2));
    assert(std::strlen(l1) == 35);
    assert(std::strlen(l2) == 35);
}

void testConnectionStateMachine() {
    ConnectionStateMachine fsm;
    assert(fsm.state() == ConnectionState::NoWifi);
    assert(!fsm.canStartConnect());
    assert(!fsm.transitionTo(ConnectionState::Resolving));

    fsm.setWifiAvailable(true);
    assert(fsm.state() == ConnectionState::Disconnected);
    assert(fsm.canStartConnect());

    // Illegal jump directly from Disconnected to Connected must be rejected
    assert(!fsm.transitionTo(ConnectionState::Connected));

    // Full legal happy path
    assert(fsm.transitionTo(ConnectionState::Resolving));
    assert(fsm.transitionTo(ConnectionState::Connecting));
    assert(fsm.transitionTo(ConnectionState::SshHandshake));
    assert(fsm.transitionTo(ConnectionState::HostVerification));
    assert(fsm.transitionTo(ConnectionState::Authenticating));
    assert(fsm.transitionTo(ConnectionState::OpeningPty));
    assert(fsm.transitionTo(ConnectionState::Connected));
    assert(fsm.transitionTo(ConnectionState::Disconnecting));
    assert(fsm.transitionTo(ConnectionState::Disconnected));

    // Cancellation path
    assert(fsm.transitionTo(ConnectionState::Resolving));
    assert(fsm.transitionTo(ConnectionState::Cancelled, "User cancelled"));
    assert(fsm.state() == ConnectionState::Cancelled);
    assert(std::strcmp(fsm.lastError(), "User cancelled") == 0);
}

void testRingBufferOverflowAndPasswordClearing() {
    FixedByteRing<8> ring;
    const uint8_t data[12] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    const size_t written = ring.write(data, 12);
    assert(written == 8);
    assert(ring.full());
    assert(ring.droppedBytes() == 4);

    uint8_t out[8] = {};
    assert(ring.read(out, 4) == 4);
    assert(out[0] == 1 && out[3] == 4);
    assert(ring.size() == 4);
    assert(ring.freeSpace() == 4);

    // PasswordBuffer zeroing verification
    PasswordBuffer<16> pw;
    assert(pw.append('S'));
    assert(pw.append('e'));
    assert(pw.append('c'));
    assert(pw.append('!'));
    char masked[20] = {};
    pw.copyMasked(masked, sizeof(masked));
    assert(std::strcmp(masked, "****") == 0);

    pw.clear();
    assert(pw.empty());
    for (size_t i = 0; i < pw.rawStorageSize(); ++i) {
        assert(pw.rawStorage()[i] == '\0');
    }
}

void testControllerEndToEndFlows() {
    MockSshTransport mock;
    mock.setSimulatedServerKey(kKeyA, "ssh-ed25519");
    mock.setExpectedPassword("hunter2");

    TerminalController ctrl(mock);
    ctrl.setWifiConnected(true);

    HostProfile p{};
    copyBounded(p.name, sizeof(p.name), "Lab");
    copyBounded(p.host, sizeof(p.host), "10.0.0.10");
    p.port = 22;
    copyBounded(p.username, sizeof(p.username), "pi");
    assert(ctrl.profiles().add(p));

    // Select profile -> PasswordPrompt
    TerminalKeyInput enter{};
    enter.action = KeyInputAction::Enter;
    ctrl.handleKey(enter, 100);
    assert(ctrl.screen() == TerminalScreen::PasswordPrompt);

    // Type password including punctuation then press Enter
    const char* pw = "hunter2";
    for (size_t i = 0; pw[i] != '\0'; ++i) {
        TerminalKeyInput k{};
        k.action = KeyInputAction::Char;
        k.ch = pw[i];
        ctrl.handleKey(k, 110);
    }
    assert(ctrl.passwordBuffer().length() == 7);
    ctrl.handleKey(enter, 120);

    // UI password buffer must be scrubbed immediately upon submit
    assert(ctrl.passwordBuffer().empty());
    for (size_t i = 0; i < ctrl.passwordBuffer().rawStorageSize(); ++i) {
        assert(ctrl.passwordBuffer().rawStorage()[i] == '\0');
    }
    assert(ctrl.screen() == TerminalScreen::Connecting);

    // Advance mock until HostVerification -> first-use confirmation screen
    mock.advanceUntilBlocked();
    ctrl.tick(200);
    assert(ctrl.screen() == TerminalScreen::HostKeyFirstUse);
    assert(ctrl.dialogChoice() == 0);  // Safe default is REJECT

    // Move to ACCEPT & SAVE (right arrow + Enter)
    TerminalKeyInput right{};
    right.action = KeyInputAction::Right;
    ctrl.handleKey(right, 210);
    assert(ctrl.dialogChoice() == 1);
    ctrl.handleKey(enter, 220);

    // Profile should now have key A pinned!
    assert(std::strcmp(ctrl.profiles().at(0)->pinnedFingerprint, kKeyA) == 0);
    assert(ctrl.consumePersistenceDirty());

    // Complete handshake & auth -> Connected -> Terminal screen
    mock.advanceUntilBlocked();
    ctrl.tick(300);
    assert(ctrl.screen() == TerminalScreen::Terminal);
    assert(ctrl.connectionState() == ConnectionState::Connected);
    assert(mock.passwordBufferIsAllZero());

    // Terminal-only text zoom has 7 bounded steps (1.0x..3.0x), is persistent,
    // resizes the terminal & PTY for wrapping, and never leaks bytes to SSH.
    assert(ctrl.settings().textScale == 1);
    assert(ctrl.terminalBuffer().cols() == 50);
    assert(ctrl.terminalBuffer().rows() == 24);
    TerminalKeyInput zoomIn{};
    zoomIn.action = KeyInputAction::Char;
    zoomIn.ch = '=';
    zoomIn.ctrl = true;
    const int expectedCols[] = {50, 38, 30, 25, 21, 19, 16};
    const int expectedRows[] = {24, 17, 15, 12, 10, 9, 8};
    uint8_t zoomLeak[8] = {};
    for (int step = 2; step <= 7; ++step) {
        ctrl.handleKey(zoomIn, static_cast<uint32_t>(300 + step * 5));
        assert(ctrl.settings().textScale == static_cast<uint8_t>(step));
        assert(ctrl.consumePersistenceDirty());
        assert(ctrl.terminalBuffer().cols() == expectedCols[step - 1]);
        assert(ctrl.terminalBuffer().rows() == expectedRows[step - 1]);
        assert(mock.lastResizeCols() == static_cast<uint16_t>(expectedCols[step - 1]));
        assert(mock.lastResizeRows() == static_cast<uint16_t>(expectedRows[step - 1]));
        assert(mock.drainCapturedInput(zoomLeak, sizeof(zoomLeak)) == 0);
    }
    // Clamped at maximum zoom level 7 (3.0x)
    ctrl.handleKey(zoomIn, 345);
    assert(ctrl.settings().textScale == 7);
    assert(!ctrl.consumePersistenceDirty());

    TerminalKeyInput zoomOut{};
    zoomOut.action = KeyInputAction::Char;
    zoomOut.ch = '-';
    zoomOut.ctrl = true;
    for (int step = 6; step >= 2; --step) {
        ctrl.handleKey(zoomOut, static_cast<uint32_t>(346 + (7 - step)));
        assert(ctrl.settings().textScale == static_cast<uint8_t>(step));
        assert(ctrl.consumePersistenceDirty());
    }

    // Inject remote output and verify Fn+Up scrollback does NOT transmit to host
    for (int i = 0; i < 30; ++i) {
        char line[24];
        std::snprintf(line, sizeof(line), "out-%02d\r\n", i);
        mock.injectRemoteText(line);
    }
    ctrl.tick(355);
    assert(ctrl.terminalBuffer().scrollbackCount() > 0);

    TerminalKeyInput fnUp{};
    fnUp.action = KeyInputAction::Up;
    fnUp.fn = true;
    ctrl.handleKey(fnUp, 360);
    assert(ctrl.scrollOffset() > 0);
    uint8_t leaked[32] = {};
    assert(mock.drainCapturedInput(leaked, sizeof(leaked)) == 0);

    // Zoom remains local while viewing scrollback.
    ctrl.handleKey(zoomOut, 365);
    assert(ctrl.settings().textScale == 1);
    assert(ctrl.consumePersistenceDirty());
    assert(mock.drainCapturedInput(zoomLeak, sizeof(zoomLeak)) == 0);

    // Pressing Fn+Up while scrolled back must NOT leak to remote host
    ctrl.handleKey(fnUp, 370);
    assert(mock.drainCapturedInput(leaked, sizeof(leaked)) == 0);

    // Esc exits scrollback without sending 0x1B to host
    TerminalKeyInput esc{};
    esc.action = KeyInputAction::Esc;
    ctrl.handleKey(esc, 380);
    assert(ctrl.scrollOffset() == 0);
    assert(mock.drainCapturedInput(leaked, sizeof(leaked)) == 0);

    // Ctrl+; sends remote Up arrow (bash history) while live
    TerminalKeyInput ctrlSemi{};
    ctrlSemi.action = KeyInputAction::Char;
    ctrlSemi.ch = ':';  // M5Cardputer value_second when Ctrl is held
    ctrlSemi.ctrl = true;
    ctrl.handleKey(ctrlSemi, 385);
    assert(mock.drainCapturedInput(leaked, sizeof(leaked)) == 3);
    assert(std::memcmp(leaked, "\x1b[A", 3) == 0);

    // Fn+Enter opens Local Menu and Fn+Enter closes it cleanly
    TerminalKeyInput fnEnter{};
    fnEnter.action = KeyInputAction::Enter;
    fnEnter.fn = true;
    ctrl.handleKey(fnEnter, 388);
    assert(ctrl.screen() == TerminalScreen::LocalMenu);
    ctrl.handleKey(fnEnter, 389);
    assert(ctrl.screen() == TerminalScreen::Terminal);

    // Ctrl+Enter also opens Local Menu, then disconnect cleanly
    TerminalKeyInput ctrlEnter{};
    ctrlEnter.action = KeyInputAction::Enter;
    ctrlEnter.ctrl = true;
    ctrl.handleKey(ctrlEnter, 390);
    assert(ctrl.screen() == TerminalScreen::LocalMenu);

    // Disconnect (item 0)
    ctrl.handleKey(enter, 400);
    assert(ctrl.screen() == TerminalScreen::ConnectionError);
    assert(ctrl.connectionState() == ConnectionState::Disconnected);

    // Now simulate server changing host key to kKeyB -> Mismatch warning!
    mock.setSimulatedServerKey(kKeyB, "ssh-ed25519");
    // Choose [ RECONNECT ] (choice 0)
    ctrl.handleKey(enter, 410);
    assert(ctrl.screen() == TerminalScreen::PasswordPrompt);
    for (size_t i = 0; pw[i] != '\0'; ++i) {
        TerminalKeyInput k{};
        k.action = KeyInputAction::Char;
        k.ch = pw[i];
        ctrl.handleKey(k, 420);
    }
    ctrl.handleKey(enter, 430);
    mock.advanceUntilBlocked();
    ctrl.tick(440);
    assert(ctrl.screen() == TerminalScreen::HostKeyMismatch);
    assert(ctrl.dialogChoice() == 0);  // Safe default is REJECT

    // Pressing Enter immediately rejects mismatch and preserves old pinned key
    ctrl.handleKey(enter, 450);
    assert(ctrl.screen() == TerminalScreen::ConnectionError);
    assert(std::strcmp(ctrl.profiles().at(0)->pinnedFingerprint, kKeyA) == 0);
    assert(mock.passwordBufferIsAllZero());

    // Reconnect again with kKeyB (after mismatch, default button is PROFILES; move Left to RECONNECT)
    TerminalKeyInput left{};
    left.action = KeyInputAction::Left;
    ctrl.handleKey(left, 455);
    ctrl.handleKey(enter, 460);
    assert(ctrl.screen() == TerminalScreen::PasswordPrompt);
    for (size_t i = 0; pw[i] != '\0'; ++i) {
        TerminalKeyInput k{};
        k.action = KeyInputAction::Char;
        k.ch = pw[i];
        ctrl.handleKey(k, 470);
    }
    ctrl.handleKey(enter, 480);
    mock.advanceUntilBlocked();
    ctrl.tick(490);
    assert(ctrl.screen() == TerminalScreen::HostKeyMismatch);
    ctrl.handleKey(right, 500);
    assert(ctrl.dialogChoice() == 1);
    assert(!ctrl.mismatchReplaceArmed());
    ctrl.handleKey(enter, 510);  // First Enter arms replace confirmation
    assert(ctrl.mismatchReplaceArmed());
    assert(ctrl.screen() == TerminalScreen::HostKeyMismatch);
    ctrl.handleKey(enter, 520);  // Second Enter confirms replacement
    assert(std::strcmp(ctrl.profiles().at(0)->pinnedFingerprint, kKeyB) == 0);
    mock.advanceUntilBlocked();
    ctrl.tick(530);
    assert(ctrl.screen() == TerminalScreen::Terminal);
    assert(ctrl.terminalBuffer().scrollbackCount() == 0);
    assert(mock.passwordBufferIsAllZero());

    // Cancelling during PasswordPrompt scrubs password buffer
    ctrl.handleKey(ctrlEnter, 540);
    TerminalKeyInput down{};
    down.action = KeyInputAction::Down;
    ctrl.handleKey(down, 545);  // Select RECONNECT
    ctrl.handleKey(enter, 550);
    assert(ctrl.screen() == TerminalScreen::PasswordPrompt);
    TerminalKeyInput secretChar{};
    secretChar.action = KeyInputAction::Char;
    secretChar.ch = 'X';
    ctrl.handleKey(secretChar, 555);
    assert(ctrl.passwordBuffer().length() == 1);
    ctrl.handleKey(esc, 560);
    assert(ctrl.screen() == TerminalScreen::ProfileList);
    assert(ctrl.passwordBuffer().empty());
    for (size_t i = 0; i < ctrl.passwordBuffer().rawStorageSize(); ++i) {
        assert(ctrl.passwordBuffer().rawStorage()[i] == '\0');
    }
}

void testFontScaleStepsAndReflow() {
    // Verify 7 smooth zoom steps with exact LovyanGFX 16.16 fixed-point advances
    // and two intermediate steps between 1.0x->2.0x and 2.0x->3.0x.
    int prevW = 0;
    int prevH = 0;
    for (uint8_t lvl = kMinTextScale; lvl <= kMaxTextScale; ++lvl) {
        const TextScaleMetrics m = textScaleMetrics(lvl);
        assert(m.level == lvl);
        assert(m.cellW > prevW);
        assert(m.cellH > prevH);
        const int32_t sx = static_cast<int32_t>(65536.0f * m.scaleX);
        const int32_t sy = static_cast<int32_t>(65536.0f * m.scaleY);
        assert(((6 * sx) >> 16) == m.cellW);
        assert(((8 * sy) >> 16) == m.cellH);
        assert(externalVisibleCols(lvl) * m.cellW <= kExternalBodyWidthPx);
        assert(externalVisibleRows(lvl) * m.cellH <= kExternalBodyHeightPx);
        assert(internalVisibleCols(lvl) * m.cellW <= kInternalBodyWidthPx);
        assert(internalVisibleRows(lvl) * m.cellH <= kInternalBodyHeightPx);
        prevW = m.cellW;
        prevH = m.cellH;
    }

    // Write a 45-character line at 50x24, then zoom to 25x12 -> must wrap into 25 + 20 chars
    TerminalBuffer buf;
    AnsiParser parser(buf);
    const char* line45 = "0123456789abcdefghij0123456789ABCDEFGHIJ12345";
    parser.feed(line45);
    assert(buf.cursorRow() == 0);
    assert(buf.cursorCol() == 45);

    buf.resize(25, 12);
    assert(buf.cols() == 25 && buf.rows() == 12);
    assertRowPrefix(buf, 0, "0123456789abcdefghij01234");
    assertRowPrefix(buf, 1, "56789ABCDEFGHIJ12345");
    assert(buf.cursorRow() == 1);
    assert(buf.cursorCol() == 20);

    // Zoom further to 16x8 -> must wrap into 16 + 16 + 13 chars
    buf.resize(16, 8);
    assert(buf.cols() == 16 && buf.rows() == 8);
    assertRowPrefix(buf, 0, "0123456789abcdef");
    assertRowPrefix(buf, 1, "ghij0123456789AB");
    assertRowPrefix(buf, 2, "CDEFGHIJ12345");
    assert(buf.cursorRow() == 2);
    assert(buf.cursorCol() == 13);

    // Zoom back out to 50x24 -> soft-wrapped chunks rejoin into the original single line
    buf.resize(50, 24);
    assert(buf.cols() == 50 && buf.rows() == 24);
    assertRowPrefix(buf, 0, line45);
    assert(buf.cursorRow() == 0);
    assert(buf.cursorCol() == 45);

    // Writing at narrowed width wraps automatically at activeCols (not 50)
    buf.reset();
    buf.resize(16, 8);
    parser.feed("0123456789ABCDEFxy");
    assertRowPrefix(buf, 0, "0123456789ABCDEF");
    assertRowPrefix(buf, 1, "xy");
    assert(buf.cursorRow() == 1 && buf.cursorCol() == 2);
}

}  // namespace

int main() {
    testPrintableTextAndWrapping();
    testCrLfBackspaceTabBellFormFeed();
    testCursorMovementSaveRestore();
    testEraseAndEditCommands();
    testSgrAttributesAndMonochromeMapping();
    testAlternateScreen();
    testScrollRegionsAndScrollback();
    testFragmentedMalformedAndOversizedSequences();
    testUtf8FragmentationAndReplacement();
    testKeyboardEncodingAndCtrlCombinations();
    testProfileValidationAndHostKeyChecks();
    testConnectionStateMachine();
    testRingBufferOverflowAndPasswordClearing();
    testControllerEndToEndFlows();
    testFontScaleStepsAndReflow();
    std::printf("ALL TERMINAL CORE TESTS PASSED\n");
    return 0;
}
