#include "FeedParser.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace cardputer_os {
namespace rss_reader {

namespace {

constexpr size_t kMaxMarkupScratch = 4096;

char sDecodedMarkup[kMaxMarkupScratch + 1];
char sSecondDecodedMarkup[kMaxMarkupScratch + 1];

bool equalsIgnoreCaseN(const char* a, const char* b, size_t length) {
    for (size_t i = 0; i < length; ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) !=
            std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

bool startsWithIgnoreCaseN(const char* text,
                           size_t length,
                           const char* prefix) {
    const size_t prefixLength = std::strlen(prefix);
    return length >= prefixLength && equalsIgnoreCaseN(text, prefix, prefixLength);
}

void copyBounded(char* destination, size_t capacity, const char* source) {
    if (!destination || capacity == 0) return;
    if (!source) {
        destination[0] = '\0';
        return;
    }
    std::strncpy(destination, source, capacity - 1);
    destination[capacity - 1] = '\0';
}

bool isTagBoundary(char value) {
    return value == '>' || value == '/' || value == ' ' || value == '\t' ||
           value == '\r' || value == '\n';
}

size_t localTagNameStart(const char* data,
                         size_t nameStart,
                         size_t end) {
    for (size_t i = nameStart; i < end; ++i) {
        if (data[i] == ':') return i + 1;
        if (isTagBoundary(data[i])) break;
    }
    return nameStart;
}

size_t findTagOpen(const char* data,
                   size_t begin,
                   size_t end,
                   const char* tag) {
    if (!data || !tag) return end;
    const size_t tagLength = std::strlen(tag);
    for (size_t i = begin; i + tagLength + 1 < end; ++i) {
        if (data[i] != '<') continue;
        if (i + 1 + tagLength < end &&
            equalsIgnoreCaseN(data + i + 1, tag, tagLength) &&
            isTagBoundary(data[i + 1 + tagLength])) {
            return i;
        }
        const size_t nameStart = localTagNameStart(data, i + 1, end);
        if (nameStart + tagLength >= end) continue;
        if (!equalsIgnoreCaseN(data + nameStart, tag, tagLength)) continue;
        if (!isTagBoundary(data[nameStart + tagLength])) continue;
        return i;
    }
    return end;
}

size_t findTagClose(const char* data,
                    size_t begin,
                    size_t end,
                    const char* tag) {
    if (!data || !tag) return end;
    const size_t tagLength = std::strlen(tag);
    for (size_t i = begin; i + tagLength + 3 <= end; ++i) {
        if (data[i] != '<' || data[i + 1] != '/') continue;
        if (i + 2 + tagLength <= end &&
            equalsIgnoreCaseN(data + i + 2, tag, tagLength) &&
            isTagBoundary(data[i + 2 + tagLength])) {
            return i;
        }
        const size_t nameStart = localTagNameStart(data, i + 2, end);
        if (nameStart + tagLength > end) continue;
        if (!equalsIgnoreCaseN(data + nameStart, tag, tagLength)) continue;
        if (!isTagBoundary(data[nameStart + tagLength])) continue;
        return i;
    }
    return end;
}

size_t findTagOpenEnd(const char* data, size_t open, size_t end) {
    if (!data || open >= end) return end;
    bool quoted = false;
    char quote = 0;
    for (size_t i = open + 1; i < end; ++i) {
        const char c = data[i];
        if (quoted) {
            if (c == quote) quoted = false;
        } else if (c == '\'' || c == '"') {
            quoted = true;
            quote = c;
        } else if (c == '>') {
            return i;
        }
    }
    return end;
}

int appendChar(char* output,
               size_t capacity,
               size_t& length,
               size_t& paragraphs,
               char value) {
    if (!output || capacity == 0) return -1;
    if (value == '\r') return 0;
    if (value == '\n') {
        if (length == 0) return 0;
        if (paragraphs >= 2) return 0;
        if (length + 1 >= capacity) return -1;
        output[length++] = '\n';
        output[length] = '\0';
        ++paragraphs;
        return 1;
    }
    if (value == ' ' || value == '\t') {
        if (length == 0 || paragraphs > 0) return 0;
        if (output[length - 1] == ' ') return 0;
        value = ' ';
    }
    if (length + 1 >= capacity) return -1;
    output[length++] = value;
    output[length] = '\0';
    paragraphs = 0;
    return 1;
}

bool decodeNumericEntity(const char* text, size_t length, uint32_t& value) {
    if (!text || length == 0) return false;
    uint32_t base = 10;
    size_t start = 0;
    if (text[0] == 'x' || text[0] == 'X') {
        base = 16;
        start = 1;
        if (length <= 1) return false;
    }
    value = 0;
    for (size_t i = start; i < length; ++i) {
        int digit = -1;
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (c >= '0' && c <= '9') digit = c - '0';
        else if (base == 16 && c >= 'a' && c <= 'f') digit = c - 'a' + 10;
        else if (base == 16 && c >= 'A' && c <= 'F') digit = c - 'A' + 10;
        else return false;
        value = value * base + static_cast<uint32_t>(digit);
        if (value > 0x10FFFFU) return false;
    }
    return true;
}

char entityToAscii(uint32_t value) {
    switch (value) {
        case 160: return ' ';
        case 8216:
        case 8217: return '\'';
        case 8220:
        case 8221: return '"';
        case 8211:
        case 8212: return '-';
        case 8230: return '.';
        case 169: return 'C';
        case 174: return 'R';
        case 8482: return 'T';
        default:
            return value >= 32 && value <= 126 ? static_cast<char>(value) : '?';
    }
}

bool namedEntity(const char* name, size_t length, char& out) {
    struct Entity {
        const char* name;
        char value;
    };
    static const Entity kEntities[] = {
        {"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''},
        {"nbsp", ' '}, {"ndash", '-'}, {"mdash", '-'}, {"hellip", '.'},
        {"rsquo", '\''}, {"lsquo", '\''}, {"rdquo", '"'}, {"ldquo", '"'},
        {"copy", 'C'}, {"reg", 'R'}, {"trade", 'T'},
    };
    for (const Entity& entity : kEntities) {
        if (std::strlen(entity.name) == length &&
            equalsIgnoreCaseN(name, entity.name, length)) {
            out = entity.value;
            return true;
        }
    }
    return false;
}

size_t decodeXmlEntities(const char* input,
                         size_t inputLength,
                         char* output,
                         size_t outputCapacity) {
    if (!output || outputCapacity == 0) return 0;
    size_t in = 0;
    size_t out = 0;
    while (in < inputLength && out + 1 < outputCapacity) {
        if (input[in] != '&') {
            output[out++] = input[in++];
            continue;
        }
        const size_t entityStart = in + 1;
        size_t entityEnd = entityStart;
        while (entityEnd < inputLength && entityEnd - entityStart < 12 &&
               input[entityEnd] != ';') {
            ++entityEnd;
        }
        if (entityEnd >= inputLength || input[entityEnd] != ';') {
            output[out++] = input[in++];
            continue;
        }
        const char* entity = input + entityStart;
        const size_t entityLength = entityEnd - entityStart;
        char decoded = 0;
        bool ok = false;
        if (entityLength > 1 && entity[0] == '#') {
            uint32_t value = 0;
            if (decodeNumericEntity(entity + 1, entityLength - 1, value)) {
                decoded = entityToAscii(value);
                ok = true;
            }
        } else {
            ok = namedEntity(entity, entityLength, decoded);
        }
        if (ok) {
            output[out++] = decoded;
            in = entityEnd + 1;
        } else {
            output[out++] = input[in++];
        }
    }
    output[out] = '\0';
    return out;
}

bool decodedTextNoMarkup(const char* input,
                         size_t inputLength,
                         char* output,
                         size_t outputCapacity) {
    if (!output || outputCapacity == 0) return false;
    output[0] = '\0';
    const size_t firstLength = decodeXmlEntities(
        input, inputLength, sDecodedMarkup, kMaxMarkupScratch);
    const size_t decodedLength = decodeXmlEntities(
        sDecodedMarkup, firstLength, sSecondDecodedMarkup, kMaxMarkupScratch);
    if (decodedLength == 0) return false;
    size_t in = 0;
    size_t out = 0;
    bool pendingSpace = false;
    while (in < decodedLength && out + 1 < outputCapacity) {
        if (startsWithIgnoreCaseN(sSecondDecodedMarkup + in, decodedLength - in,
                                  "<![CDATA[")) {
            in += 9;
            continue;
        }
        if (startsWithIgnoreCaseN(sSecondDecodedMarkup + in, decodedLength - in, "]]>")) {
            in += 3;
            continue;
        }
        const char c = sSecondDecodedMarkup[in++];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            pendingSpace = out > 0;
            continue;
        }
        if (pendingSpace && out + 1 < outputCapacity) output[out++] = ' ';
        pendingSpace = false;
        output[out++] = c;
    }
    output[out] = '\0';
    return out > 0;
}

bool extractTextElement(const char* data,
                        size_t begin,
                        size_t end,
                        const char* tag,
                        char* output,
                        size_t outputCapacity,
                        bool required = false,
                        bool stripMarkup = true) {
    if (!output || outputCapacity == 0) return false;
    output[0] = '\0';
    const size_t open = findTagOpen(data, begin, end, tag);
    if (open >= end) return !required;
    const size_t openEnd = findTagOpenEnd(data, open, end);
    if (openEnd >= end) return !required;
    const size_t close = findTagClose(data, openEnd + 1, end, tag);
    if (close >= end) return !required;
    const bool ok = stripMarkup
                        ? htmlToPlainText(data + openEnd + 1, close - openEnd - 1,
                                          output, outputCapacity)
                        : decodedTextNoMarkup(data + openEnd + 1, close - openEnd - 1,
                                             output, outputCapacity);
    return ok || !required;
}

bool extractAttribute(const char* data,
                      size_t begin,
                      size_t end,
                      const char* tag,
                      const char* attribute,
                      char* output,
                      size_t outputCapacity,
                      bool& found) {
    found = false;
    if (!output || outputCapacity == 0) return false;
    output[0] = '\0';
    const size_t open = findTagOpen(data, begin, end, tag);
    if (open >= end) return true;
    const size_t openEnd = findTagOpenEnd(data, open, end);
    if (openEnd >= end) return true;
    const size_t nameLength = std::strlen(attribute);
    for (size_t i = open + 1; i + nameLength < openEnd; ++i) {
        if (!equalsIgnoreCaseN(data + i, attribute, nameLength)) continue;
        const char before = data[i - 1];
        const char after = data[i + nameLength];
        if (!(before == ' ' || before == '\t' || before == '\r' || before == '\n')) {
            continue;
        }
        if (after != '=' && after != ' ' && after != '\t') continue;
        size_t valueStart = i + nameLength;
        while (valueStart < openEnd &&
               (data[valueStart] == ' ' || data[valueStart] == '\t')) {
            ++valueStart;
        }
        if (valueStart >= openEnd || data[valueStart] != '=') continue;
        ++valueStart;
        while (valueStart < openEnd &&
               (data[valueStart] == ' ' || data[valueStart] == '\t')) {
            ++valueStart;
        }
        if (valueStart >= openEnd) break;
        char quote = 0;
        if (data[valueStart] == '"' || data[valueStart] == '\'') {
            quote = data[valueStart++];
        }
        const size_t valueBegin = valueStart;
        while (valueStart < openEnd && ((quote && data[valueStart] != quote) ||
                                        (!quote && data[valueStart] != ' ' &&
                                         data[valueStart] != '\t'))) {
            ++valueStart;
        }
        if (valueStart <= valueBegin) return true;
        htmlToPlainText(data + valueBegin, valueStart - valueBegin,
                        output, outputCapacity);
        found = output[0] != '\0';
        return true;
    }
    return true;
}

bool findAtomLink(const char* data,
                  size_t begin,
                  size_t end,
                  char* output,
                  size_t outputCapacity) {
    output[0] = '\0';
    size_t cursor = begin;
    while (cursor < end) {
        const size_t open = findTagOpen(data, cursor, end, "link");
        if (open >= end) break;
        const size_t openEnd = findTagOpenEnd(data, open, end);
        if (openEnd >= end) break;
        char rel[24] = {0};
        char href[kRssMaxArticleLink + 1] = {0};
        bool relFound = false;
        bool hrefFound = false;
        extractAttribute(data, open, openEnd + 1, "link", "rel", rel,
                         sizeof(rel), relFound);
        extractAttribute(data, open, openEnd + 1, "link", "href", href,
                         sizeof(href), hrefFound);
        if (hrefFound && (!relFound || std::strcmp(rel, "alternate") == 0 ||
                          rel[0] == '\0')) {
            copyBounded(output, outputCapacity, href);
            return true;
        }
        cursor = openEnd + 1;
    }
    return false;
}

}  // namespace

const char* feedParseErrorText(FeedParseError error) {
    switch (error) {
        case FeedParseError::None: return "OK";
        case FeedParseError::Empty: return "EMPTY FEED RESPONSE";
        case FeedParseError::TooLarge: return "FEED RESPONSE TOO LARGE";
        case FeedParseError::Unsupported: return "NOT RSS 2.0 OR ATOM 1.0";
        case FeedParseError::Malformed: return "MALFORMED FEED XML";
    }
    return "FEED PARSE ERROR";
}

bool decodeFeedText(const char* input, size_t inputLength,
                    char* output, size_t outputCapacity) {
    return decodedTextNoMarkup(input, inputLength, output, outputCapacity);
}

bool htmlToPlainText(const char* input,
                     size_t inputLength,
                     char* output,
                     size_t outputCapacity) {
    if (!output || outputCapacity == 0) return false;
    output[0] = '\0';
    if (!input || inputLength == 0) return false;

    const size_t firstLength = decodeXmlEntities(
        input, inputLength, sDecodedMarkup, kMaxMarkupScratch);
    const size_t scratchLength = decodeXmlEntities(
        sDecodedMarkup, firstLength, sSecondDecodedMarkup, kMaxMarkupScratch);
    if (scratchLength == 0) return false;

    size_t in = 0;
    size_t out = 0;
    size_t paragraphs = 0;
    bool spacePending = false;
    bool truncated = false;
    bool skipContent = false;

    while (in < scratchLength) {
        if (startsWithIgnoreCaseN(sSecondDecodedMarkup + in, scratchLength - in,
                                  "<![CDATA[")) {
            in += 9;
            continue;
        }
        if (startsWithIgnoreCaseN(sSecondDecodedMarkup + in, scratchLength - in, "]]>")) {
            in += 3;
            continue;
        }
        if (sSecondDecodedMarkup[in] == '<') {
            const size_t tagStart = in;
            const size_t tagEnd = findTagOpenEnd(sSecondDecodedMarkup, tagStart, scratchLength);
            if (tagEnd >= scratchLength) break;
            const size_t innerStart = tagStart + 1;
            const size_t innerLength = tagEnd - innerStart;
            const bool closing = innerLength > 0 && sSecondDecodedMarkup[innerStart] == '/';
            size_t nameStart = innerStart + (closing ? 1 : 0);
            while (nameStart < tagEnd &&
                   (sSecondDecodedMarkup[nameStart] == ' ' || sSecondDecodedMarkup[nameStart] == '\t')) {
                ++nameStart;
            }
            size_t nameEnd = nameStart;
            while (nameEnd < tagEnd && sSecondDecodedMarkup[nameEnd] != ' ' &&
                   sSecondDecodedMarkup[nameEnd] != '\t' && sSecondDecodedMarkup[nameEnd] != '/' &&
                   sSecondDecodedMarkup[nameEnd] != '>') {
                ++nameEnd;
            }
            const size_t nameLength = nameEnd - nameStart;
            const char* name = sSecondDecodedMarkup + nameStart;

            if (!closing &&
                (startsWithIgnoreCaseN(name, nameLength, "script") ||
                 startsWithIgnoreCaseN(name, nameLength, "style"))) {
                skipContent = true;
            } else if (closing &&
                       (startsWithIgnoreCaseN(name, nameLength, "script") ||
                        startsWithIgnoreCaseN(name, nameLength, "style"))) {
                skipContent = false;
            } else if (!skipContent &&
                       (startsWithIgnoreCaseN(name, nameLength, "br") ||
                        startsWithIgnoreCaseN(name, nameLength, "p") ||
                        startsWithIgnoreCaseN(name, nameLength, "div") ||
                        startsWithIgnoreCaseN(name, nameLength, "li") ||
                        startsWithIgnoreCaseN(name, nameLength, "tr") ||
                        startsWithIgnoreCaseN(name, nameLength, "h1") ||
                        startsWithIgnoreCaseN(name, nameLength, "h2") ||
                        startsWithIgnoreCaseN(name, nameLength, "h3") ||
                        startsWithIgnoreCaseN(name, nameLength, "h4") ||
                        startsWithIgnoreCaseN(name, nameLength, "h5") ||
                        startsWithIgnoreCaseN(name, nameLength, "h6"))) {
                if (out > 0 && (appendChar(output, outputCapacity, out, paragraphs, '\n') < 0)) {
                    truncated = true;
                    break;
                }
            }
            in = tagEnd + 1;
            continue;
        }

        if (skipContent) {
            ++in;
            continue;
        }
        char value = sSecondDecodedMarkup[in++];
        if (value == ' ' || value == '\t' || value == '\r' || value == '\n') {
            spacePending = out > 0;
            continue;
        }
        if (spacePending) {
            if (appendChar(output, outputCapacity, out, paragraphs, ' ') < 0) {
                truncated = true;
                break;
            }
            spacePending = false;
        }
        if (appendChar(output, outputCapacity, out, paragraphs, value) < 0) {
            truncated = true;
            break;
        }
    }

    while (out > 0 && (output[out - 1] == ' ' || output[out - 1] == '\n')) {
        --out;
    }
    if (truncated && out >= 3 && outputCapacity >= 4) {
        output[out - 3] = '.';
        output[out - 2] = '.';
        output[out - 1] = '.';
    }
    output[out] = '\0';
    return out > 0;
}

uint64_t stableArticleId(uint32_t feedId,
                         const char* guid,
                         const char* link,
                         const char* title,
                         const char* published) {
    uint64_t hash = 1469598103934665603ULL;
    const char* identity = guid && guid[0] ? guid : (link && link[0] ? link : nullptr);
    const unsigned char prefix[4] = {
        static_cast<unsigned char>(feedId & 0xFF),
        static_cast<unsigned char>((feedId >> 8) & 0xFF),
        static_cast<unsigned char>((feedId >> 16) & 0xFF),
        static_cast<unsigned char>((feedId >> 24) & 0xFF),
    };
    for (unsigned char c : prefix) {
        hash ^= c;
        hash *= 1099511628211ULL;
    }
    if (identity) {
        while (*identity) {
            hash ^= static_cast<unsigned char>(*identity++);
            hash *= 1099511628211ULL;
        }
    } else {
        const char* fields[2] = {title ? title : "", published ? published : ""};
        for (const char* field : fields) {
            while (*field) {
                hash ^= static_cast<unsigned char>(*field++);
                hash *= 1099511628211ULL;
            }
            hash ^= 0x1F;
            hash *= 1099511628211ULL;
        }
    }
    return hash ? hash : 1;
}

bool parseRssAtomFeed(const char* body,
                      size_t size,
                      uint32_t feedId,
                      ParsedFeed& out,
                      FeedParseError& error) {
    error = FeedParseError::None;
    std::memset(&out, 0, sizeof(out));
    if (!body || size == 0) {
        error = FeedParseError::Empty;
        return false;
    }
    if (size > kRssMaxResponseBytes) {
        error = FeedParseError::TooLarge;
        return false;
    }

    const size_t rssOpen = findTagOpen(body, 0, size, "rss");
    const size_t atomOpen = findTagOpen(body, 0, size, "feed");
    if (rssOpen >= size && atomOpen >= size) {
        error = FeedParseError::Unsupported;
        return false;
    }

    if (rssOpen < size) {
        out.format = FeedFormat::Rss20;
        const size_t channelOpen = findTagOpen(body, rssOpen, size, "channel");
        if (channelOpen >= size) {
            error = FeedParseError::Malformed;
            return false;
        }
        const size_t channelEnd = findTagClose(body, channelOpen, size, "channel");
        if (channelEnd >= size) {
            error = FeedParseError::Malformed;
            return false;
        }
        const size_t firstItem = findTagOpen(body, channelOpen, channelEnd, "item");
        const size_t headerEnd = firstItem < channelEnd ? firstItem : channelEnd;
        extractTextElement(body, channelOpen, headerEnd, "title",
                           out.title, sizeof(out.title), false, false);
        extractTextElement(body, channelOpen, headerEnd, "description",
                           out.description, sizeof(out.description));

        size_t cursor = channelOpen;
        while (out.articleCount < kRssArticlesPerFeed) {
            const size_t itemOpen = findTagOpen(body, cursor, channelEnd, "item");
            if (itemOpen >= channelEnd) break;
            const size_t itemEnd = findTagClose(body, itemOpen, channelEnd, "item");
            if (itemEnd >= channelEnd) break;

            ParsedArticle article;
            extractTextElement(body, itemOpen, itemEnd, "title",
                               article.title, sizeof(article.title));
            extractTextElement(body, itemOpen, itemEnd, "link",
                               article.link, sizeof(article.link), false, false);
            extractTextElement(body, itemOpen, itemEnd, "guid",
                               article.guid, sizeof(article.guid), false, false);
            if (!extractTextElement(body, itemOpen, itemEnd, "pubDate",
                                    article.published, sizeof(article.published), true, false)) {
                extractTextElement(body, itemOpen, itemEnd, "dc:date",
                                   article.published, sizeof(article.published), false, false);
            }
            if (!extractTextElement(body, itemOpen, itemEnd, "content:encoded",
                                    article.text, sizeof(article.text), true)) {
                extractTextElement(body, itemOpen, itemEnd, "description",
                                   article.text, sizeof(article.text));
            }
            if (article.title[0] == '\0' && article.guid[0] == '\0' &&
                article.link[0] == '\0') {
                cursor = itemEnd + 7;
                continue;
            }
            if (article.title[0] == '\0') copyBounded(article.title, sizeof(article.title), "UNTITLED");
            article.id = stableArticleId(feedId, article.guid, article.link,
                                         article.title, article.published);
            bool duplicate = false;
            for (size_t i = 0; i < out.articleCount; ++i) {
                if (out.articles[i].id == article.id) {
                    duplicate = true;
                    break;
                }
            }
            if (!duplicate) out.articles[out.articleCount++] = article;
            cursor = itemEnd + 7;
        }
    } else {
        out.format = FeedFormat::Atom10;
        const size_t feedEnd = findTagClose(body, atomOpen, size, "feed");
        const size_t searchEnd = feedEnd < size ? feedEnd : size;
        const size_t firstEntry = findTagOpen(body, atomOpen, searchEnd, "entry");
        const size_t headerEnd = firstEntry < searchEnd ? firstEntry : searchEnd;
        extractTextElement(body, atomOpen, headerEnd, "title",
                           out.title, sizeof(out.title), false, false);
        if (!extractTextElement(body, atomOpen, headerEnd, "subtitle",
                                out.description, sizeof(out.description), true, false)) {
            extractTextElement(body, atomOpen, headerEnd, "description",
                               out.description, sizeof(out.description));
        }

        size_t cursor = atomOpen;
        while (out.articleCount < kRssArticlesPerFeed) {
            const size_t entryOpen = findTagOpen(body, cursor, searchEnd, "entry");
            if (entryOpen >= searchEnd) break;
            const size_t entryEnd = findTagClose(body, entryOpen, searchEnd, "entry");
            if (entryEnd >= searchEnd) break;

            ParsedArticle article;
            extractTextElement(body, entryOpen, entryEnd, "title",
                               article.title, sizeof(article.title));
            findAtomLink(body, entryOpen, entryEnd, article.link, sizeof(article.link));
            extractTextElement(body, entryOpen, entryEnd, "id",
                               article.guid, sizeof(article.guid), false, false);
            if (!extractTextElement(body, entryOpen, entryEnd, "published",
                                    article.published, sizeof(article.published), true, false)) {
                extractTextElement(body, entryOpen, entryEnd, "updated",
                                   article.published, sizeof(article.published), false, false);
            }
            if (!extractTextElement(body, entryOpen, entryEnd, "content",
                                    article.text, sizeof(article.text), true)) {
                extractTextElement(body, entryOpen, entryEnd, "summary",
                                   article.text, sizeof(article.text));
            }
            if (article.title[0] == '\0' && article.guid[0] == '\0' &&
                article.link[0] == '\0') {
                cursor = entryEnd + 8;
                continue;
            }
            if (article.title[0] == '\0') copyBounded(article.title, sizeof(article.title), "UNTITLED");
            article.id = stableArticleId(feedId, article.guid, article.link,
                                         article.title, article.published);
            bool duplicate = false;
            for (size_t i = 0; i < out.articleCount; ++i) {
                if (out.articles[i].id == article.id) {
                    duplicate = true;
                    break;
                }
            }
            if (!duplicate) out.articles[out.articleCount++] = article;
            cursor = entryEnd + 8;
        }
    }

    return true;
}

}  // namespace rss_reader
}  // namespace cardputer_os
