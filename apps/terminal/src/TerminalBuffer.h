#pragma once

#include <cstddef>
#include <cstdint>
#include "TerminalTypes.h"

namespace terminal_app {

struct SavedCursorState {
    int row = 0;
    int col = 0;
    uint8_t attr = kDefaultCellAttr;
    bool originMode = false;
    bool pendingWrap = false;
    bool valid = false;
};

class TerminalBuffer {
public:
    TerminalBuffer();

    void reset();
    void clearScrollback();
    void resize(int newCols, int newRows);

    int cols() const { return activeCols_; }
    int rows() const { return activeRows_; }
    int cursorRow() const { return row_; }
    int cursorCol() const { return col_; }
    bool cursorVisible() const { return cursorVisible_; }
    bool altScreenActive() const { return altScreen_; }
    bool appCursorKeys() const { return appCursorKeys_; }
    bool autoWrap() const { return autoWrap_; }
    bool originMode() const { return originMode_; }
    int scrollTop() const { return scrollTop_; }
    int scrollBottom() const { return scrollBottom_; }
    uint8_t currentAttr() const { return currentAttr_; }
    uint32_t bellCount() const { return bellCount_; }
    const char* title() const { return title_; }

    size_t scrollbackCount() const { return altScreen_ ? 0 : scrollbackCount_; }
    size_t maxScrollback() const { return kScrollbackLines; }

    // Character & control operations
    void putChar(char c);
    void carriageReturn();
    void lineFeed();
    void reverseIndex();
    void backspace();
    void horizontalTab();
    void bell();
    void formFeed();

    // Cursor & attribute control
    void setCurrentAttr(uint8_t attr) { currentAttr_ = attr; }
    void resetAttr() { currentAttr_ = kDefaultCellAttr; }
    void setCursorVisible(bool visible);
    void setAutoWrap(bool enabled) { autoWrap_ = enabled; }
    void setAppCursorKeys(bool enabled) { appCursorKeys_ = enabled; }
    void setOriginMode(bool enabled);

    void moveCursorUp(int n);
    void moveCursorDown(int n);
    void moveCursorRight(int n);
    void moveCursorLeft(int n);
    void setCursorPos(int row1Based, int col1Based);
    void setCursorCol(int col1Based);
    void setCursorRow(int row1Based);

    void saveCursor();
    void restoreCursor();

    // Editing & scrolling
    void eraseDisplay(int mode);
    void eraseLine(int mode);
    void insertChars(int n);
    void deleteChars(int n);
    void eraseChars(int n);
    void insertLines(int n);
    void deleteLines(int n);
    void scrollUp(int n);
    void scrollDown(int n);
    void setScrollRegion(int top1Based, int bottom1Based);

    // Alternate screen & title
    void enterAltScreen(bool savePrimaryCursor);
    void leaveAltScreen(bool restorePrimaryCursor);
    void setTitle(const char* title);

    // Cell and viewport queries (scrollOffset == 0 means live screen)
    const TerminalCell* rowPtr(int displayRow, size_t scrollOffset = 0) const;
    TerminalCell cellAt(int displayRow, int col, size_t scrollOffset = 0) const;

    // Incremental dirty tracking for renderer
    uint32_t dirtyRowMask() const { return dirtyRowMask_; }
    bool isFullDirty() const { return fullDirty_; }
    bool isCursorDirty() const { return cursorDirty_; }
    bool isTitleDirty() const { return titleDirty_; }
    bool hasAnyDirty() const {
        return fullDirty_ || dirtyRowMask_ != 0 || cursorDirty_ || titleDirty_;
    }
    void markAllDirty();
    void clearDirty();

private:
    TerminalCell* activeRow(int r);
    const TerminalCell* activeRowConst(int r) const;
    void clearRowRange(int r, int cStart, int cEnd);
    void markRowDirty(int r);
    void markCursorMoved();
    void pushScrollbackRow(const TerminalCell* row, bool wrapped);
    int clampRow(int r) const;
    int clampCol(int c) const;

    TerminalCell primary_[kTermRows][kTermCols]{};
    TerminalCell alternate_[kTermRows][kTermCols]{};
    TerminalCell scrollback_[kScrollbackLines][kTermCols]{};
    bool primaryWrapped_[kTermRows]{};
    bool scrollbackWrapped_[kScrollbackLines]{};

    int activeCols_ = kTermCols;
    int activeRows_ = kTermRows;

    size_t scrollbackHead_ = 0;
    size_t scrollbackCount_ = 0;

    bool altScreen_ = false;
    int row_ = 0;
    int col_ = 0;
    bool pendingWrap_ = false;
    uint8_t currentAttr_ = kDefaultCellAttr;
    bool cursorVisible_ = true;
    bool autoWrap_ = true;
    bool originMode_ = false;
    bool appCursorKeys_ = false;
    int scrollTop_ = 0;
    int scrollBottom_ = kTermRows - 1;

    SavedCursorState savedCursor_{};
    SavedCursorState savedPrimaryForAlt_{};

    char title_[kMaxTitleLen + 1] = {};
    uint32_t bellCount_ = 0;

    uint32_t dirtyRowMask_ = 0;
    bool fullDirty_ = true;
    bool cursorDirty_ = true;
    bool titleDirty_ = true;
};

}  // namespace terminal_app
