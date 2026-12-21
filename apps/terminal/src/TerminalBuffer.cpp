#include "TerminalBuffer.h"

#include <algorithm>
#include <cstring>

namespace terminal_app {

namespace {

bool isDefaultBlank(const TerminalCell& cell) {
    return cell.ch == ' ' && cell.attr == kDefaultCellAttr;
}

}  // namespace

TerminalBuffer::TerminalBuffer() {
    reset();
}

void TerminalBuffer::reset() {
    const TerminalCell blank{' ', kDefaultCellAttr};
    for (int r = 0; r < kTermRows; ++r) {
        primaryWrapped_[r] = false;
        for (int c = 0; c < kTermCols; ++c) {
            primary_[r][c] = blank;
            alternate_[r][c] = blank;
        }
    }
    altScreen_ = false;
    row_ = 0;
    col_ = 0;
    pendingWrap_ = false;
    currentAttr_ = kDefaultCellAttr;
    cursorVisible_ = true;
    autoWrap_ = true;
    originMode_ = false;
    appCursorKeys_ = false;
    scrollTop_ = 0;
    scrollBottom_ = activeRows_ - 1;
    savedCursor_ = SavedCursorState{};
    savedPrimaryForAlt_ = SavedCursorState{};
    title_[0] = '\0';
    markAllDirty();
}

void TerminalBuffer::clearScrollback() {
    scrollbackHead_ = 0;
    scrollbackCount_ = 0;
    for (size_t i = 0; i < kScrollbackLines; ++i) {
        scrollbackWrapped_[i] = false;
    }
    fullDirty_ = true;
}

void TerminalBuffer::resize(int newCols, int newRows) {
    if (newCols < 1) newCols = 1;
    if (newCols > kTermCols) newCols = kTermCols;
    if (newRows < 1) newRows = 1;
    if (newRows > kTermRows) newRows = kTermRows;

    if (newCols == activeCols_ && newRows == activeRows_) {
        return;
    }

    const int oldCols = activeCols_;
    const int oldRows = activeRows_;
    const TerminalCell blank{' ', kDefaultCellAttr};

    if (altScreen_) {
        activeCols_ = newCols;
        activeRows_ = newRows;
        row_ = clampRow(row_);
        col_ = clampCol(col_);
        pendingWrap_ = false;
        scrollTop_ = 0;
        scrollBottom_ = activeRows_ - 1;
        if (savedPrimaryForAlt_.valid) {
            savedPrimaryForAlt_.row = clampRow(savedPrimaryForAlt_.row);
            savedPrimaryForAlt_.col = clampCol(savedPrimaryForAlt_.col);
            savedPrimaryForAlt_.pendingWrap = false;
        }
        markAllDirty();
        return;
    }

    // Determine the lowest primary row that actually contains content or cursor,
    // so blank trailing screen rows do not push live text into scrollback.
    int lastUsedPrimary = row_;
    if (lastUsedPrimary < 0) lastUsedPrimary = 0;
    if (lastUsedPrimary >= oldRows) lastUsedPrimary = oldRows - 1;
    for (int r = oldRows - 1; r > lastUsedPrimary; --r) {
        if (primaryWrapped_[r]) {
            lastUsedPrimary = r;
            break;
        }
        bool hasContent = false;
        for (int c = 0; c < oldCols; ++c) {
            if (!isDefaultBlank(primary_[r][c])) {
                hasContent = true;
                break;
            }
        }
        if (hasContent) {
            lastUsedPrimary = r;
            break;
        }
    }

    const size_t totalInRows = scrollbackCount_ + static_cast<size_t>(lastUsedPrimary + 1);
    const size_t cursorInRow = scrollbackCount_ + static_cast<size_t>(row_);
    const int cursorInCol = col_;
    const bool oldPendingWrap = pendingWrap_;

    auto getInputRow = [&](size_t idx, const TerminalCell*& outCells, bool& outWrapped) {
        if (idx < scrollbackCount_) {
            const size_t oldest = (scrollbackHead_ + kScrollbackLines - scrollbackCount_) % kScrollbackLines;
            const size_t ringIdx = (oldest + idx) % kScrollbackLines;
            outCells = scrollback_[ringIdx];
            outWrapped = scrollbackWrapped_[ringIdx];
        } else {
            const int pr = static_cast<int>(idx - scrollbackCount_);
            outCells = primary_[pr];
            outWrapped = primaryWrapped_[pr];
        }
    };

    // Static staging buffers keep stack usage minimal on ESP32-S3 loopTask.
    static constexpr size_t kStagingCap = kScrollbackLines + kTermRows;
    static constexpr size_t kMaxLogicalLineCells = 512;
    static TerminalCell outRing[kStagingCap][kTermCols];
    static bool outWrapped[kStagingCap];
    static TerminalCell logicalLine[kMaxLogicalLineCells];

    size_t outCount = 0;
    auto pushOutRow = [&](const TerminalCell* cells, int count, bool wrapped) -> size_t {
        const size_t seq = outCount;
        const size_t slot = seq % kStagingCap;
        for (int c = 0; c < kTermCols; ++c) {
            outRing[slot][c] = (c < count) ? cells[c] : blank;
        }
        outWrapped[slot] = wrapped;
        ++outCount;
        return seq;
    };

    size_t newCursorOutSeq = 0;
    int newCursorCol = 0;
    bool newPendingWrap = false;
    bool cursorPlaced = false;

    size_t idx = 0;
    while (idx < totalInRows) {
        size_t lineLen = 0;
        bool cursorInLogicalLine = false;
        size_t cursorOffset = 0;
        bool segWrapped = false;

        do {
            const TerminalCell* rowCells = nullptr;
            getInputRow(idx, rowCells, segWrapped);

            const bool isLastSeg = (!segWrapped) || (idx + 1 >= totalInRows);
            int takeLen = oldCols;
            if (isLastSeg) {
                takeLen = 0;
                for (int c = oldCols - 1; c >= 0; --c) {
                    if (!isDefaultBlank(rowCells[c])) {
                        takeLen = c + 1;
                        break;
                    }
                }
            }

            if (idx == cursorInRow) {
                cursorInLogicalLine = true;
                const int effectiveCol = oldPendingWrap ? oldCols : cursorInCol;
                cursorOffset = lineLen + static_cast<size_t>(std::max(0, effectiveCol));
                if (isLastSeg && effectiveCol > takeLen) {
                    takeLen = std::min(oldCols, effectiveCol);
                }
            }

            for (int c = 0; c < takeLen && lineLen < kMaxLogicalLineCells; ++c) {
                logicalLine[lineLen++] = rowCells[c];
            }
            ++idx;
        } while (segWrapped && idx < totalInRows && lineLen < kMaxLogicalLineCells);

        if (cursorInLogicalLine && cursorOffset > lineLen) {
            cursorOffset = lineLen;
        }

        if (lineLen == 0) {
            const size_t seq = pushOutRow(nullptr, 0, false);
            if (cursorInLogicalLine) {
                newCursorOutSeq = seq;
                newCursorCol = 0;
                newPendingWrap = false;
                cursorPlaced = true;
            }
        } else {
            const size_t chunks = (lineLen + static_cast<size_t>(newCols) - 1) / static_cast<size_t>(newCols);
            const size_t firstSeq = outCount;
            for (size_t k = 0; k < chunks; ++k) {
                const size_t off = k * static_cast<size_t>(newCols);
                const int count = static_cast<int>(std::min(static_cast<size_t>(newCols), lineLen - off));
                const bool wrappedChunk = (k + 1 < chunks);
                pushOutRow(logicalLine + off, count, wrappedChunk);
            }
            if (cursorInLogicalLine) {
                if (cursorOffset >= lineLen && (lineLen % static_cast<size_t>(newCols)) == 0) {
                    newCursorOutSeq = firstSeq + chunks - 1;
                    newCursorCol = newCols - 1;
                    newPendingWrap = true;
                } else {
                    const size_t chunkIdx = cursorOffset / static_cast<size_t>(newCols);
                    newCursorOutSeq = firstSeq + std::min(chunkIdx, chunks - 1);
                    newCursorCol = static_cast<int>(cursorOffset % static_cast<size_t>(newCols));
                    newPendingWrap = false;
                }
                cursorPlaced = true;
            }
        }
    }

    // Copy staged tail back into scrollback_ and primary_.
    const size_t kept = std::min(outCount, kStagingCap);
    const size_t oldestSeq = outCount - kept;
    const size_t liveRows = std::min(kept, static_cast<size_t>(newRows));
    const size_t sbRows = std::min(kept - liveRows, kScrollbackLines);
    const size_t liveStartSeq = outCount - liveRows;
    const size_t sbStartSeq = liveStartSeq - sbRows;

    scrollbackHead_ = 0;
    scrollbackCount_ = 0;
    for (size_t i = 0; i < kScrollbackLines; ++i) {
        scrollbackWrapped_[i] = false;
    }
    for (size_t i = 0; i < sbRows; ++i) {
        const size_t slot = (sbStartSeq + i) % kStagingCap;
        std::memcpy(scrollback_[i], outRing[slot], sizeof(TerminalCell) * kTermCols);
        scrollbackWrapped_[i] = outWrapped[slot];
    }
    scrollbackCount_ = sbRows;
    scrollbackHead_ = sbRows % kScrollbackLines;

    for (int r = 0; r < kTermRows; ++r) {
        primaryWrapped_[r] = false;
        for (int c = 0; c < kTermCols; ++c) {
            primary_[r][c] = blank;
        }
    }
    for (size_t i = 0; i < liveRows; ++i) {
        const size_t slot = (liveStartSeq + i) % kStagingCap;
        std::memcpy(primary_[i], outRing[slot], sizeof(TerminalCell) * kTermCols);
        primaryWrapped_[i] = outWrapped[slot];
    }

    activeCols_ = newCols;
    activeRows_ = newRows;
    scrollTop_ = 0;
    scrollBottom_ = activeRows_ - 1;

    if (cursorPlaced) {
        if (newCursorOutSeq < liveStartSeq) {
            row_ = 0;
        } else {
            row_ = clampRow(static_cast<int>(newCursorOutSeq - liveStartSeq));
        }
        col_ = clampCol(newCursorCol);
        pendingWrap_ = newPendingWrap;
    } else {
        row_ = clampRow(row_);
        col_ = clampCol(col_);
        pendingWrap_ = false;
    }

    (void)oldestSeq;
    markAllDirty();
}

TerminalCell* TerminalBuffer::activeRow(int r) {
    return altScreen_ ? alternate_[r] : primary_[r];
}

const TerminalCell* TerminalBuffer::activeRowConst(int r) const {
    return altScreen_ ? alternate_[r] : primary_[r];
}

void TerminalBuffer::clearRowRange(int r, int cStart, int cEnd) {
    if (r < 0 || r >= activeRows_) return;
    if (cStart < 0) cStart = 0;
    if (cEnd >= activeCols_) cEnd = activeCols_ - 1;
    if (cStart > cEnd) return;
    TerminalCell* row = activeRow(r);
    const TerminalCell blank{' ', static_cast<uint8_t>(currentAttr_ & (kAttrIntensityMask | kAttrInverse))};
    for (int c = cStart; c <= cEnd; ++c) {
        row[c] = blank;
    }
    if (!altScreen_ && cEnd >= activeCols_ - 1) {
        primaryWrapped_[r] = false;
    }
    markRowDirty(r);
}

void TerminalBuffer::markRowDirty(int r) {
    if (r >= 0 && r < activeRows_) {
        dirtyRowMask_ |= (1u << static_cast<uint32_t>(r));
    }
}

void TerminalBuffer::markCursorMoved() {
    cursorDirty_ = true;
}

void TerminalBuffer::markAllDirty() {
    fullDirty_ = true;
    dirtyRowMask_ = (1u << static_cast<uint32_t>(activeRows_)) - 1u;
    cursorDirty_ = true;
    titleDirty_ = true;
}

void TerminalBuffer::clearDirty() {
    fullDirty_ = false;
    dirtyRowMask_ = 0;
    cursorDirty_ = false;
    titleDirty_ = false;
}

void TerminalBuffer::pushScrollbackRow(const TerminalCell* row, bool wrapped) {
    if (altScreen_ || !row) return;
    const TerminalCell blank{' ', kDefaultCellAttr};
    for (int c = 0; c < kTermCols; ++c) {
        scrollback_[scrollbackHead_][c] = (c < activeCols_) ? row[c] : blank;
    }
    scrollbackWrapped_[scrollbackHead_] = wrapped;
    scrollbackHead_ = (scrollbackHead_ + 1) % kScrollbackLines;
    if (scrollbackCount_ < kScrollbackLines) {
        ++scrollbackCount_;
    }
}

int TerminalBuffer::clampRow(int r) const {
    if (r < 0) return 0;
    if (r >= activeRows_) return activeRows_ - 1;
    return r;
}

int TerminalBuffer::clampCol(int c) const {
    if (c < 0) return 0;
    if (c >= activeCols_) return activeCols_ - 1;
    return c;
}

void TerminalBuffer::putChar(char c) {
    if (static_cast<uint8_t>(c) < 0x20 || static_cast<uint8_t>(c) > 0x7E) {
        c = '?';
    }

    if (pendingWrap_) {
        pendingWrap_ = false;
        if (!altScreen_) {
            primaryWrapped_[row_] = true;
        }
        col_ = 0;
        if (row_ == scrollBottom_) {
            scrollUp(1);
        } else if (row_ < activeRows_ - 1) {
            ++row_;
        }
    }

    TerminalCell* row = activeRow(row_);
    const TerminalCell nextCell{c, currentAttr_};
    if (row[col_] != nextCell) {
        row[col_] = nextCell;
        markRowDirty(row_);
    }

    if (col_ + 1 < activeCols_) {
        ++col_;
    } else if (autoWrap_) {
        pendingWrap_ = true;
    }
    markCursorMoved();
}

void TerminalBuffer::carriageReturn() {
    pendingWrap_ = false;
    if (col_ != 0) {
        col_ = 0;
        markCursorMoved();
    }
}

void TerminalBuffer::lineFeed() {
    pendingWrap_ = false;
    if (!altScreen_) {
        primaryWrapped_[row_] = false;
    }
    if (row_ == scrollBottom_) {
        scrollUp(1);
    } else if (row_ < activeRows_ - 1) {
        ++row_;
    }
    markCursorMoved();
}

void TerminalBuffer::reverseIndex() {
    pendingWrap_ = false;
    if (row_ == scrollTop_) {
        scrollDown(1);
    } else if (row_ > 0) {
        --row_;
    }
    markCursorMoved();
}

void TerminalBuffer::backspace() {
    pendingWrap_ = false;
    if (col_ > 0) {
        --col_;
        markCursorMoved();
    }
}

void TerminalBuffer::horizontalTab() {
    pendingWrap_ = false;
    const int nextStop = ((col_ / 8) + 1) * 8;
    col_ = (nextStop < activeCols_) ? nextStop : (activeCols_ - 1);
    markCursorMoved();
}

void TerminalBuffer::bell() {
    ++bellCount_;
}

void TerminalBuffer::formFeed() {
    lineFeed();
}

void TerminalBuffer::setCursorVisible(bool visible) {
    if (cursorVisible_ != visible) {
        cursorVisible_ = visible;
        markCursorMoved();
    }
}

void TerminalBuffer::setOriginMode(bool enabled) {
    originMode_ = enabled;
    pendingWrap_ = false;
    row_ = originMode_ ? scrollTop_ : 0;
    col_ = 0;
    markCursorMoved();
}

void TerminalBuffer::moveCursorUp(int n) {
    if (n <= 0) n = 1;
    pendingWrap_ = false;
    const int minRow = (row_ >= scrollTop_ && row_ <= scrollBottom_) ? scrollTop_ : 0;
    row_ = std::max(minRow, row_ - n);
    markCursorMoved();
}

void TerminalBuffer::moveCursorDown(int n) {
    if (n <= 0) n = 1;
    pendingWrap_ = false;
    const int maxRow = (row_ >= scrollTop_ && row_ <= scrollBottom_) ? scrollBottom_ : (activeRows_ - 1);
    row_ = std::min(maxRow, row_ + n);
    markCursorMoved();
}

void TerminalBuffer::moveCursorRight(int n) {
    if (n <= 0) n = 1;
    pendingWrap_ = false;
    col_ = clampCol(col_ + n);
    markCursorMoved();
}

void TerminalBuffer::moveCursorLeft(int n) {
    if (n <= 0) n = 1;
    pendingWrap_ = false;
    col_ = clampCol(col_ - n);
    markCursorMoved();
}

void TerminalBuffer::setCursorPos(int row1Based, int col1Based) {
    pendingWrap_ = false;
    int r = (row1Based <= 0 ? 1 : row1Based) - 1;
    int c = (col1Based <= 0 ? 1 : col1Based) - 1;
    if (originMode_) {
        r += scrollTop_;
        if (r > scrollBottom_) r = scrollBottom_;
    }
    row_ = clampRow(r);
    col_ = clampCol(c);
    markCursorMoved();
}

void TerminalBuffer::setCursorCol(int col1Based) {
    pendingWrap_ = false;
    col_ = clampCol((col1Based <= 0 ? 1 : col1Based) - 1);
    markCursorMoved();
}

void TerminalBuffer::setCursorRow(int row1Based) {
    pendingWrap_ = false;
    int r = (row1Based <= 0 ? 1 : row1Based) - 1;
    if (originMode_) {
        r += scrollTop_;
        if (r > scrollBottom_) r = scrollBottom_;
    }
    row_ = clampRow(r);
    markCursorMoved();
}

void TerminalBuffer::saveCursor() {
    savedCursor_.row = row_;
    savedCursor_.col = col_;
    savedCursor_.attr = currentAttr_;
    savedCursor_.originMode = originMode_;
    savedCursor_.pendingWrap = pendingWrap_;
    savedCursor_.valid = true;
}

void TerminalBuffer::restoreCursor() {
    if (!savedCursor_.valid) return;
    row_ = clampRow(savedCursor_.row);
    col_ = clampCol(savedCursor_.col);
    currentAttr_ = savedCursor_.attr;
    originMode_ = savedCursor_.originMode;
    pendingWrap_ = savedCursor_.pendingWrap;
    markCursorMoved();
}

void TerminalBuffer::eraseDisplay(int mode) {
    pendingWrap_ = false;
    if (mode == 0) {
        clearRowRange(row_, col_, activeCols_ - 1);
        for (int r = row_ + 1; r < activeRows_; ++r) {
            clearRowRange(r, 0, activeCols_ - 1);
        }
    } else if (mode == 1) {
        for (int r = 0; r < row_; ++r) {
            clearRowRange(r, 0, activeCols_ - 1);
        }
        clearRowRange(row_, 0, col_);
    } else if (mode == 2 || mode == 3) {
        for (int r = 0; r < activeRows_; ++r) {
            clearRowRange(r, 0, activeCols_ - 1);
        }
        if (mode == 3) {
            clearScrollback();
        }
    }
}

void TerminalBuffer::eraseLine(int mode) {
    pendingWrap_ = false;
    if (mode == 0) {
        clearRowRange(row_, col_, activeCols_ - 1);
    } else if (mode == 1) {
        clearRowRange(row_, 0, col_);
    } else if (mode == 2) {
        clearRowRange(row_, 0, activeCols_ - 1);
    }
}

void TerminalBuffer::insertChars(int n) {
    if (n <= 0) n = 1;
    pendingWrap_ = false;
    if (n > activeCols_ - col_) n = activeCols_ - col_;
    TerminalCell* row = activeRow(row_);
    for (int c = activeCols_ - 1; c >= col_ + n; --c) {
        row[c] = row[c - n];
    }
    clearRowRange(row_, col_, col_ + n - 1);
    markRowDirty(row_);
}

void TerminalBuffer::deleteChars(int n) {
    if (n <= 0) n = 1;
    pendingWrap_ = false;
    if (n > activeCols_ - col_) n = activeCols_ - col_;
    TerminalCell* row = activeRow(row_);
    for (int c = col_; c < activeCols_ - n; ++c) {
        row[c] = row[c + n];
    }
    clearRowRange(row_, activeCols_ - n, activeCols_ - 1);
    markRowDirty(row_);
}

void TerminalBuffer::eraseChars(int n) {
    if (n <= 0) n = 1;
    pendingWrap_ = false;
    const int endCol = std::min(activeCols_ - 1, col_ + n - 1);
    clearRowRange(row_, col_, endCol);
}

void TerminalBuffer::insertLines(int n) {
    if (n <= 0) n = 1;
    pendingWrap_ = false;
    if (row_ < scrollTop_ || row_ > scrollBottom_) return;
    const int regionCount = scrollBottom_ - row_ + 1;
    if (n > regionCount) n = regionCount;

    for (int r = scrollBottom_; r >= row_ + n; --r) {
        std::memcpy(activeRow(r), activeRow(r - n), sizeof(TerminalCell) * kTermCols);
        if (!altScreen_) {
            primaryWrapped_[r] = primaryWrapped_[r - n];
        }
        markRowDirty(r);
    }
    for (int r = row_; r < row_ + n; ++r) {
        clearRowRange(r, 0, activeCols_ - 1);
    }
}

void TerminalBuffer::deleteLines(int n) {
    if (n <= 0) n = 1;
    pendingWrap_ = false;
    if (row_ < scrollTop_ || row_ > scrollBottom_) return;
    const int regionCount = scrollBottom_ - row_ + 1;
    if (n > regionCount) n = regionCount;

    for (int r = row_; r <= scrollBottom_ - n; ++r) {
        std::memcpy(activeRow(r), activeRow(r + n), sizeof(TerminalCell) * kTermCols);
        if (!altScreen_) {
            primaryWrapped_[r] = primaryWrapped_[r + n];
        }
        markRowDirty(r);
    }
    for (int r = scrollBottom_ - n + 1; r <= scrollBottom_; ++r) {
        clearRowRange(r, 0, activeCols_ - 1);
    }
}

void TerminalBuffer::scrollUp(int n) {
    if (n <= 0) n = 1;
    const int regionHeight = scrollBottom_ - scrollTop_ + 1;
    if (n > regionHeight) n = regionHeight;

    const bool fullScreenScroll = (!altScreen_ && scrollTop_ == 0 && scrollBottom_ == activeRows_ - 1);
    if (fullScreenScroll) {
        for (int i = 0; i < n; ++i) {
            pushScrollbackRow(activeRow(scrollTop_ + i), primaryWrapped_[scrollTop_ + i]);
        }
    }

    for (int r = scrollTop_; r <= scrollBottom_ - n; ++r) {
        std::memcpy(activeRow(r), activeRow(r + n), sizeof(TerminalCell) * kTermCols);
        if (!altScreen_) {
            primaryWrapped_[r] = primaryWrapped_[r + n];
        }
        markRowDirty(r);
    }
    for (int r = scrollBottom_ - n + 1; r <= scrollBottom_; ++r) {
        clearRowRange(r, 0, activeCols_ - 1);
    }
}

void TerminalBuffer::scrollDown(int n) {
    if (n <= 0) n = 1;
    const int regionHeight = scrollBottom_ - scrollTop_ + 1;
    if (n > regionHeight) n = regionHeight;

    for (int r = scrollBottom_; r >= scrollTop_ + n; --r) {
        std::memcpy(activeRow(r), activeRow(r - n), sizeof(TerminalCell) * kTermCols);
        if (!altScreen_) {
            primaryWrapped_[r] = primaryWrapped_[r - n];
        }
        markRowDirty(r);
    }
    for (int r = scrollTop_; r < scrollTop_ + n; ++r) {
        clearRowRange(r, 0, activeCols_ - 1);
    }
}

void TerminalBuffer::setScrollRegion(int top1Based, int bottom1Based) {
    int top = (top1Based <= 0 ? 1 : top1Based) - 1;
    int bottom = (bottom1Based <= 0 ? activeRows_ : bottom1Based) - 1;
    top = clampRow(top);
    bottom = clampRow(bottom);
    if (top >= bottom) {
        scrollTop_ = 0;
        scrollBottom_ = activeRows_ - 1;
    } else {
        scrollTop_ = top;
        scrollBottom_ = bottom;
    }
    pendingWrap_ = false;
    row_ = originMode_ ? scrollTop_ : 0;
    col_ = 0;
    markCursorMoved();
}

void TerminalBuffer::enterAltScreen(bool savePrimaryCursor) {
    if (altScreen_) return;
    if (savePrimaryCursor) {
        savedPrimaryForAlt_.row = row_;
        savedPrimaryForAlt_.col = col_;
        savedPrimaryForAlt_.attr = currentAttr_;
        savedPrimaryForAlt_.originMode = originMode_;
        savedPrimaryForAlt_.pendingWrap = pendingWrap_;
        savedPrimaryForAlt_.valid = true;
    }
    altScreen_ = true;
    const TerminalCell blank{' ', kDefaultCellAttr};
    for (int r = 0; r < kTermRows; ++r) {
        for (int c = 0; c < kTermCols; ++c) {
            alternate_[r][c] = blank;
        }
    }
    row_ = 0;
    col_ = 0;
    pendingWrap_ = false;
    scrollTop_ = 0;
    scrollBottom_ = activeRows_ - 1;
    markAllDirty();
}

void TerminalBuffer::leaveAltScreen(bool restorePrimaryCursor) {
    if (!altScreen_) return;
    altScreen_ = false;
    scrollTop_ = 0;
    scrollBottom_ = activeRows_ - 1;
    if (restorePrimaryCursor && savedPrimaryForAlt_.valid) {
        row_ = clampRow(savedPrimaryForAlt_.row);
        col_ = clampCol(savedPrimaryForAlt_.col);
        currentAttr_ = savedPrimaryForAlt_.attr;
        originMode_ = savedPrimaryForAlt_.originMode;
        pendingWrap_ = savedPrimaryForAlt_.pendingWrap;
    }
    markAllDirty();
}

void TerminalBuffer::setTitle(const char* title) {
    char sanitized[kMaxTitleLen + 1] = {};
    size_t out = 0;
    if (title) {
        for (size_t i = 0; title[i] != '\0' && out < kMaxTitleLen; ++i) {
            const uint8_t ch = static_cast<uint8_t>(title[i]);
            if (ch >= 0x20 && ch <= 0x7E) {
                sanitized[out++] = static_cast<char>(ch);
            }
        }
    }
    sanitized[out] = '\0';
    if (std::strcmp(title_, sanitized) != 0) {
        copyBounded(title_, sizeof(title_), sanitized);
        titleDirty_ = true;
    }
}

const TerminalCell* TerminalBuffer::rowPtr(int displayRow, size_t scrollOffset) const {
    if (displayRow < 0) displayRow = 0;
    if (displayRow >= activeRows_) displayRow = activeRows_ - 1;

    if (altScreen_ || scrollOffset == 0 || scrollbackCount_ == 0) {
        return activeRowConst(displayRow);
    }

    if (scrollOffset > scrollbackCount_) {
        scrollOffset = scrollbackCount_;
    }

    const size_t logicalIndex = (scrollbackCount_ - scrollOffset) + static_cast<size_t>(displayRow);
    if (logicalIndex < scrollbackCount_) {
        const size_t oldest = (scrollbackHead_ + kScrollbackLines - scrollbackCount_) % kScrollbackLines;
        const size_t ringIndex = (oldest + logicalIndex) % kScrollbackLines;
        return scrollback_[ringIndex];
    }

    const int screenRow = static_cast<int>(logicalIndex - scrollbackCount_);
    return primary_[clampRow(screenRow)];
}

TerminalCell TerminalBuffer::cellAt(int displayRow, int col, size_t scrollOffset) const {
    if (col < 0 || col >= activeCols_) {
        return TerminalCell{' ', kDefaultCellAttr};
    }
    return rowPtr(displayRow, scrollOffset)[col];
}

}  // namespace terminal_app
