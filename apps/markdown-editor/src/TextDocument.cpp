#include "TextDocument.h"

#include <algorithm>
#include <cstring>

namespace cardputer_os {
namespace markdown_editor {

TextDocument::TextDocument() {
    clear();
}

void TextDocument::clear() {
    buf_[0] = '\0';
    len_ = 0;
    cursor_ = 0;
    desiredCol_ = 0;
    hasDesiredCol_ = false;
    modified_ = false;
    ++revision_;
}

DocLoadResult TextDocument::loadFromBuffer(const char* data, size_t len) {
    if (!data || len == 0) {
        clear();
        return DocLoadResult::Ok;
    }

    // Pre-check normalized length (\r\n -> \n, lone \r -> \n) without mutating
    // the current document if the incoming file exceeds kMaxDocBytes.
    size_t normLen = 0;
    for (size_t i = 0; i < len; ++i) {
        if (data[i] == '\r') {
            if (i + 1 < len && data[i + 1] == '\n') {
                ++i;
            }
            ++normLen;
        } else if (data[i] == '\0') {
            // Skip NUL bytes cleanly so C-string invariants hold.
            continue;
        } else {
            ++normLen;
        }
        if (normLen > kMaxDocBytes) {
            return DocLoadResult::TooLarge;
        }
    }

    size_t out = 0;
    for (size_t i = 0; i < len; ++i) {
        if (data[i] == '\r') {
            if (i + 1 < len && data[i + 1] == '\n') {
                ++i;
            }
            buf_[out++] = '\n';
        } else if (data[i] == '\0') {
            continue;
        } else {
            buf_[out++] = data[i];
        }
    }
    buf_[out] = '\0';
    len_ = out;
    cursor_ = 0;
    desiredCol_ = 0;
    hasDesiredCol_ = false;
    modified_ = false;
    ++revision_;
    return DocLoadResult::Ok;
}

void TextDocument::setCursor(size_t offset) {
    cursor_ = std::min(offset, len_);
    hasDesiredCol_ = false;
}

bool TextDocument::insertChar(char c) {
    if (len_ >= kMaxDocBytes) {
        return false;
    }
    if (cursor_ < len_) {
        std::memmove(buf_ + cursor_ + 1, buf_ + cursor_, len_ - cursor_);
    }
    buf_[cursor_] = c;
    ++len_;
    ++cursor_;
    buf_[len_] = '\0';
    modified_ = true;
    hasDesiredCol_ = false;
    ++revision_;
    return true;
}

bool TextDocument::insertText(const char* text, size_t count) {
    if (!text || count == 0) return true;
    if (len_ + count > kMaxDocBytes) return false;
    if (cursor_ < len_) {
        std::memmove(buf_ + cursor_ + count, buf_ + cursor_, len_ - cursor_);
    }
    std::memcpy(buf_ + cursor_, text, count);
    len_ += count;
    cursor_ += count;
    buf_[len_] = '\0';
    modified_ = true;
    hasDesiredCol_ = false;
    ++revision_;
    return true;
}

bool TextDocument::insertNewline(bool preserveIndent) {
    if (!preserveIndent) {
        return insertChar('\n');
    }

    // Find start of current logical line and measure leading spaces/tabs up to cursor.
    size_t lineStart = cursor_;
    while (lineStart > 0 && buf_[lineStart - 1] != '\n') {
        --lineStart;
    }

    size_t indentEnd = lineStart;
    while (indentEnd < cursor_ && (buf_[indentEnd] == ' ' || buf_[indentEnd] == '\t')) {
        ++indentEnd;
    }
    size_t indentLen = indentEnd - lineStart;
    if (indentLen > 16) indentLen = 16;  // Keep auto-indent bounded.

    // If the user is pressing Enter on a whitespace-only line prefix, don't
    // keep copying blank spaces.
    if (indentEnd == cursor_) {
        indentLen = 0;
    }

    if (len_ + 1 + indentLen > kMaxDocBytes) {
        // Fallback: try inserting at least the newline if space permits.
        return insertChar('\n');
    }

    char indentCopy[17];
    indentCopy[0] = '\n';
    if (indentLen > 0) {
        std::memcpy(indentCopy + 1, buf_ + lineStart, indentLen);
    }
    return insertText(indentCopy, 1 + indentLen);
}

bool TextDocument::backspace() {
    if (cursor_ == 0) return false;
    std::memmove(buf_ + cursor_ - 1, buf_ + cursor_, len_ - cursor_);
    --cursor_;
    --len_;
    buf_[len_] = '\0';
    modified_ = true;
    hasDesiredCol_ = false;
    ++revision_;
    return true;
}

bool TextDocument::deleteForward() {
    if (cursor_ >= len_) return false;
    if (cursor_ + 1 < len_) {
        std::memmove(buf_ + cursor_, buf_ + cursor_ + 1, len_ - cursor_ - 1);
    }
    --len_;
    buf_[len_] = '\0';
    modified_ = true;
    hasDesiredCol_ = false;
    ++revision_;
    return true;
}

bool TextDocument::moveLeft() {
    if (cursor_ == 0) return false;
    --cursor_;
    hasDesiredCol_ = false;
    return true;
}

bool TextDocument::moveRight() {
    if (cursor_ >= len_) return false;
    ++cursor_;
    hasDesiredCol_ = false;
    return true;
}

void TextDocument::moveLineStart() {
    while (cursor_ > 0 && buf_[cursor_ - 1] != '\n') {
        --cursor_;
    }
    hasDesiredCol_ = false;
}

void TextDocument::moveLineEnd() {
    while (cursor_ < len_ && buf_[cursor_] != '\n') {
        ++cursor_;
    }
    hasDesiredCol_ = false;
}

size_t TextDocument::logicalLineCount() const {
    size_t lines = 1;
    for (size_t i = 0; i < len_; ++i) {
        if (buf_[i] == '\n') ++lines;
    }
    return lines;
}

size_t TextDocument::cursorLogicalLine() const {
    size_t line = 0;
    for (size_t i = 0; i < cursor_; ++i) {
        if (buf_[i] == '\n') ++line;
    }
    return line;
}

size_t TextDocument::cursorLogicalCol() const {
    size_t col = 0;
    size_t i = cursor_;
    while (i > 0 && buf_[i - 1] != '\n') {
        --i;
        ++col;
    }
    return col;
}

template <typename Callback>
void TextDocument::forEachVisualRow(size_t wrapCols, Callback&& cb) const {
    const size_t cols = wrapCols == 0 ? 1 : wrapCols;
    size_t lineStart = 0;
    size_t logicalLine = 0;
    size_t visualRowIdx = 0;

    while (true) {
        size_t lineEnd = lineStart;
        while (lineEnd < len_ && buf_[lineEnd] != '\n') {
            ++lineEnd;
        }

        if (lineStart == lineEnd) {
            VisualRow row{};
            row.startOffset = lineStart;
            row.endOffset = lineEnd;
            row.logicalLine = logicalLine;
            row.isContinuation = false;
            row.isLastOfLogicalLine = true;
            if (!cb(visualRowIdx, row)) return;
            ++visualRowIdx;
        } else {
            size_t pos = lineStart;
            bool cont = false;
            while (pos < lineEnd) {
                const size_t remaining = lineEnd - pos;
                size_t take = remaining;
                if (remaining > cols) {
                    // Prefer word-wrap after the rightmost space within [pos, pos + cols).
                    size_t breakPos = 0;
                    for (size_t k = cols; k > 0; --k) {
                        if (buf_[pos + k - 1] == ' ' || buf_[pos + k - 1] == '\t') {
                            breakPos = k;
                            break;
                        }
                    }
                    take = (breakPos > 0) ? breakPos : cols;
                }

                const size_t rowEnd = pos + take;
                const bool exactFullAtLineEnd = (rowEnd == lineEnd) && (take == cols);

                VisualRow row{};
                row.startOffset = pos;
                row.endOffset = rowEnd;
                row.logicalLine = logicalLine;
                row.isContinuation = cont;
                row.isLastOfLogicalLine = (rowEnd == lineEnd) && !exactFullAtLineEnd;
                if (!cb(visualRowIdx, row)) return;
                ++visualRowIdx;

                pos = rowEnd;
                cont = true;

                // When a logical line ends on an exact multiple of `cols`, emit
                // a zero-length continuation row so a cursor at `lineEnd` renders
                // cleanly at col 0 on the next line without clipping off-screen.
                if (exactFullAtLineEnd) {
                    VisualRow tail{};
                    tail.startOffset = lineEnd;
                    tail.endOffset = lineEnd;
                    tail.logicalLine = logicalLine;
                    tail.isContinuation = true;
                    tail.isLastOfLogicalLine = true;
                    if (!cb(visualRowIdx, tail)) return;
                    ++visualRowIdx;
                }
            }
        }

        if (lineEnd >= len_) {
            break;
        }
        lineStart = lineEnd + 1;
        ++logicalLine;
    }
}

CursorVisualPos TextDocument::computeCursorVisual(size_t wrapCols) const {
    CursorVisualPos res{};
    bool found = false;
    size_t total = 0;

    forEachVisualRow(wrapCols, [&](size_t idx, const VisualRow& row) {
        total = idx + 1;
        if (!found) {
            const bool inRow = row.isLastOfLogicalLine
                                   ? (cursor_ >= row.startOffset && cursor_ <= row.endOffset)
                                   : (cursor_ >= row.startOffset && cursor_ < row.endOffset);
            if (inRow) {
                res.visualRow = idx;
                res.visualCol = cursor_ - row.startOffset;
                res.logicalLine = row.logicalLine;
                found = true;
            }
        }
        return true;
    });

    res.totalVisualRows = total > 0 ? total : 1;
    res.logicalCol = cursorLogicalCol();
    return res;
}

size_t TextDocument::totalVisualRows(size_t wrapCols) const {
    size_t total = 0;
    forEachVisualRow(wrapCols, [&](size_t idx, const VisualRow&) {
        total = idx + 1;
        return true;
    });
    return total > 0 ? total : 1;
}

size_t TextDocument::collectVisibleRows(size_t firstVisualRow,
                                        size_t maxRows,
                                        size_t wrapCols,
                                        VisualRow* outRows) const {
    if (!outRows || maxRows == 0) return 0;
    size_t collected = 0;
    forEachVisualRow(wrapCols, [&](size_t idx, const VisualRow& row) {
        if (idx < firstVisualRow) return true;
        if (collected < maxRows) {
            outRows[collected++] = row;
            return collected < maxRows;
        }
        return false;
    });
    return collected;
}

size_t TextDocument::visualPosToOffset(size_t targetRow,
                                       size_t targetCol,
                                       size_t wrapCols) const {
    size_t result = cursor_;
    bool found = false;
    forEachVisualRow(wrapCols, [&](size_t idx, const VisualRow& row) {
        if (idx == targetRow) {
            const size_t rowLen = row.endOffset - row.startOffset;
            size_t maxCol = row.isLastOfLogicalLine
                                ? rowLen
                                : (rowLen > 0 ? rowLen - 1 : 0);
            const size_t clampedCol = std::min(targetCol, maxCol);
            result = row.startOffset + clampedCol;
            found = true;
            return false;
        }
        return true;
    });
    return found ? result : cursor_;
}

bool TextDocument::moveUp(size_t wrapCols) {
    const CursorVisualPos pos = computeCursorVisual(wrapCols);
    if (!hasDesiredCol_) {
        desiredCol_ = pos.visualCol;
        hasDesiredCol_ = true;
    }
    if (pos.visualRow == 0) {
        if (cursor_ == 0) return false;
        cursor_ = 0;
        return true;
    }
    const size_t nextOffset = visualPosToOffset(pos.visualRow - 1, desiredCol_, wrapCols);
    if (nextOffset == cursor_) return false;
    cursor_ = nextOffset;
    return true;
}

bool TextDocument::moveDown(size_t wrapCols) {
    const CursorVisualPos pos = computeCursorVisual(wrapCols);
    if (!hasDesiredCol_) {
        desiredCol_ = pos.visualCol;
        hasDesiredCol_ = true;
    }
    if (pos.visualRow + 1 >= pos.totalVisualRows) {
        if (cursor_ == len_) return false;
        cursor_ = len_;
        return true;
    }
    const size_t nextOffset = visualPosToOffset(pos.visualRow + 1, desiredCol_, wrapCols);
    if (nextOffset == cursor_) return false;
    cursor_ = nextOffset;
    return true;
}

bool TextDocument::pageUp(size_t wrapCols, size_t visibleRows) {
    const size_t step = visibleRows > 1 ? visibleRows - 1 : 1;
    const CursorVisualPos pos = computeCursorVisual(wrapCols);
    if (!hasDesiredCol_) {
        desiredCol_ = pos.visualCol;
        hasDesiredCol_ = true;
    }
    const size_t targetRow = pos.visualRow > step ? (pos.visualRow - step) : 0;
    const size_t nextOffset = visualPosToOffset(targetRow, desiredCol_, wrapCols);
    if (nextOffset == cursor_) return false;
    cursor_ = nextOffset;
    return true;
}

bool TextDocument::pageDown(size_t wrapCols, size_t visibleRows) {
    const size_t step = visibleRows > 1 ? visibleRows - 1 : 1;
    const CursorVisualPos pos = computeCursorVisual(wrapCols);
    if (!hasDesiredCol_) {
        desiredCol_ = pos.visualCol;
        hasDesiredCol_ = true;
    }
    const size_t lastRow = pos.totalVisualRows > 0 ? pos.totalVisualRows - 1 : 0;
    const size_t targetRow = std::min(lastRow, pos.visualRow + step);
    const size_t nextOffset = visualPosToOffset(targetRow, desiredCol_, wrapCols);
    if (nextOffset == cursor_) return false;
    cursor_ = nextOffset;
    return true;
}

void TextDocument::clampScrollToCursor(size_t& scrollRow,
                                       size_t cursorVisualRow,
                                       size_t visibleRows,
                                       size_t totalRows) {
    const size_t vis = visibleRows == 0 ? 1 : visibleRows;
    if (cursorVisualRow < scrollRow) {
        scrollRow = cursorVisualRow;
    } else if (cursorVisualRow >= scrollRow + vis) {
        scrollRow = cursorVisualRow - vis + 1;
    }
    if (totalRows <= vis) {
        scrollRow = 0;
    } else if (scrollRow + vis > totalRows) {
        scrollRow = totalRows - vis;
    }
}

}  // namespace markdown_editor
}  // namespace cardputer_os
