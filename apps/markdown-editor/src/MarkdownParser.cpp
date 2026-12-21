#include "MarkdownParser.h"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace cardputer_os {
namespace markdown_editor {

namespace {

constexpr size_t kMaxFlatInlineChars = 512;

struct FlatStyledText {
    char chars[kMaxFlatInlineChars];
    uint8_t styles[kMaxFlatInlineChars];
    size_t len = 0;

    void push(char c, uint8_t style) {
        if (len < kMaxFlatInlineChars) {
            chars[len] = c;
            styles[len] = style;
            ++len;
        }
    }

    void pushStr(const char* s, size_t n, uint8_t style) {
        for (size_t i = 0; i < n && len < kMaxFlatInlineChars; ++i) {
            chars[len] = s[i];
            styles[len] = style;
            ++len;
        }
    }
};

// Shared static parser scratch buffers keep collectVisibleLines() well within
// the 8 KiB ESP32-S3 loopTask stack (synchronous single-threaded UI usage).
FlatStyledText sFlatStyled{};
PreviewLine sScratchPreviewLine{};

bool isHorizontalRule(const char* line, size_t len) {
    char marker = '\0';
    size_t count = 0;
    for (size_t i = 0; i < len; ++i) {
        const char c = line[i];
        if (c == ' ' || c == '\t') continue;
        if (c == '-' || c == '*' || c == '_') {
            if (marker == '\0') marker = c;
            else if (marker != c) return false;
            ++count;
        } else {
            return false;
        }
    }
    return count >= 3;
}

bool isCodeFence(const char* line, size_t len, char& fenceChar, size_t& fenceCount,
                 const char*& infoStart, size_t& infoLen) {
    size_t i = 0;
    while (i < len && i < 3 && line[i] == ' ') ++i;
    if (i >= len) return false;
    const char ch = line[i];
    if (ch != '`' && ch != '~') return false;
    size_t count = 0;
    while (i < len && line[i] == ch) {
        ++count;
        ++i;
    }
    if (count < 3) return false;
    while (i < len && (line[i] == ' ' || line[i] == '\t')) ++i;
    size_t end = len;
    while (end > i && (line[end - 1] == ' ' || line[end - 1] == '\t')) --end;
    fenceChar = ch;
    fenceCount = count;
    infoStart = line + i;
    infoLen = end - i;
    return true;
}

bool isClosingFence(const char* line, size_t len, char expectedChar, size_t minCount) {
    size_t i = 0;
    while (i < len && i < 3 && line[i] == ' ') ++i;
    size_t count = 0;
    while (i < len && line[i] == expectedChar) {
        ++count;
        ++i;
    }
    if (count < minCount) return false;
    while (i < len) {
        if (line[i] != ' ' && line[i] != '\t') return false;
        ++i;
    }
    return true;
}

bool isWordChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0;
}

// Parse inline Markdown into a flat array of (char, style) pairs.
// Supports `code`, [label](url), ![alt](url), ***bolditalic***, **bold**, __bold__,
// *italic*, _italic_, and backslash escapes. Unclosed delimiters remain literal.
void parseInlineMarkdown(const char* src, size_t len, FlatStyledText& out, uint8_t baseStyle) {
    out.len = 0;
    size_t i = 0;
    while (i < len && out.len < kMaxFlatInlineChars) {
        // Backslash escape for ASCII punctuation.
        if (src[i] == '\\' && i + 1 < len &&
            std::ispunct(static_cast<unsigned char>(src[i + 1]))) {
            out.push(src[i + 1], baseStyle);
            i += 2;
            continue;
        }

        // Inline code: `code`
        if (src[i] == '`') {
            size_t close = i + 1;
            while (close < len && src[close] != '`') ++close;
            if (close < len && close > i + 1) {
                out.pushStr(src + i + 1, close - (i + 1),
                            static_cast<uint8_t>(baseStyle | kStyleCode));
                i = close + 1;
                continue;
            }
        }

        // Image: ![alt](url) -> graceful readable degradation "[IMG: alt]"
        if (src[i] == '!' && i + 1 < len && src[i + 1] == '[') {
            size_t closeBr = i + 2;
            while (closeBr < len && src[closeBr] != ']') ++closeBr;
            if (closeBr + 1 < len && src[closeBr + 1] == '(') {
                size_t closePar = closeBr + 2;
                while (closePar < len && src[closePar] != ')') ++closePar;
                if (closePar < len) {
                    const size_t altLen = closeBr - (i + 2);
                    out.pushStr("[IMG", 4, static_cast<uint8_t>(baseStyle | kStyleLinkUrl));
                    if (altLen > 0) {
                        out.pushStr(": ", 2, static_cast<uint8_t>(baseStyle | kStyleLinkUrl));
                        out.pushStr(src + i + 2, altLen,
                                    static_cast<uint8_t>(baseStyle | kStyleLinkText));
                    }
                    out.push(']', static_cast<uint8_t>(baseStyle | kStyleLinkUrl));
                    i = closePar + 1;
                    continue;
                }
            }
        }

        // Link: [label](destination)
        if (src[i] == '[') {
            size_t closeBr = i + 1;
            while (closeBr < len && src[closeBr] != ']') ++closeBr;
            if (closeBr + 1 < len && src[closeBr + 1] == '(') {
                size_t closePar = closeBr + 2;
                while (closePar < len && src[closePar] != ')') ++closePar;
                if (closePar < len) {
                    const size_t labelLen = closeBr - (i + 1);
                    const size_t urlLen = closePar - (closeBr + 2);
                    if (labelLen > 0) {
                        out.pushStr(src + i + 1, labelLen,
                                    static_cast<uint8_t>(baseStyle | kStyleLinkText));
                    }
                    if (urlLen > 0) {
                        if (labelLen > 0) out.push(' ', baseStyle);
                        out.push('(', static_cast<uint8_t>(baseStyle | kStyleLinkUrl));
                        out.pushStr(src + closeBr + 2, urlLen,
                                    static_cast<uint8_t>(baseStyle | kStyleLinkUrl));
                        out.push(')', static_cast<uint8_t>(baseStyle | kStyleLinkUrl));
                    }
                    i = closePar + 1;
                    continue;
                }
            }
        }

        // Bold + Italic: ***text*** or ___text___
        if (i + 2 < len && ((src[i] == '*' && src[i + 1] == '*' && src[i + 2] == '*') ||
                            (src[i] == '_' && src[i + 1] == '_' && src[i + 2] == '_'))) {
            const char d = src[i];
            size_t close = i + 3;
            bool found = false;
            while (close + 2 < len) {
                if (src[close] == d && src[close + 1] == d && src[close + 2] == d) {
                    found = true;
                    break;
                }
                ++close;
            }
            if (found && close > i + 3) {
                out.pushStr(src + i + 3, close - (i + 3),
                            static_cast<uint8_t>(baseStyle | kStyleBold | kStyleItalic));
                i = close + 3;
                continue;
            }
        }

        // Bold: **text** or __text__
        if (i + 1 < len && ((src[i] == '*' && src[i + 1] == '*') ||
                            (src[i] == '_' && src[i + 1] == '_'))) {
            const char d = src[i];
            size_t close = i + 2;
            bool found = false;
            while (close + 1 < len) {
                if (src[close] == d && src[close + 1] == d) {
                    found = true;
                    break;
                }
                ++close;
            }
            if (found && close > i + 2) {
                // Allow inline code or italic inside bold via simple inner scan.
                for (size_t k = i + 2; k < close; ++k) {
                    if (src[k] == '`' && k + 1 < close) {
                        size_t cEnd = k + 1;
                        while (cEnd < close && src[cEnd] != '`') ++cEnd;
                        if (cEnd < close && cEnd > k + 1) {
                            out.pushStr(src + k + 1, cEnd - (k + 1),
                                        static_cast<uint8_t>(baseStyle | kStyleBold | kStyleCode));
                            k = cEnd;
                            continue;
                        }
                    }
                    out.push(src[k], static_cast<uint8_t>(baseStyle | kStyleBold));
                }
                i = close + 2;
                continue;
            }
        }

        // Italic: *text* or _text_ (avoid intra-word snake_case for '_')
        if (src[i] == '*' || src[i] == '_') {
            const char d = src[i];
            const bool prevWord = (i > 0) && isWordChar(src[i - 1]);
            const bool validOpen = (d == '*') || !prevWord;
            if (validOpen && i + 1 < len && src[i + 1] != ' ' && src[i + 1] != d) {
                size_t close = i + 1;
                bool found = false;
                while (close < len) {
                    if (src[close] == d && src[close - 1] != ' ') {
                        const bool nextWord = (close + 1 < len) && isWordChar(src[close + 1]);
                        if (d == '*' || !nextWord) {
                            found = true;
                            break;
                        }
                    }
                    ++close;
                }
                if (found && close > i + 1) {
                    out.pushStr(src + i + 1, close - (i + 1),
                                static_cast<uint8_t>(baseStyle | kStyleItalic));
                    i = close + 1;
                    continue;
                }
            }
        }

        out.push(src[i], baseStyle);
        ++i;
    }
}

void buildPreviewLineFromFlat(const FlatStyledText& flat,
                              size_t start,
                              size_t end,
                              PreviewLine& out) {
    out.textLen = 0;
    out.spanCount = 0;

    const size_t clampedLen = std::min(end - start, kMaxPreviewLineChars - 1);
    for (size_t i = 0; i < clampedLen; ++i) {
        const char ch = flat.chars[start + i];
        const uint8_t st = flat.styles[start + i];
        out.text[out.textLen] = ch;
        if (out.spanCount == 0 || out.spans[out.spanCount - 1].style != st) {
            if (out.spanCount < kMaxPreviewSpans) {
                PreviewSpan& sp = out.spans[out.spanCount++];
                sp.start = out.textLen;
                sp.len = 1;
                sp.style = st;
            } else {
                out.spans[out.spanCount - 1].len++;
            }
        } else {
            out.spans[out.spanCount - 1].len++;
        }
        ++out.textLen;
    }
    out.text[out.textLen] = '\0';
}

}  // namespace

