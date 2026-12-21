#pragma once

#include "EditorTypes.h"

#include <cstddef>
#include <cstdint>

namespace cardputer_os {
namespace markdown_editor {

constexpr size_t kMaxPreviewLineChars = 96;
constexpr size_t kMaxPreviewSpans = 16;

enum InlineStyle : uint8_t {
    kStyleNormal = 0,
    kStyleBold = 1 << 0,
    kStyleItalic = 1 << 1,
    kStyleCode = 1 << 2,
    kStyleLinkText = 1 << 3,
    kStyleLinkUrl = 1 << 4,
};

enum class PreviewLineKind : uint8_t {
    Blank = 0,
    Paragraph,
    Heading1,
    Heading2,
    Heading3,
    UnorderedList,
    OrderedList,
    TaskUnchecked,
    TaskChecked,
    Blockquote,
    CodeFenceHeader,
    CodeBlockLine,
    HorizontalRule,
};

struct PreviewSpan {
    uint16_t start = 0;
    uint16_t len = 0;
    uint8_t style = kStyleNormal;
};

struct PreviewLine {
    PreviewLineKind kind = PreviewLineKind::Blank;
    uint16_t sourceLine = 0;
    uint16_t heightPx = 16;
    uint16_t indentPx = 0;
    FontScale textScale = FontScale::Standard25x;
    bool isFirstLineOfBlock = true;
    char marker[12] = {0};
    char text[kMaxPreviewLineChars] = {0};
    uint16_t textLen = 0;
    PreviewSpan spans[kMaxPreviewSpans]{};
    uint8_t spanCount = 0;
};

struct PreviewLayoutSummary {
    size_t visibleCount = 0;
    size_t totalLines = 0;
    size_t mappedLineForSource = 0;
};

// Lightweight, zero-heap-allocation Markdown parser and viewport layout engine.
// Parses source text on demand into only the visible PreviewLine rows for the
// target viewport width and content FontScale.
class MarkdownLayout {
public:
    static PreviewLayoutSummary collectVisibleLines(const char* src,
                                                    size_t len,
                                                    uint16_t viewportWidthPx,
                                                    FontScale contentScale,
                                                    size_t scrollLine,
                                                    size_t maxOutLines,
                                                    PreviewLine* outLines,
                                                    size_t querySourceLine = 0);

    // Helper for heading visual hierarchy relative to the selected content scale.
    static FontScale headingScale(FontScale baseScale, uint8_t level);
};

}  // namespace markdown_editor
}  // namespace cardputer_os
