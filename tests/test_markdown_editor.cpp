#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "DocumentStore.h"
#include "EditorSession.h"
#include "EditorTypes.h"
#include "MarkdownParser.h"
#include "PathSafety.h"
#include "ShortcutMap.h"
#include "TextDocument.h"

using namespace cardputer_os::markdown_editor;

namespace {

class MockFileSystem : public IFileSystem {
public:
    bool mounted = true;
    bool usbOwned = false;
    bool mountSucceeds = true;
    bool failNextWrite = false;
    bool corruptNextReadVerify = false;
    bool failSecondRename = false;
    int renameCallCount = 0;

    std::set<std::string> dirs{"/documents"};
    std::map<std::string, std::string> files;

    bool isMounted() override { return mounted && !usbOwned; }
    bool isUsbOwned() override { return usbOwned; }
    bool tryMount() override {
        if (usbOwned || !mountSucceeds) return false;
        mounted = true;
        return true;
    }

    bool exists(const char* path) override {
        if (!isMounted() || !path) return false;
        return dirs.count(path) > 0 || files.count(path) > 0;
    }

    bool mkdir(const char* path) override {
        if (!isMounted() || !path) return false;
        dirs.insert(path);
        return true;
    }

    bool remove(const char* path) override {
        if (!isMounted() || !path) return false;
        files.erase(path);
        return true;
    }

    bool rename(const char* fromPath, const char* toPath) override {
        if (!isMounted() || !fromPath || !toPath) return false;
        ++renameCallCount;
        if (failSecondRename && renameCallCount == 2) {
            return false;
        }
        auto it = files.find(fromPath);
        if (it == files.end()) return false;
        std::string content = it->second;
        files.erase(it);
        files[toPath] = content;
        return true;
    }

    bool listDir(const char* dirPath,
                 BrowserEntry* outEntries,
                 size_t maxEntries,
                 size_t& outCount) override {
        outCount = 0;
        if (!isMounted() || !dirPath || dirs.count(dirPath) == 0) return false;
        const std::string prefix = std::string(dirPath) + "/";

        for (const auto& d : dirs) {
            if (d.size() > prefix.size() && d.compare(0, prefix.size(), prefix) == 0) {
                std::string rest = d.substr(prefix.size());
                if (rest.find('/') == std::string::npos && outCount < maxEntries) {
                    BrowserEntry& e = outEntries[outCount++];
                    e = BrowserEntry{};
                    std::strncpy(e.name, rest.c_str(), sizeof(e.name) - 1);
                    e.isDir = true;
                }
            }
        }
        for (const auto& kv : files) {
            if (kv.first.size() > prefix.size() &&
                kv.first.compare(0, prefix.size(), prefix) == 0) {
                std::string rest = kv.first.substr(prefix.size());
                if (rest.find('/') == std::string::npos && outCount < maxEntries) {
                    BrowserEntry& e = outEntries[outCount++];
                    e = BrowserEntry{};
                    std::strncpy(e.name, rest.c_str(), sizeof(e.name) - 1);
                    e.isDir = false;
                    e.sizeBytes = static_cast<uint32_t>(kv.second.size());
                }
            }
        }
        return true;
    }

    bool readFile(const char* path,
                  char* outBuf,
                  size_t maxBytes,
                  size_t& outSize,
                  bool& outTooLarge) override {
        outSize = 0;
        outTooLarge = false;
        if (!isMounted() || !path) return false;
        auto it = files.find(path);
        if (it == files.end()) return false;
        if (it->second.size() > maxBytes) {
            outTooLarge = true;
            return false;
        }
        std::memcpy(outBuf, it->second.data(), it->second.size());
        if (corruptNextReadVerify && std::string(path).rfind(".tmp") != std::string::npos &&
            it->second.size() > 0) {
            corruptNextReadVerify = false;
            outBuf[0] ^= 0xFF;
        }
        outBuf[it->second.size()] = '\0';
        outSize = it->second.size();
        return true;
    }

