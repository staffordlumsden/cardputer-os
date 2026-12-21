#include "ArticleTextLayout.h"

#include <algorithm>
#include <cstring>

namespace cardputer_os {
namespace rss_reader {

namespace {

constexpr int kGlyphAdvance = 6;
constexpr int kBaseLineHeight = 8;
constexpr int kExternalReaderX = 20;
constexpr int kExternalReaderY = 88;
constexpr int kExternalReaderWidth = 280;
constexpr int kExternalReaderHeight = 104;
constexpr int kInternalReaderX = 6;
constexpr int kInternalReaderY = 47;
constexpr int kInternalReaderWidth = 228;
constexpr int kInternalReaderHeight = 64;

bool isHorizontalSpace(char value) {
    return value == ' ' || value == '\t';
}

bool isLineEnd(char value) {
    return value == '\n' || value == '\r';
}

size_t textLength(const char* text) {
    return text ? std::strlen(text) : 0;
}

}  // namespace

uint8_t clampArticleTextScale(uint8_t scale) {
    return std::max(kArticleTextScaleMin, std::min(kArticleTextScaleMax, scale));
}

size_t articleColumnsForWidth(int width, float scale) {
    const int advance = static_cast<int>(kGlyphAdvance * scale);
    return width > 0 && advance > 0 ? static_cast<size_t>(width / advance) : 1;
}

ArticleTextViewport articleTextViewport(bool external, uint8_t scale) {
    ArticleTextViewport viewport;
    const uint8_t clamped = clampArticleTextScale(scale);
    viewport.scale = external ? static_cast<float>(clamped) : 3.0f;
    viewport.x = external ? kExternalReaderX : kInternalReaderX;
    viewport.y = external ? kExternalReaderY : kInternalReaderY;
    viewport.width = external ? kExternalReaderWidth : kInternalReaderWidth;
    viewport.height = external ? kExternalReaderHeight : kInternalReaderHeight;
    viewport.lineHeight = static_cast<int>(kBaseLineHeight * viewport.scale);
    viewport.columns = articleColumnsForWidth(viewport.width, viewport.scale);
    viewport.rows = std::max<size_t>(
        1, static_cast<size_t>(viewport.height / viewport.lineHeight));
    return viewport;
}

bool articleNextLine(const char* text,
                     size_t columns,
                     size_t& cursor,
                     ArticleTextLine& outLine) {
    const size_t length = textLength(text);
    if (cursor >= length) return false;

    const size_t effectiveColumns = std::max<size_t>(1, columns);
    size_t start = cursor;
    while (start < length && isHorizontalSpace(text[start])) ++start;
    if (start >= length) {
        cursor = length;
        return false;
    }

    outLine.start = start;
    if (isLineEnd(text[start])) {
        outLine.length = 0;
        cursor = start + 1;
        if (text[start] == '\r' && cursor < length && text[cursor] == '\n') ++cursor;
        return true;
    }

    const size_t columnLimit = std::min(length, start + effectiveColumns);
    size_t limit = columnLimit;
    bool hitLineEnd = false;
    for (size_t i = start; i < columnLimit; ++i) {
        if (isLineEnd(text[i])) {
            limit = i;
            hitLineEnd = true;
            break;
        }
    }
    size_t end = limit;
    size_t next = limit;

    if (!hitLineEnd && limit == columnLimit && limit < length &&
        !isLineEnd(text[limit])) {
        size_t breakAt = start;
        bool foundBreak = false;
        for (size_t i = limit; i > start; --i) {
            if (isHorizontalSpace(text[i - 1])) {
                breakAt = i - 1;
                foundBreak = true;
                break;
            }
        }
        if (foundBreak && breakAt > start) {
            end = breakAt;
            next = breakAt + 1;
        }
    }

    while (end > start && isHorizontalSpace(text[end - 1])) --end;
    if (next < length && isHorizontalSpace(text[next])) {
        while (next < length && isHorizontalSpace(text[next])) ++next;
    }
    if (next < length && text[next] == '\r') {
        ++next;
        if (next < length && text[next] == '\n') ++next;
    } else if (next < length && text[next] == '\n') {
        ++next;
    }

    outLine.length = end - start;
    cursor = next > start ? next : start + 1;
    return true;
}

size_t articleLineCount(const char* text, size_t columns) {
    const size_t length = textLength(text);
    size_t count = 0;
    size_t cursor = 0;
    ArticleTextLine line;
    while (cursor < length && articleNextLine(text, columns, cursor, line)) {
        ++count;
    }
    return count;
}

bool articleLineAt(const char* text,
                   size_t columns,
                   size_t lineIndex,
                   ArticleTextLine& outLine) {
    const size_t length = textLength(text);
    size_t cursor = 0;
    size_t index = 0;
    while (cursor < length && articleNextLine(text, columns, cursor, outLine)) {
        if (index == lineIndex) return true;
        ++index;
    }
    return false;
}

size_t articleLineIndexForOffset(const char* text,
                                 size_t columns,
                                 size_t offset) {
    const size_t length = textLength(text);
    if (length == 0) return 0;

    const size_t target = std::min(offset, length - 1);
    size_t cursor = 0;
    size_t index = 0;
    ArticleTextLine line;
    while (cursor < length && articleNextLine(text, columns, cursor, line)) {
        if (target < line.start) return index > 0 ? index - 1 : 0;
        if (target < cursor) return index;
        ++index;
    }
    return index > 0 ? index - 1 : 0;
}

size_t articleMaxStartLine(const char* text,
                           size_t columns,
                           size_t visibleRows) {
    const size_t total = articleLineCount(text, columns);
    const size_t rows = std::max<size_t>(1, visibleRows);
    return total > rows ? total - rows : 0;
}

}  // namespace rss_reader
}  // namespace cardputer_os
