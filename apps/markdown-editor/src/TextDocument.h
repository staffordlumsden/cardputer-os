#pragma once

#include "EditorTypes.h"

#include <cstddef>
#include <cstdint>

namespace cardputer_os {
namespace markdown_editor {

struct VisualRow {
    size_t startOffset = 0;     // Inclusive byte offset in document
    size_t endOffset = 0;       // Exclusive byte offset in document
    size_t logicalLine = 0;     // 0-based logical line index
    bool isContinuation = false;
    bool isLastOfLogicalLine = false;
};

struct CursorVisualPos {
    size_t visualRow = 0;
    size_t visualCol = 0;
    size_t logicalLine = 0;
    size_t logicalCol = 0;
    size_t totalVisualRows = 1;
};

enum class DocLoadResult : uint8_t {
    Ok = 0,
    TooLarge,
};

// Bounded, heap-free text document model with explicit distinction between
// logical lines (\n-delimited) and visually wrapped display rows.
class TextDocument {
public:
    TextDocument();

    void clear();
    DocLoadResult loadFromBuffer(const char* data, size_t len);

    const char* data() const { return buf_; }
    size_t length() const { return len_; }
    size_t capacity() const { return kMaxDocBytes; }
    size_t remainingBytes() const { return kMaxDocBytes - len_; }
    size_t cursor() const { return cursor_; }
    bool modified() const { return modified_; }
    uint32_t revision() const { return revision_; }

    void setModified(bool m) { modified_ = m; }
    void setCursor(size_t offset);

    // Editing operations (zero dynamic allocation).
    bool insertChar(char c);
    bool insertText(const char* text, size_t count);
    bool insertNewline(bool preserveIndent = true);
    bool backspace();
    bool deleteForward();

    // Cursor movement.
    bool moveLeft();
    bool moveRight();
    bool moveUp(size_t wrapCols);
    bool moveDown(size_t wrapCols);
    bool pageUp(size_t wrapCols, size_t visibleRows);
    bool pageDown(size_t wrapCols, size_t visibleRows);
    void moveLineStart();
    void moveLineEnd();

    // Logical line queries (0-based).
    size_t logicalLineCount() const;
    size_t cursorLogicalLine() const;
    size_t cursorLogicalCol() const;

    // Visual wrapping queries (streaming, zero allocation).
    CursorVisualPos computeCursorVisual(size_t wrapCols) const;
    size_t totalVisualRows(size_t wrapCols) const;
    size_t collectVisibleRows(size_t firstVisualRow,
                              size_t maxRows,
                              size_t wrapCols,
                              VisualRow* outRows) const;

    // Keeps cursorVisualRow visible within [scrollRow, scrollRow + visibleRows).
    static void clampScrollToCursor(size_t& scrollRow,
                                    size_t cursorVisualRow,
                                    size_t visibleRows,
                                    size_t totalRows);

private:
    template <typename Callback>
    void forEachVisualRow(size_t wrapCols, Callback&& cb) const;

    size_t visualPosToOffset(size_t targetRow, size_t targetCol, size_t wrapCols) const;

    char buf_[kMaxDocBytes + 1];
    size_t len_ = 0;
    size_t cursor_ = 0;
    size_t desiredCol_ = 0;
    bool hasDesiredCol_ = false;
    bool modified_ = false;
    uint32_t revision_ = 1;
};

}  // namespace markdown_editor
}  // namespace cardputer_os