FontScale MarkdownLayout::headingScale(FontScale baseScale, uint8_t level) {
    if (level == 1) {
        // Step up one level for H1 when room allows; keep 3x legible at Large.
        return increaseFontScale(baseScale);
    }
    return baseScale;
}

PreviewLayoutSummary MarkdownLayout::collectVisibleLines(const char* src,
                                                         size_t len,
                                                         uint16_t viewportWidthPx,
                                                         FontScale contentScale,
                                                         size_t scrollLine,
                                                         size_t maxOutLines,
                                                         PreviewLine* outLines,
                                                         size_t querySourceLine) {
    PreviewLayoutSummary summary{};
    if (!src) len = 0;

    bool inCodeFence = false;
    char activeFenceChar = '`';
    size_t activeFenceCount = 3;
    bool mappedFound = false;

    auto emitLine = [&](const PreviewLine& line) {
        if (!mappedFound && line.sourceLine >= querySourceLine) {
            summary.mappedLineForSource = summary.totalLines;
            mappedFound = true;
        }
        if (outLines && summary.totalLines >= scrollLine &&
            summary.visibleCount < maxOutLines) {
            outLines[summary.visibleCount++] = line;
        }
        ++summary.totalLines;
    };

    auto emitWrappedFlat = [&](const FlatStyledText& flat,
                               PreviewLineKind kind,
                               uint16_t srcLine,
                               uint16_t indentPx,
                               FontScale scale,
                               uint16_t extraHeightPx,
                               const char* marker) {
        const FontMetrics fm = getFontMetrics(scale);
        const uint16_t availPx = (viewportWidthPx > indentPx + fm.charW)
                                     ? (viewportWidthPx - indentPx)
                                     : fm.charW;
        const size_t maxCols = std::max<size_t>(1, availPx / fm.charW);

        if (flat.len == 0) {
            sScratchPreviewLine = PreviewLine{};
            sScratchPreviewLine.kind = kind;
            sScratchPreviewLine.sourceLine = srcLine;
            sScratchPreviewLine.heightPx = fm.lineH + extraHeightPx;
            sScratchPreviewLine.indentPx = indentPx;
            sScratchPreviewLine.textScale = scale;
            sScratchPreviewLine.isFirstLineOfBlock = true;
            if (marker) {
                std::strncpy(sScratchPreviewLine.marker, marker, sizeof(sScratchPreviewLine.marker) - 1);
            }
            emitLine(sScratchPreviewLine);
            return;
        }

        size_t pos = 0;
        bool first = true;
        while (pos < flat.len) {
            // Trim leading space on wrapped continuation lines (not code blocks).
            if (!first && kind != PreviewLineKind::CodeBlockLine) {
                while (pos < flat.len && flat.chars[pos] == ' ') ++pos;
                if (pos >= flat.len) break;
            }

            const size_t remaining = flat.len - pos;
            size_t take = remaining;
            if (remaining > maxCols) {
                size_t breakPos = 0;
                if (kind != PreviewLineKind::CodeBlockLine) {
                    for (size_t k = maxCols; k > 0; --k) {
                        if (flat.chars[pos + k - 1] == ' ') {
                            breakPos = k;
                            break;
                        }
                    }
                }
                take = (breakPos > 0) ? breakPos : maxCols;
            }

            size_t trimEnd = pos + take;
            if (kind != PreviewLineKind::CodeBlockLine && trimEnd < flat.len) {
                while (trimEnd > pos && flat.chars[trimEnd - 1] == ' ') {
                    --trimEnd;
                }
                if (trimEnd == pos) trimEnd = pos + take;
            }

            sScratchPreviewLine = PreviewLine{};
            sScratchPreviewLine.kind = kind;
            sScratchPreviewLine.sourceLine = srcLine;
            sScratchPreviewLine.indentPx = indentPx;
            sScratchPreviewLine.textScale = scale;
            sScratchPreviewLine.isFirstLineOfBlock = first;
            if (first && marker) {
                std::strncpy(sScratchPreviewLine.marker, marker, sizeof(sScratchPreviewLine.marker) - 1);
            }
            buildPreviewLineFromFlat(flat, pos, trimEnd, sScratchPreviewLine);
            const bool isLast = (pos + take >= flat.len);
            sScratchPreviewLine.heightPx = fm.lineH + (isLast ? extraHeightPx : 0);
            emitLine(sScratchPreviewLine);

            pos += take;
            first = false;
        }
    };

    const FontMetrics baseFm = getFontMetrics(contentScale);
    FlatStyledText& flat = sFlatStyled;
    flat.len = 0;

    size_t lineStart = 0;
    uint16_t srcLine = 0;

    while (true) {
        size_t lineEnd = lineStart;
        while (lineEnd < len && src[lineEnd] != '\n') {
            ++lineEnd;
        }
        const char* line = src + lineStart;
        const size_t lineLen = lineEnd - lineStart;

        if (inCodeFence) {
            if (isClosingFence(line, lineLen, activeFenceChar, activeFenceCount)) {
                inCodeFence = false;
            } else {
                flat.len = 0;
                for (size_t i = 0; i < lineLen; ++i) {
                    if (line[i] == '\t') {
                        flat.pushStr("  ", 2, kStyleCode);
                    } else {
                        flat.push(line[i], kStyleCode);
                    }
                }
                emitWrappedFlat(flat, PreviewLineKind::CodeBlockLine, srcLine,
                                8, contentScale, 0, nullptr);
            }
        } else {
            char fChar = '`';
            size_t fCount = 0;
            const char* infoStart = nullptr;
            size_t infoLen = 0;

            // Check blank line.
            size_t nonWs = 0;
            while (nonWs < lineLen && (line[nonWs] == ' ' || line[nonWs] == '\t')) {
                ++nonWs;
            }

            if (nonWs == lineLen) {
                sScratchPreviewLine = PreviewLine{};
                sScratchPreviewLine.kind = PreviewLineKind::Blank;
                sScratchPreviewLine.sourceLine = srcLine;
                sScratchPreviewLine.heightPx = std::max<uint16_t>(8, baseFm.lineH / 2);
                sScratchPreviewLine.textScale = contentScale;
                emitLine(sScratchPreviewLine);
            } else if (isCodeFence(line, lineLen, fChar, fCount, infoStart, infoLen)) {
                inCodeFence = true;
                activeFenceChar = fChar;
                activeFenceCount = fCount;
                sScratchPreviewLine = PreviewLine{};
                sScratchPreviewLine.kind = PreviewLineKind::CodeFenceHeader;
                sScratchPreviewLine.sourceLine = srcLine;
                sScratchPreviewLine.heightPx = 14;
                sScratchPreviewLine.indentPx = 4;
                sScratchPreviewLine.textScale = FontScale::Compact2x;
                if (infoLen > 0) {
                    const size_t copyLen = std::min(infoLen, sizeof(sScratchPreviewLine.marker) - 1);
                    std::memcpy(sScratchPreviewLine.marker, infoStart, copyLen);
                    sScratchPreviewLine.marker[copyLen] = '\0';
                } else {
                    std::strcpy(sScratchPreviewLine.marker, "CODE");
                }
                emitLine(sScratchPreviewLine);
            } else if (isHorizontalRule(line, lineLen)) {
                sScratchPreviewLine = PreviewLine{};
                sScratchPreviewLine.kind = PreviewLineKind::HorizontalRule;
                sScratchPreviewLine.sourceLine = srcLine;
                sScratchPreviewLine.heightPx = std::max<uint16_t>(10, baseFm.lineH / 2);
                sScratchPreviewLine.textScale = contentScale;
                emitLine(sScratchPreviewLine);
            } else if (line[nonWs] == '#') {
                // ATX Heading (#, ##, ###, and ####..###### degraded to H3).
                size_t hashes = 0;
                while (nonWs + hashes < lineLen && line[nonWs + hashes] == '#' && hashes < 6) {
                    ++hashes;
                }
                if (nonWs + hashes == lineLen || line[nonWs + hashes] == ' ' ||
                    line[nonWs + hashes] == '\t') {
                    size_t textStart = nonWs + hashes;
                    while (textStart < lineLen &&
                           (line[textStart] == ' ' || line[textStart] == '\t')) {
                        ++textStart;
                    }
                    // Strip optional trailing whitespace and optional closing ATX hashes.
                    size_t textEnd = lineLen;
                    while (textEnd > textStart &&
                           (line[textEnd - 1] == ' ' || line[textEnd - 1] == '\t')) {
                        --textEnd;
                    }
                    if (textEnd > textStart && line[textEnd - 1] == '#') {
                        size_t hashEnd = textEnd;
                        while (hashEnd > textStart && line[hashEnd - 1] == '#') {
                            --hashEnd;
                        }
                        if (hashEnd == textStart ||
                            line[hashEnd - 1] == ' ' || line[hashEnd - 1] == '\t') {
                            textEnd = hashEnd;
                            while (textEnd > textStart &&
                                   (line[textEnd - 1] == ' ' || line[textEnd - 1] == '\t')) {
                                --textEnd;
                            }
                        }
                    }
                    const uint8_t level = hashes == 1 ? 1 : (hashes == 2 ? 2 : 3);
                    const PreviewLineKind hKind =
                        level == 1 ? PreviewLineKind::Heading1
                                   : (level == 2 ? PreviewLineKind::Heading2
                                                 : PreviewLineKind::Heading3);
                    const FontScale hScale = headingScale(contentScale, level);
                    parseInlineMarkdown(line + textStart, textEnd - textStart, flat, kStyleBold);
                    const uint16_t extraH = level == 1 ? 8 : (level == 2 ? 6 : 4);
                    emitWrappedFlat(flat, hKind, srcLine, level == 1 ? 6 : (level == 2 ? 6 : 5),
                                    hScale, extraH, nullptr);
                } else {
                    parseInlineMarkdown(line + nonWs, lineLen - nonWs, flat, kStyleNormal);
                    emitWrappedFlat(flat, PreviewLineKind::Paragraph, srcLine, 0,
                                    contentScale, 0, nullptr);
                }
            } else if (line[nonWs] == '>') {
                // Blockquote.
                size_t textStart = nonWs + 1;
                if (textStart < lineLen && line[textStart] == ' ') ++textStart;
                parseInlineMarkdown(line + textStart, lineLen - textStart, flat, kStyleNormal);
                emitWrappedFlat(flat, PreviewLineKind::Blockquote, srcLine, 12,
                                contentScale, 0, nullptr);
            } else {
                // Check Task list / Unordered list / Ordered list.
                const size_t indentLevels = std::min<size_t>(3, nonWs / 2);
                const uint16_t extraIndent = static_cast<uint16_t>(indentLevels * 10);

                bool matchedList = false;
                // Unordered or task list: "- ", "* ", "+ "
                if ((line[nonWs] == '-' || line[nonWs] == '*' || line[nonWs] == '+') &&
                    nonWs + 1 < lineLen && (line[nonWs + 1] == ' ' || line[nonWs + 1] == '\t')) {
                    size_t contentStart = nonWs + 2;
                    while (contentStart < lineLen && line[contentStart] == ' ') ++contentStart;

                    // Task list check: [ ] or [x] / [X]
                    if (contentStart + 2 < lineLen && line[contentStart] == '[' &&
                        (line[contentStart + 1] == ' ' || line[contentStart + 1] == 'x' ||
                         line[contentStart + 1] == 'X') &&
                        line[contentStart + 2] == ']' &&
                        (contentStart + 3 == lineLen || line[contentStart + 3] == ' ')) {
                        const bool checked = (line[contentStart + 1] != ' ');
                        size_t taskText = contentStart + 3;
                        while (taskText < lineLen && line[taskText] == ' ') ++taskText;
                        parseInlineMarkdown(line + taskText, lineLen - taskText, flat, kStyleNormal);
                        const uint16_t boxIndent = static_cast<uint16_t>(
                            extraIndent + baseFm.charW + 6);
                        emitWrappedFlat(flat,
                                        checked ? PreviewLineKind::TaskChecked
                                                : PreviewLineKind::TaskUnchecked,
                                        srcLine, boxIndent, contentScale, 0,
                                        checked ? "[X]" : "[ ]");
                        matchedList = true;
                    } else {
                        parseInlineMarkdown(line + contentStart, lineLen - contentStart,
                                            flat, kStyleNormal);
                        const uint16_t bulletIndent = static_cast<uint16_t>(extraIndent + 14);
                        emitWrappedFlat(flat, PreviewLineKind::UnorderedList, srcLine,
                                        bulletIndent, contentScale, 0, "*");
                        matchedList = true;
                    }
                }

                // Ordered list: digits + ". "
                if (!matchedList && std::isdigit(static_cast<unsigned char>(line[nonWs]))) {
                    size_t dEnd = nonWs;
                    while (dEnd < lineLen && dEnd - nonWs < 4 &&
                           std::isdigit(static_cast<unsigned char>(line[dEnd]))) {
                        ++dEnd;
                    }
                    if (dEnd + 1 < lineLen && (line[dEnd] == '.' || line[dEnd] == ')') &&
                        line[dEnd + 1] == ' ') {
                        char numMarker[12] = {0};
                        const size_t mLen = std::min<size_t>(dEnd - nonWs + 1, sizeof(numMarker) - 1);
                        std::memcpy(numMarker, line + nonWs, mLen);
                        numMarker[mLen] = '\0';

                        size_t contentStart = dEnd + 2;
                        while (contentStart < lineLen && line[contentStart] == ' ') ++contentStart;
                        parseInlineMarkdown(line + contentStart, lineLen - contentStart,
                                            flat, kStyleNormal);
                        const uint16_t numIndent = static_cast<uint16_t>(
                            extraIndent + (mLen + 1) * baseFm.charW);
                        emitWrappedFlat(flat, PreviewLineKind::OrderedList, srcLine,
                                        numIndent, contentScale, 0, numMarker);
                        matchedList = true;
                    }
                }

                if (!matchedList) {
                    parseInlineMarkdown(line + nonWs, lineLen - nonWs, flat, kStyleNormal);
                    emitWrappedFlat(flat, PreviewLineKind::Paragraph, srcLine, 0,
                                    contentScale, 0, nullptr);
                }
            }
        }

        if (lineEnd >= len) break;
        lineStart = lineEnd + 1;
        ++srcLine;
    }

    if (!mappedFound && summary.totalLines > 0) {
        summary.mappedLineForSource = summary.totalLines - 1;
    }
    return summary;
}

}  // namespace markdown_editor
}  // namespace cardputer_os