    bool writeFile(const char* path, const char* data, size_t len) override {
        if (!isMounted() || !path) return false;
        if (failNextWrite) {
            failNextWrite = false;
            return false;
        }
        files[path] = std::string(data, len);
        return true;
    }
};

EditorKeyEvent charKey(char c, bool ctrl = false, bool shift = false, bool fn = false) {
    EditorKeyEvent ev{};
    ev.action = EditorKeyAction::Char;
    ev.ch = c;
    ev.ctrl = ctrl;
    ev.shift = shift;
    ev.fn = fn;
    return ev;
}

EditorKeyEvent actionKey(EditorKeyAction act) {
    EditorKeyEvent ev{};
    ev.action = act;
    return ev;
}

void typeString(EditorSession& s, IFileSystem& fs, const char* str, uint32_t& nowMs) {
    for (size_t i = 0; str[i] != '\0'; ++i) {
        if (str[i] == '\n') {
            s.handleKey(actionKey(EditorKeyAction::Enter), fs, nowMs);
        } else {
            s.handleKey(charKey(str[i]), fs, nowMs);
        }
        nowMs += 10;
    }
}

void testTextEditingAndWrapping() {
    TextDocument doc;
    assert(doc.length() == 0 && doc.cursor() == 0 && !doc.modified());

    // Insertion, newline with auto-indent, backspace, delete, cursor motion.
    assert(doc.insertText("  - item1", 9));
    assert(doc.modified());
    assert(doc.cursor() == 9);
    assert(doc.insertNewline(true));  // Preserves 2-space indent.
    assert(std::string(doc.data()) == "  - item1\n  ");
    assert(doc.cursor() == 12);
    assert(doc.insertText("- item2", 7));
    assert(std::string(doc.data()) == "  - item1\n  - item2");
    assert(doc.logicalLineCount() == 2);
    assert(doc.cursorLogicalLine() == 1);
    assert(doc.cursorLogicalCol() == 9);

    assert(doc.backspace());
    assert(std::string(doc.data()) == "  - item1\n  - item");
    assert(doc.moveLeft());
    assert(doc.deleteForward());
    assert(std::string(doc.data()) == "  - item1\n  - ite");

    // Word wrapping and exact-multiple line tail row (no cursor clip).
    doc.clear();
    assert(doc.loadFromBuffer("hello world foo", 15) == DocLoadResult::Ok);
    assert(doc.totalVisualRows(10) == 2);  // "hello " (6), "world foo" (9)
    VisualRow rows[4];
    const size_t n = doc.collectVisibleRows(0, 4, 10, rows);
    assert(n == 2);
    assert(rows[0].startOffset == 0 && rows[0].endOffset == 6);
    assert(rows[1].startOffset == 6 && rows[1].endOffset == 15);

    // Move cursor across wrapped lines.
    doc.setCursor(2);  // Row 0, col 2 ('l')
    assert(doc.computeCursorVisual(10).visualRow == 0);
    assert(doc.computeCursorVisual(10).visualCol == 2);
    assert(doc.moveDown(10));
    assert(doc.computeCursorVisual(10).visualRow == 1);
    assert(doc.computeCursorVisual(10).visualCol == 2);
    assert(doc.cursor() == 8);  // 'r' in "world"
    assert(doc.moveUp(10));
    assert(doc.cursor() == 2);

    // Exact-width line wraps cursor cleanly onto continuation row at col 0.
    doc.clear();
    assert(doc.loadFromBuffer("0123456789", 10) == DocLoadResult::Ok);
    doc.setCursor(10);
    const CursorVisualPos exactEnd = doc.computeCursorVisual(10);
    assert(exactEnd.visualRow == 1 && exactEnd.visualCol == 0);

    // CRLF normalization on load.
    assert(doc.loadFromBuffer("a\r\nb\rc", 6) == DocLoadResult::Ok);
    assert(std::string(doc.data()) == "a\nb\nc");
}

void testFontScaleTransitionsAndClamping() {
    assert(getFontMetrics(FontScale::Compact2x).charW == 12);
    assert(getFontMetrics(FontScale::Compact2x).lineH == 16);
    assert(getFontMetrics(FontScale::Standard25x).charW == 15);
    assert(getFontMetrics(FontScale::Standard25x).lineH == 20);
    assert(getFontMetrics(FontScale::Large3x).charW == 18);
    assert(getFontMetrics(FontScale::Large3x).lineH == 24);

    // Clamp at 2x and 3x (no wrap-around).
    assert(decreaseFontScale(FontScale::Large3x) == FontScale::Standard25x);
    assert(decreaseFontScale(FontScale::Standard25x) == FontScale::Compact2x);
    assert(decreaseFontScale(FontScale::Compact2x) == FontScale::Compact2x);
    assert(increaseFontScale(FontScale::Compact2x) == FontScale::Standard25x);
    assert(increaseFontScale(FontScale::Standard25x) == FontScale::Large3x);
    assert(increaseFontScale(FontScale::Large3x) == FontScale::Large3x);

    // Reflow preserves byte cursor while updating visual geometry.
    MockFileSystem fs;
    EditorSession s;
    s.init(true, FontScale::Standard25x, false);
    uint32_t t = 100;
    typeString(s, fs, "123456789012345678901234567890", t);  // 30 chars
    const size_t savedCursor = s.doc.cursor();
    assert(savedCursor == 30);

    // 2.5x -> 3x via Ctrl+'+' (M5Cardputer reports '+' when Ctrl+'=' is held).
    s.handleKey(charKey('+', true), fs, t += 20);
    assert(s.fontScale == FontScale::Large3x);
    assert(s.doc.cursor() == savedCursor);
    assert(s.activeSourceViewport().cols == 17);  // 306 / 18 = 17

    // Clamp at 3x.
    s.handleKey(charKey('=', true), fs, t += 20);
    assert(s.fontScale == FontScale::Large3x);
    assert(s.doc.length() == 30);  // Did NOT insert '=' into document!

    // 3x -> 2.5x -> 2x via Ctrl+'_' (M5Cardputer reports '_' when Ctrl+'-' is held).
    s.handleKey(charKey('_', true), fs, t += 20);
    assert(s.fontScale == FontScale::Standard25x);
    assert(s.activeSourceViewport().cols == 20);  // 306 / 15 = 20

    s.handleKey(charKey('_', true, false, true), fs, t += 20);  // Ctrl+Fn+-
    assert(s.fontScale == FontScale::Compact2x);
    assert(s.activeSourceViewport().cols == 25);  // 306 / 12 = 25

    // Internal screen enforces minimum 2.5x scale (matching Console scrollable launcher).
    assert(internalMinFontScale(FontScale::Compact2x) == FontScale::Standard25x);
    assert(internalMinFontScale(FontScale::Standard25x) == FontScale::Standard25x);
    assert(internalMinFontScale(FontScale::Large3x) == FontScale::Large3x);
    assert(computeViewportGeometry(false, FontScale::Compact2x).cols == 15);
    assert(computeViewportGeometry(false, FontScale::Compact2x).rows == 5);
    assert(computeViewportGeometry(false, FontScale::Standard25x).cols == 15);
    assert(computeViewportGeometry(false, FontScale::Large3x).cols == 12);

    // Clamp at 2x and never leak punctuation.
    s.handleKey(charKey('-', true), fs, t += 20);
    assert(s.fontScale == FontScale::Compact2x);
    assert(s.doc.length() == 30);
}

void testShortcutPrecedenceAndPunctuation() {
    // Cardputer ADV Ctrl mappings (both primary and value_second characters).
    assert(decodeShortcut(charKey('N', true), ShortcutContext::TextEdit).command == EditorCommand::NewDoc);
    assert(decodeShortcut(charKey('n', true), ShortcutContext::TextEdit).command == EditorCommand::NewDoc);
    assert(decodeShortcut(charKey('O', true), ShortcutContext::TextEdit).command == EditorCommand::OpenDoc);
    assert(decodeShortcut(charKey('S', true), ShortcutContext::TextEdit).command == EditorCommand::SaveDoc);
    assert(decodeShortcut(charKey('S', true, true), ShortcutContext::TextEdit).command == EditorCommand::SaveAsDoc);
    assert(decodeShortcut(charKey('P', true), ShortcutContext::TextEdit).command == EditorCommand::TogglePreview);
    assert(decodeShortcut(charKey('D', true), ShortcutContext::TextEdit).command == EditorCommand::ToggleDual);
    assert(decodeShortcut(charKey('_', true), ShortcutContext::TextEdit).command == EditorCommand::FontDecrease);
    assert(decodeShortcut(charKey('-', true), ShortcutContext::TextEdit).command == EditorCommand::FontDecrease);
    assert(decodeShortcut(charKey('+', true), ShortcutContext::TextEdit).command == EditorCommand::FontIncrease);
    assert(decodeShortcut(charKey('=', true), ShortcutContext::TextEdit).command == EditorCommand::FontIncrease);
    assert(decodeShortcut(charKey('+', true, false, true), ShortcutContext::TextEdit).command == EditorCommand::FontIncrease);

    // Unmapped Ctrl+key must NEVER insert text.
    assert(decodeShortcut(charKey('Z', true), ShortcutContext::TextEdit).command == EditorCommand::None);
    assert(decodeShortcut(charKey(';', true), ShortcutContext::TextEdit).command == EditorCommand::None);

    // Normal Markdown punctuation MUST type cleanly in TextEdit (no ctrl/fn).
    const char* mdSymbols = "#*-_=+`[]()>.;,/\\~|";
    for (size_t i = 0; mdSymbols[i] != '\0'; ++i) {
        const DecodedShortcut d = decodeShortcut(charKey(mdSymbols[i]), ShortcutContext::TextEdit);
        assert(d.command == EditorCommand::InsertChar && d.ch == mdSymbols[i]);
    }

    // Bare ; . , / navigate ONLY in ReadOnlyNav / DialogConfirm.
    assert(decodeShortcut(charKey(';'), ShortcutContext::ReadOnlyNav).command == EditorCommand::MoveUp);
    assert(decodeShortcut(charKey('.'), ShortcutContext::ReadOnlyNav).command == EditorCommand::MoveDown);
    assert(decodeShortcut(charKey(','), ShortcutContext::ReadOnlyNav).command == EditorCommand::MoveLeft);
    assert(decodeShortcut(charKey('/'), ShortcutContext::ReadOnlyNav).command == EditorCommand::MoveRight);
    assert(decodeShortcut(charKey('.'), ShortcutContext::FilenameInput).command == EditorCommand::InsertChar);

    // Fn+Enter and Ctrl+Enter open Command Menu in TextEdit / ReadOnlyNav.
    EditorKeyEvent fnEnter = actionKey(EditorKeyAction::Enter);
    fnEnter.fn = true;
    assert(decodeShortcut(fnEnter, ShortcutContext::TextEdit).command == EditorCommand::OpenMenu);
    assert(decodeShortcut(fnEnter, ShortcutContext::ReadOnlyNav).command == EditorCommand::OpenMenu);

    // Fn + shifted arrow fallback never leaks punctuation.
    assert(decodeShortcut(charKey(':', false, true, true), ShortcutContext::TextEdit).command == EditorCommand::MoveUp);
    assert(decodeShortcut(charKey('~', false, true, true), ShortcutContext::TextEdit).command == EditorCommand::Escape);
}

void testMarkdownParserAndRendererStructures() {
    const char* sample =
        "# Title One\n"
        "## Sub Heading\n"
        "### Third Level\n"
        "\n"
        "Plain **bold** and *italic* and `code` with [ADV](https://example.com).\n"
        "- Bullet item\n"
        "1. Ordered item\n"
        "- [ ] Todo open\n"
        "- [x] Todo done\n"
        "> Quoted thought\n"
        "---\n"
        "```cpp\n"
        "int x = **raw**;\n"
        "```\n"
        "![alt text](pic.png)\n";

    PreviewLine out[64];
    const PreviewLayoutSummary sum = MarkdownLayout::collectVisibleLines(
        sample, std::strlen(sample), 306, FontScale::Compact2x, 0, 64, out, 0);

    assert(sum.totalLines == sum.visibleCount);
    bool hasH1 = false, hasH2 = false, hasH3 = false, hasBlank = false;
    bool hasBold = false, hasItalic = false, hasCodeSpan = false, hasLinkText = false, hasLinkUrl = false;
    bool hasUL = false, hasOL = false, hasTodoOpen = false, hasTodoDone = false;
    bool hasQuote = false, hasHr = false, hasCodeHdr = false, hasCodeBody = false;
    bool hasDegradedImg = false;

    for (size_t i = 0; i < sum.visibleCount; ++i) {
        const PreviewLine& ln = out[i];
        if (ln.kind == PreviewLineKind::Heading1) {
            hasH1 = true;
            assert(ln.textScale == FontScale::Standard25x);  // H1 steps up from 2x -> 2.5x
            assert(std::string(ln.text) == "Title One");
        }
        if (ln.kind == PreviewLineKind::Heading2) hasH2 = true;
        if (ln.kind == PreviewLineKind::Heading3) hasH3 = true;
        if (ln.kind == PreviewLineKind::Blank) hasBlank = true;
        if (ln.kind == PreviewLineKind::UnorderedList) hasUL = true;
        if (ln.kind == PreviewLineKind::OrderedList) {
            hasOL = true;
            assert(std::string(ln.marker) == "1.");
        }
        if (ln.kind == PreviewLineKind::TaskUnchecked) hasTodoOpen = true;
        if (ln.kind == PreviewLineKind::TaskChecked) hasTodoDone = true;
        if (ln.kind == PreviewLineKind::Blockquote) hasQuote = true;
        if (ln.kind == PreviewLineKind::HorizontalRule) hasHr = true;
        if (ln.kind == PreviewLineKind::CodeFenceHeader) {
            hasCodeHdr = true;
            assert(std::string(ln.marker) == "cpp");
        }
        if (ln.kind == PreviewLineKind::CodeBlockLine) {
            hasCodeBody = true;
            // Fenced code blocks must preserve raw Markdown syntax verbatim.
            assert(std::string(ln.text).find("**raw**") != std::string::npos);
        }
        if (std::string(ln.text).find("[IMG: alt text]") != std::string::npos) {
            hasDegradedImg = true;
        }
        for (uint8_t s = 0; s < ln.spanCount; ++s) {
            if (ln.spans[s].style & kStyleBold) hasBold = true;
            if (ln.spans[s].style & kStyleItalic) hasItalic = true;
            if ((ln.spans[s].style & kStyleCode) && ln.kind == PreviewLineKind::Paragraph) hasCodeSpan = true;
            if (ln.spans[s].style & kStyleLinkText) hasLinkText = true;
            if (ln.spans[s].style & kStyleLinkUrl) hasLinkUrl = true;
        }
    }

    assert(hasH1 && hasH2 && hasH3 && hasBlank);
    assert(hasBold && hasItalic && hasCodeSpan && hasLinkText && hasLinkUrl);
    assert(hasUL && hasOL && hasTodoOpen && hasTodoDone);
    assert(hasQuote && hasHr && hasCodeHdr && hasCodeBody && hasDegradedImg);

    // Viewport slicing returns only requested window while reporting exact totalLines.
    PreviewLine slice[4];
    const PreviewLayoutSummary sliced = MarkdownLayout::collectVisibleLines(
        sample, std::strlen(sample), 306, FontScale::Standard25x, 3, 4, slice, 0);
    assert(sliced.visibleCount == 4);
    assert(sliced.totalLines > 8);
}

void testPathSafety() {
    assert(isValidDocumentName("notes.md"));
    assert(isValidDocumentName("my project-2026_v1.md"));
    assert(!isValidDocumentName(""));
    assert(!isValidDocumentName("."));
    assert(!isValidDocumentName(".."));
    assert(!isValidDocumentName("../escape.md"));
    assert(!isValidDocumentName("sub/file.md"));
    assert(!isValidDocumentName("bad\\name.md"));
    assert(!isValidDocumentName("bad:name.md"));
    assert(!isValidDocumentName("bad*name.md"));
    assert(!isValidDocumentName("trailing."));
    assert(!isValidDocumentName(" leading.md"));

    char out[kMaxPathLen];
    assert(ensureMarkdownExtension("readme", out, sizeof(out)));
    assert(std::string(out) == "readme.md");
    assert(ensureMarkdownExtension("README.MD", out, sizeof(out)));
    assert(std::string(out) == "README.MD");
    assert(!ensureMarkdownExtension("../evil", out, sizeof(out)));

    assert(normalizeDocumentDir("/documents", out, sizeof(out)));
    assert(std::string(out) == "/documents");
    assert(normalizeDocumentDir("/documents/work/notes/", out, sizeof(out)));
    assert(std::string(out) == "/documents/work/notes");
    assert(!normalizeDocumentDir("/documents/../apps", out, sizeof(out)));
    assert(!normalizeDocumentDir("/apps/markdown-editor", out, sizeof(out)));

    assert(joinDocumentPath("/documents/work", "plan.md", out, sizeof(out)));
    assert(std::string(out) == "/documents/work/plan.md");
    assert(!joinDocumentPath("/documents", "../etc", out, sizeof(out)));

    assert(parentDocumentDir("/documents/work/sub", out, sizeof(out)));
    assert(std::string(out) == "/documents/work");
    assert(parentDocumentDir("/documents", out, sizeof(out)));
    assert(std::string(out) == "/documents");  // Clamped at root.
}

void testSaveReopenAndFailureHandling() {
    MockFileSystem fs;
    TextDocument doc;
    assert(doc.loadFromBuffer("# Hello\nBody text.", 18) == DocLoadResult::Ok);

    // 1. Normal save and reopen round trip.
    assert(DocumentStore::saveDocument(fs, "/documents/hello.md", doc) == FsError::Ok);
    assert(fs.files["/documents/hello.md"] == "# Hello\nBody text.");
    assert(fs.files.count("/documents/hello.md.tmp") == 0);
    assert(fs.files.count("/documents/hello.md.bak") == 0);

    TextDocument loaded;
    assert(DocumentStore::loadDocument(fs, "/documents/hello.md", loaded) == FsError::Ok);
    assert(std::string(loaded.data()) == "# Hello\nBody text.");
    assert(!loaded.modified());

    // 2. Write failure / SD full leaves existing file intact!
    assert(doc.insertText("\nMore text", 10));
    fs.failNextWrite = true;
    assert(DocumentStore::saveDocument(fs, "/documents/hello.md", doc) == FsError::WriteFailed);
    assert(fs.files["/documents/hello.md"] == "# Hello\nBody text.");
    assert(doc.modified());  // Never silently discards or clears modified!

    // 3. Verification mismatch aborts replacement and cleans up .tmp.
    fs.corruptNextReadVerify = true;
    assert(DocumentStore::saveDocument(fs, "/documents/hello.md", doc) == FsError::VerifyFailed);
    assert(fs.files["/documents/hello.md"] == "# Hello\nBody text.");
    assert(fs.files.count("/documents/hello.md.tmp") == 0);

    // 4. Rename failure mid-replace rolls back from .bak cleanly!
    fs.renameCallCount = 0;
    fs.failSecondRename = true;
    assert(DocumentStore::saveDocument(fs, "/documents/hello.md", doc) == FsError::RenameFailed);
    fs.failSecondRename = false;
    assert(fs.files["/documents/hello.md"] == "# Hello\nBody text.");

    // 5. Missing SD card and USB mass-storage ownership checks.
    fs.mounted = false;
    fs.mountSucceeds = false;
    assert(DocumentStore::saveDocument(fs, "/documents/hello.md", doc) == FsError::NoSdCard);
    fs.mounted = true;
    fs.usbOwned = true;
    assert(DocumentStore::saveDocument(fs, "/documents/hello.md", doc) == FsError::UsbOwned);
    fs.usbOwned = false;

    // 6. Directory listing sorts directories first, then Markdown files, hides .tmp/.bak.
    fs.dirs.insert("/documents/journal");
    fs.files["/documents/zeta.md"] = "z";
    fs.files["/documents/alpha.md"] = "a";
    fs.files["/documents/notes.txt"] = "t";
    fs.files["/documents/temp.md.tmp"] = "x";
    BrowserEntry entries[16];
    size_t count = 0;
    assert(DocumentStore::listDirectory(fs, "/documents", entries, 16, count) == FsError::Ok);
    assert(count == 5);  // journal, alpha.md, hello.md, zeta.md, notes.txt
    assert(entries[0].isDir && std::string(entries[0].name) == "journal");
    assert(!entries[1].isDir && std::string(entries[1].name) == "alpha.md");
}

void testModesFocusDialogsAndUnsavedGuard() {
    MockFileSystem fs;
    EditorSession s;
    s.init(true, FontScale::Standard25x, false);
    uint32_t t = 1000;

    // Type text in Edit mode (default, external focused).
    assert(s.viewMode == ViewMode::Edit);
    assert(s.focus == DisplayFocus::External);
    typeString(s, fs, "# Heading\nHello", t);
    const size_t curBefore = s.doc.cursor();
    assert(s.doc.modified());

    // Switch Edit -> Preview -> Edit via Ctrl+P preserving cursor, content, modified.
    s.handleKey(charKey('P', true), fs, t += 20);
    assert(s.viewMode == ViewMode::Preview);
    assert(s.doc.cursor() == curBefore);
    assert(s.doc.modified());

    // Preview is read-only: typing characters does NOT alter source.
    s.handleKey(charKey('x'), fs, t += 20);
    assert(std::string(s.doc.data()) == "# Heading\nHello");

    s.handleKey(charKey('P', true), fs, t += 20);
    assert(s.viewMode == ViewMode::Edit);
    assert(s.doc.cursor() == curBefore);

    // Switch to Dual mode via Ctrl+D -> Internal focused for source editing.
    s.handleKey(charKey('D', true), fs, t += 20);
    assert(s.viewMode == ViewMode::Dual);
    assert(s.focus == DisplayFocus::Internal);

    // Typing in Dual mode edits shared document and schedules debounced preview refresh.
    s.externalDirty = false;
    s.handleKey(charKey('!'), fs, t += 20);
    assert(std::string(s.doc.data()) == "# Heading\nHello!");
    assert(s.previewRefreshPending);
    assert(!s.externalDirty);
    s.tick(t + kDualPreviewDebounceMs + 5);
    assert(!s.previewRefreshPending);
    assert(s.externalDirty);

    // Tab switches focus to External preview and back.
    s.handleKey(actionKey(EditorKeyAction::Tab), fs, t += 20);
    assert(s.focus == DisplayFocus::External);
    s.handleKey(actionKey(EditorKeyAction::Tab), fs, t += 20);
    assert(s.focus == DisplayFocus::Internal);

    // Unsaved-change guard on Ctrl+N: defaults to CANCEL!
    s.handleKey(charKey('N', true), fs, t += 20);
    assert(s.overlay == UiOverlay::ConfirmDiscard);
    assert(!s.confirmYesFocused);
    s.handleKey(actionKey(EditorKeyAction::Enter), fs, t += 20);  // Cancels!
    assert(s.overlay == UiOverlay::None);
    assert(std::string(s.doc.data()) == "# Heading\nHello!");

    // Save via Ctrl+S -> FilenameInput -> type "note" -> Enter -> saves /documents/note.md.
    s.handleKey(charKey('S', true), fs, t += 20);
    assert(s.overlay == UiOverlay::FilenameInput);
    typeString(s, fs, "note", t);
    s.handleKey(actionKey(EditorKeyAction::Enter), fs, t += 20);
    assert(s.overlay == UiOverlay::None);
    assert(!s.doc.modified());
    assert(std::string(s.currentPath) == "/documents/note.md");
    assert(fs.files["/documents/note.md"] == "# Heading\nHello!");

    // Save As onto existing file triggers ConfirmOverwrite with Cancel default.
    s.handleKey(charKey('S', true, true), fs, t += 20);  // Ctrl+Shift+S
    assert(s.overlay == UiOverlay::FilenameInput);
    s.handleKey(actionKey(EditorKeyAction::Enter), fs, t += 20);
    assert(s.overlay == UiOverlay::ConfirmOverwrite);
    assert(!s.confirmYesFocused);
    s.handleKey(actionKey(EditorKeyAction::Right), fs, t += 20);  // Focus Overwrite
    s.handleKey(actionKey(EditorKeyAction::Enter), fs, t += 20);
    assert(s.overlay == UiOverlay::None);
    assert(!s.doc.modified());

    // Internal-only fallback when external display fails: editor + menu exit still work.
    EditorSession fallback;
    fallback.init(false, FontScale::Standard25x, false);
    assert(!fallback.externalReady && fallback.focus == DisplayFocus::Internal);
    fallback.handleKey(charKey('D', true), fs, t += 20);  // Dual stays Edit safely.
    assert(fallback.viewMode == ViewMode::Edit);
    fallback.handleKey(charKey('Q', true), fs, t += 20);
    assert(fallback.requestReturnToLauncher);
}

void testLongDocumentsAndSizeBoundaries() {
    MockFileSystem fs;
    TextDocument doc;

    // 1. Single 1200-char unbroken line wraps cleanly without overflow.
    std::string longLine(1200, 'A');
    assert(doc.loadFromBuffer(longLine.data(), longLine.size()) == DocLoadResult::Ok);
    assert(doc.totalVisualRows(20) == 61);  // 60 full rows + 1 exact-end cursor tail row

    // 2. Document-size boundary at exact kMaxDocBytes (32768).
    std::string exactMax(kMaxDocBytes, 'B');
    assert(doc.loadFromBuffer(exactMax.data(), exactMax.size()) == DocLoadResult::Ok);
    assert(doc.length() == kMaxDocBytes);
    assert(!doc.insertChar('C'));  // Cleanly refuses insertion past limit.
    assert(doc.length() == kMaxDocBytes);

    // 3. Loading a file > kMaxDocBytes refuses without corrupting existing doc!
    fs.files["/documents/huge.md"] = std::string(kMaxDocBytes + 128, 'Z');
    assert(doc.loadFromBuffer("keep me safe", 12) == DocLoadResult::Ok);
    assert(DocumentStore::loadDocument(fs, "/documents/huge.md", doc) == FsError::TooLarge);
    assert(std::string(doc.data()) == "keep me safe");

    // 4. Long multi-line document (400 lines) wraps and previews cleanly.
    std::string manyLines;
    for (int i = 0; i < 400; ++i) {
        manyLines += "- Item line number test\n";
    }
    assert(doc.loadFromBuffer(manyLines.data(), manyLines.size()) == DocLoadResult::Ok);
    assert(doc.logicalLineCount() == 401);
    PreviewLine slice[10];
    const PreviewLayoutSummary sum = MarkdownLayout::collectVisibleLines(
        doc.data(), doc.length(), 306, FontScale::Standard25x, 200, 10, slice, 200);
    assert(sum.visibleCount == 10);
    assert(sum.totalLines >= 400);
}

void testMenuFallbacksAndSubdirectoryBrowser() {
    MockFileSystem fs;
    fs.dirs.insert("/documents/projects");
    fs.files["/documents/projects/spec.md"] = "# Spec\n- [x] Ready";

    EditorSession s;
    s.init(true, FontScale::Standard25x, false);
    uint32_t t = 5000;

    // Open Command Menu via Esc, cycle font scale, toggle CRT, open Shortcuts Help.
    s.handleKey(actionKey(EditorKeyAction::Esc), fs, t += 20);
    assert(s.overlay == UiOverlay::Menu);
    // Navigate down 5 times to CycleFontScale (index 5).
    for (int i = 0; i < 5; ++i) {
        s.handleKey(charKey('.'), fs, t += 10);
    }
    assert(s.menuCursor == static_cast<uint8_t>(MenuItemId::CycleFontScale));
    s.handleKey(actionKey(EditorKeyAction::Enter), fs, t += 10);
    assert(s.fontScale == FontScale::Large3x);
    assert(s.prefsChanged);

    // Move to ToggleCrt (index 6) and toggle on/off.
    s.handleKey(charKey('.'), fs, t += 10);
    assert(s.menuCursor == static_cast<uint8_t>(MenuItemId::ToggleCrt));
    s.handleKey(actionKey(EditorKeyAction::Enter), fs, t += 10);
    assert(s.crtScanlines);
    s.handleKey(actionKey(EditorKeyAction::Enter), fs, t += 10);
    assert(!s.crtScanlines);

    // Move to ShortcutsHelp (index 7) and open/close it.
    s.handleKey(charKey('.'), fs, t += 10);
    s.handleKey(actionKey(EditorKeyAction::Enter), fs, t += 10);
    assert(s.overlay == UiOverlay::HelpShortcuts);
    s.handleKey(actionKey(EditorKeyAction::Esc), fs, t += 10);
    assert(s.overlay == UiOverlay::None);

    // Open File Browser via Ctrl+O, enter "projects" directory, open spec.md, verify content.
    s.handleKey(charKey('O', true), fs, t += 20);
    assert(s.overlay == UiOverlay::FileBrowser);
    assert(s.browserCount == 1);
    assert(s.browserEntries[0].isDir && std::string(s.browserEntries[0].name) == "projects");
    s.handleKey(actionKey(EditorKeyAction::Enter), fs, t += 20);
    assert(std::string(s.browserDir) == "/documents/projects");
    assert(s.browserCount == 2);  // ".." and "spec.md"
    assert(s.browserEntries[0].isParent);
    // Move to "spec.md" and open it.
    s.handleKey(charKey('.'), fs, t += 20);
    s.handleKey(actionKey(EditorKeyAction::Enter), fs, t += 20);
    assert(s.overlay == UiOverlay::None);
    assert(std::string(s.currentPath) == "/documents/projects/spec.md");
    assert(std::string(s.doc.data()) == "# Spec\n- [x] Ready");
    assert(!s.doc.modified());

    // Internal quick-nav bar via Tab in Edit mode.
    s.handleKey(actionKey(EditorKeyAction::Tab), fs, t += 20);
    assert(s.focus == DisplayFocus::Internal);
    assert(s.internalQuickCursor == static_cast<uint8_t>(InternalQuickAction::Mode));
    s.handleKey(actionKey(EditorKeyAction::Enter), fs, t += 20);
    assert(s.viewMode == ViewMode::Preview);
}

}  // namespace

int main() {
    testTextEditingAndWrapping();
    testFontScaleTransitionsAndClamping();
    testShortcutPrecedenceAndPunctuation();
    testMarkdownParserAndRendererStructures();
    testPathSafety();
    testSaveReopenAndFailureHandling();
    testModesFocusDialogsAndUnsavedGuard();
    testLongDocumentsAndSizeBoundaries();
    testMenuFallbacksAndSubdirectoryBrowser();

    std::printf("Markdown Editor C++ host tests passed!\n");
    return 0;
}
