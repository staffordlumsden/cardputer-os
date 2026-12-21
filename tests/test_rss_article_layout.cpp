#include <cassert>
#include <cstdio>
#include <cstring>

#include "ArticleTextLayout.h"

using namespace cardputer_os::rss_reader;

namespace {

bool lineEquals(const char* text, const ArticleTextLine& line, const char* expected) {
    const size_t expectedLength = std::strlen(expected);
    return line.length == expectedLength &&
           std::memcmp(text + line.start, expected, expectedLength) == 0;
}

void assertNextLine(const char* text,
                    size_t columns,
                    size_t& cursor,
                    const char* expected) {
    ArticleTextLine line;
    assert(articleNextLine(text, columns, cursor, line));
    assert(lineEquals(text, line, expected));
    assert(line.length <= columns);
}

void testWordWrappingParagraphsAndHardBreaks() {
    const char* text = "One two three four\n\nNext paragraph";
    size_t cursor = 0;
    assertNextLine(text, 8, cursor, "One two");
    assertNextLine(text, 8, cursor, "three");
    assertNextLine(text, 8, cursor, "four");
    assertNextLine(text, 8, cursor, "");
    assertNextLine(text, 8, cursor, "Next");
    assertNextLine(text, 8, cursor, "paragrap");
    assertNextLine(text, 8, cursor, "h");
    ArticleTextLine unused;
    assert(!articleNextLine(text, 8, cursor, unused));

    const char* longWord = "ABCDEFGHIJK";
    cursor = 0;
    assertNextLine(longWord, 4, cursor, "ABCD");
    assertNextLine(longWord, 4, cursor, "EFGH");
    assertNextLine(longWord, 4, cursor, "IJK");
    assert(articleLineCount(longWord, 4) == 3);
}

void testLineIndexOffsetAndScrollingBounds() {
    const char* text = "ONE TWO THREE FOUR FIVE";
    assert(articleLineCount(text, 8) == 4);
    assert(articleLineIndexForOffset(text, 8, 0) == 0);
    assert(articleLineIndexForOffset(text, 8, 9) == 1);
    assert(articleLineIndexForOffset(text, 8, 18) == 2);
    assert(articleMaxStartLine(text, 8, 2) == 2);
    assert(articleMaxStartLine("SHORT", 8, 3) == 0);

    ArticleTextLine line;
    assert(articleLineAt(text, 8, 0, line) && lineEquals(text, line, "ONE TWO"));
    assert(articleLineAt(text, 8, 1, line) && lineEquals(text, line, "THREE"));
    assert(!articleLineAt(text, 8, 99, line));
}

void testEmptyLongTextAndClippingLimits() {
    assert(articleLineCount("", 10) == 0);
    assert(articleLineCount(nullptr, 10) == 0);
    ArticleTextLine line;
    assert(!articleLineAt("", 10, 0, line));

    char longText[769] = {0};
    const char* source = "alpha beta gamma delta epsilon zeta eta theta\n";
    for (size_t i = 0; i < sizeof(longText) - 1; ++i) {
        longText[i] = source[i % std::strlen(source)];
    }
    const size_t total = articleLineCount(longText, 12);
    assert(total > 20);
    for (size_t i = 0; i < total; ++i) {
        assert(articleLineAt(longText, 12, i, line));
        assert(line.length <= 12);
        if (line.length > 0) {
            assert(line.start + line.length <= std::strlen(longText));
        }
    }
}

void testViewportMetrics() {
    const ArticleTextViewport external1 = articleTextViewport(true, 1);
    assert(external1.columns == 46);
    assert(external1.rows == 13);
    assert(external1.lineHeight == 8);

    const ArticleTextViewport external2 = articleTextViewport(true, 2);
    assert(external2.columns == 23);
    assert(external2.rows == 6);
    assert(external2.lineHeight == 16);

    const ArticleTextViewport internal1 = articleTextViewport(false, 1);
    assert(internal1.columns == 12);
    assert(internal1.rows == 2);
    assert(internal1.lineHeight == 24);
    assert(internal1.scale == 3.0f);

    const ArticleTextViewport internal3 = articleTextViewport(false, 3);
    assert(internal3.columns == 12);
    assert(internal3.rows == 2);
    assert(internal3.lineHeight == 24);
    assert(clampArticleTextScale(0) == kArticleTextScaleMin);
    assert(clampArticleTextScale(9) == kArticleTextScaleMax);
}

}  // namespace

int main() {
    testWordWrappingParagraphsAndHardBreaks();
    testLineIndexOffsetAndScrollingBounds();
    testEmptyLongTextAndClippingLimits();
    testViewportMetrics();
    std::printf("RSS Reader article layout C++ host tests passed!\n");
    return 0;
}
