#pragma once

#include <cstddef>
#include <cstdint>

namespace cardputer_os {
namespace rss_reader {

constexpr uint8_t kArticleTextScaleMin = 1;
constexpr uint8_t kArticleTextScaleMax = 3;

struct ArticleTextLine {
    size_t start = 0;
    size_t length = 0;
};

struct ArticleTextViewport {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    int lineHeight = 8;
    size_t columns = 1;
    size_t rows = 1;
    float scale = static_cast<float>(kArticleTextScaleMin);
};

uint8_t clampArticleTextScale(uint8_t scale);
size_t articleColumnsForWidth(int width, float scale);

// Independent internal and external reading geometry. The model shares one
// source-text anchor; each display applies these metrics when it renders.
ArticleTextViewport articleTextViewport(bool external, uint8_t scale);

// Bounded, allocation-free word wrapping. Newlines create explicit line
// boundaries and overlong words are hard-wrapped at the viewport column count.
bool articleNextLine(const char* text,
                     size_t columns,
                     size_t& cursor,
                     ArticleTextLine& outLine);
size_t articleLineCount(const char* text, size_t columns);
bool articleLineAt(const char* text,
                   size_t columns,
                   size_t lineIndex,
                   ArticleTextLine& outLine);
size_t articleLineIndexForOffset(const char* text,
                                 size_t columns,
                                 size_t offset);
size_t articleMaxStartLine(const char* text,
                           size_t columns,
                           size_t visibleRows);

}  // namespace rss_reader
}  // namespace cardputer_os
