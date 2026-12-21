#include "OpmlParser.h"

#include <cctype>
#include <cstring>

namespace cardputer_os {
namespace rss_reader {

namespace {

enum class AttributeResult : uint8_t {
    NotFound = 0,
    Found,
    Truncated,
};

char lowerAscii(char value) {
    const unsigned char byte = static_cast<unsigned char>(value);
    return byte >= 'A' && byte <= 'Z'
               ? static_cast<char>(byte - 'A' + 'a')
               : value;
}

bool equalsIgnoreCaseN(const char* a, const char* b, size_t length) {
    if (!a || !b) return false;
    for (size_t i = 0; i < length; ++i) {
        if (lowerAscii(a[i]) != lowerAscii(b[i])) return false;
    }
    return true;
}

bool equalsIgnoreCase(const char* a, const char* b) {
    if (!a || !b) return a == b;
    const size_t aLength = std::strlen(a);
    const size_t bLength = std::strlen(b);
    return aLength == bLength && equalsIgnoreCaseN(a, b, aLength);
}

bool startsWithIgnoreCaseN(const char* text, size_t length, const char* prefix) {
    if (!text || !prefix) return false;
    const size_t prefixLength = std::strlen(prefix);
    return length >= prefixLength &&
           equalsIgnoreCaseN(text, prefix, prefixLength);
}

void copyBounded(char* output, size_t capacity, const char* input) {
    if (!output || capacity == 0) return;
    if (!input) {
        output[0] = '\0';
        return;
    }
    std::strncpy(output, input, capacity - 1);
    output[capacity - 1] = '\0';
}

bool isWhitespace(char value) {
    return value == ' ' || value == '\t' || value == '\r' || value == '\n';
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

bool decodeNumericEntity(const char* text, size_t length, uint32_t& value) {
    if (!text || length == 0) return false;
    uint32_t base = 10;
    size_t position = 0;
    if (text[0] == 'x' || text[0] == 'X') {
        base = 16;
        position = 1;
        if (length <= 1) return false;
    }
    value = 0;
    for (size_t i = position; i < length; ++i) {
        const unsigned char byte = static_cast<unsigned char>(text[i]);
        int digit = -1;
        if (byte >= '0' && byte <= '9') digit = byte - '0';
        else if (base == 16 && byte >= 'a' && byte <= 'f') digit = byte - 'a' + 10;
        else if (base == 16 && byte >= 'A' && byte <= 'F') digit = byte - 'A' + 10;
        else return false;
        value = value * base + static_cast<uint32_t>(digit);
        if (value > 0x10FFFFU) return false;
    }
    return true;
}

bool namedEntity(const char* name, size_t length, char& output) {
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
            output = entity.value;
            return true;
        }
    }
    return false;
}

bool decodeXmlText(const char* input,
                   size_t length,
                   char* output,
                   size_t capacity,
                   bool& truncated) {
    truncated = false;
    if (!output || capacity == 0) {
        truncated = true;
        return false;
    }
    output[0] = '\0';
    if (!input || length == 0) return true;

    size_t in = 0;
    size_t out = 0;
    bool pendingSpace = false;
    while (in < length) {
        char value = input[in++];
        if (value == '&') {
            const size_t entityStart = in;
            size_t entityEnd = entityStart;
            while (entityEnd < length && entityEnd - entityStart < 12 &&
                   input[entityEnd] != ';') {
                ++entityEnd;
            }
            if (entityEnd < length && input[entityEnd] == ';') {
                const char* entity = input + entityStart;
                const size_t entityLength = entityEnd - entityStart;
                bool decoded = false;
                char replacement = 0;
                if (entityLength > 1 && entity[0] == '#') {
                    uint32_t numeric = 0;
                    if (decodeNumericEntity(entity + 1, entityLength - 1, numeric)) {
                        replacement = entityToAscii(numeric);
                        decoded = true;
                    }
                } else {
                    decoded = namedEntity(entity, entityLength, replacement);
                }
                if (decoded) {
                    value = replacement;
                    in = entityEnd + 1;
                }
            }
        }

        if (isWhitespace(value)) {
            pendingSpace = out > 0;
            continue;
        }
        if (pendingSpace) {
            if (out + 1 >= capacity) {
                truncated = true;
                break;
            }
            output[out++] = ' ';
            pendingSpace = false;
        }
        if (out + 1 >= capacity) {
            truncated = true;
            break;
        }
        output[out++] = value;
    }
    while (out > 0 && isWhitespace(output[out - 1])) --out;
    output[out] = '\0';
    return !truncated;
}

AttributeResult findAttribute(const char* data,
                              size_t begin,
                              size_t end,
                              const char* target,
                              char* output,
                              size_t outputCapacity) {
    if (!data || !target || !output || outputCapacity == 0) {
        return AttributeResult::NotFound;
    }
    output[0] = '\0';
    const size_t targetLength = std::strlen(target);
    size_t cursor = begin;
    while (cursor < end) {
        while (cursor < end && isWhitespace(data[cursor])) ++cursor;
        if (cursor >= end || data[cursor] == '/' || data[cursor] == '>') break;

        const size_t nameStart = cursor;
        while (cursor < end && !isWhitespace(data[cursor]) &&
               data[cursor] != '=' && data[cursor] != '/' && data[cursor] != '>') {
            ++cursor;
        }
        const size_t nameEnd = cursor;
        while (cursor < end && isWhitespace(data[cursor])) ++cursor;
        if (cursor >= end || data[cursor] != '=') {
            while (cursor < end && !isWhitespace(data[cursor])) ++cursor;
            continue;
        }
        ++cursor;
        while (cursor < end && isWhitespace(data[cursor])) ++cursor;
        if (cursor >= end) break;

        char quote = 0;
        if (data[cursor] == '"' || data[cursor] == '\'') {
            quote = data[cursor++];
        }
        const size_t valueStart = cursor;
        if (quote != 0) {
            while (cursor < end && data[cursor] != quote) ++cursor;
        } else {
            while (cursor < end && !isWhitespace(data[cursor]) &&
                   data[cursor] != '>' && data[cursor] != '/') {
                ++cursor;
            }
        }
        const size_t valueEnd = cursor;
        if (quote != 0 && cursor < end) ++cursor;

        if (nameEnd - nameStart == targetLength &&
            equalsIgnoreCaseN(data + nameStart, target, targetLength)) {
            bool truncated = false;
            decodeXmlText(data + valueStart, valueEnd - valueStart,
                          output, outputCapacity, truncated);
            return truncated ? AttributeResult::Truncated : AttributeResult::Found;
        }
    }
    return AttributeResult::NotFound;
}

void outlineLabel(const char* data,
                  size_t begin,
                  size_t end,
                  char* output,
                  size_t outputCapacity) {
    if (!output || outputCapacity == 0) return;
    output[0] = '\0';
    findAttribute(data, begin, end, "title", output, outputCapacity);
    if (output[0] == '\0') {
        findAttribute(data, begin, end, "text", output, outputCapacity);
    }
}

const char* currentGroup(char groups[kOpmlMaxNesting][kRssMaxCategoryName + 1],
                         size_t depth) {
    for (size_t i = depth; i > 0; --i) {
        if (groups[i - 1][0] != '\0') return groups[i - 1];
    }
    return "";
}

void addGroup(OpmlImportData& out, const char* groupName) {
    if (!groupName || groupName[0] == '\0' || out.groupCount >= kOpmlMaxGroups) return;
    for (size_t i = 0; i < out.groupCount; ++i) {
        if (equalsIgnoreCase(out.groups[i], groupName)) return;
    }
    copyBounded(out.groups[out.groupCount], sizeof(out.groups[out.groupCount]),
                groupName);
    ++out.groupCount;
}

bool existingDuplicate(const RssCatalog& catalog, const char* normalizedUrl) {
    for (size_t i = 0; i < catalog.feedCount(); ++i) {
        if (equalsIgnoreCase(catalog.feed(i).normalizedUrl, normalizedUrl)) return true;
    }
    return false;
}

bool documentDuplicate(const OpmlImportData& out, const char* normalizedUrl) {
    char existingNormalized[kRssMaxUrl + 1] = {0};
    ConfigError error = ConfigError::None;
    for (size_t i = 0; i < out.subscriptionCount; ++i) {
        if (normalizeFeedUrl(out.subscriptions[i].url, existingNormalized,
                             sizeof(existingNormalized), error) &&
            equalsIgnoreCase(existingNormalized, normalizedUrl)) {
            return true;
        }
    }
    return false;
}

size_t findTagEnd(const char* data, size_t begin, size_t end) {
    bool quoted = false;
    char quote = 0;
    for (size_t i = begin; i < end; ++i) {
        const char value = data[i];
        if (quoted) {
            if (value == quote) quoted = false;
        } else if (value == '"' || value == '\'') {
            quoted = true;
            quote = value;
        } else if (value == '>') {
            return i;
        }
    }
    return end;
}

bool isSelfClosing(const char* data, size_t nameEnd, size_t tagEnd) {
    size_t cursor = tagEnd;
    while (cursor > nameEnd && isWhitespace(data[cursor - 1])) --cursor;
    return cursor > nameEnd && data[cursor - 1] == '/';
}

}  // namespace

const char* opmlParseErrorMessage(OpmlParseError error) {
    switch (error) {
        case OpmlParseError::None: return "OK";
        case OpmlParseError::Empty: return "OPML FILE IS EMPTY";
        case OpmlParseError::TooLarge: return "OPML FILE TOO LARGE";
        case OpmlParseError::Malformed: return "MALFORMED OPML XML";
        case OpmlParseError::Unsupported: return "NOT OPML 1.0 OR 2.0";
        case OpmlParseError::NoFeedOutlines: return "NO RSS/ATOM FEEDS FOUND";
    }
    return "OPML PARSE ERROR";
}

bool parseOpml(const char* xml,
               size_t size,
               const RssCatalog& existingCatalog,
               OpmlImportData& out,
               OpmlParseError& error) {
    error = OpmlParseError::None;
    std::memset(&out, 0, sizeof(out));
    if (!xml || size == 0) {
        error = OpmlParseError::Empty;
        return false;
    }
    if (size > kOpmlMaxFileBytes) {
        error = OpmlParseError::TooLarge;
        return false;
    }

    char groupStack[kOpmlMaxNesting][kRssMaxCategoryName + 1] = {};
    char tagStack[kOpmlMaxNesting][24] = {};
    size_t outlineDepth = 0;
    size_t tagDepth = 0;
    size_t cursor = 0;
    bool seenOpml = false;
    bool seenBody = false;
    bool closedOpml = false;

    while (cursor < size) {
        if (xml[cursor] != '<') {
            ++cursor;
            continue;
        }
        if (cursor + 4 <= size && std::memcmp(xml + cursor, "<!--", 4) == 0) {
            const char* close = nullptr;
            for (size_t i = cursor + 4; i + 3 <= size; ++i) {
                if (std::memcmp(xml + i, "-->", 3) == 0) {
                    close = xml + i;
                    cursor = i + 3;
                    break;
                }
            }
            if (!close) {
                error = OpmlParseError::Malformed;
                return false;
            }
            continue;
        }
        if (cursor + 9 <= size &&
            startsWithIgnoreCaseN(xml + cursor, size - cursor, "<![CDATA[")) {
            const char* close = nullptr;
            for (size_t i = cursor + 9; i + 3 <= size; ++i) {
                if (std::memcmp(xml + i, "]]>", 3) == 0) {
                    close = xml + i;
                    cursor = i + 3;
                    break;
                }
            }
            if (!close) {
                error = OpmlParseError::Malformed;
                return false;
            }
            continue;
        }
        if (cursor + 2 <= size && xml[cursor + 1] == '?') {
            size_t end = cursor + 2;
            while (end + 1 < size && !(xml[end] == '?' && xml[end + 1] == '>')) ++end;
            if (end + 1 >= size) {
                error = OpmlParseError::Malformed;
                return false;
            }
            cursor = end + 2;
            continue;
        }

        const size_t tagEnd = findTagEnd(xml, cursor + 1, size);
        if (tagEnd >= size) {
            error = OpmlParseError::Malformed;
            return false;
        }
        size_t nameStart = cursor + 1;
        while (nameStart < tagEnd && isWhitespace(xml[nameStart])) ++nameStart;
        const bool closing = nameStart < tagEnd && xml[nameStart] == '/';
        if (closing) ++nameStart;
        while (nameStart < tagEnd && isWhitespace(xml[nameStart])) ++nameStart;
        size_t nameEnd = nameStart;
        while (nameEnd < tagEnd && !isWhitespace(xml[nameEnd]) &&
               xml[nameEnd] != '/' && xml[nameEnd] != '>') {
            ++nameEnd;
        }
        const size_t nameLength = nameEnd - nameStart;

        if (!closing && startsWithIgnoreCaseN(xml + cursor, size - cursor, "<!")) {
            cursor = tagEnd + 1;
            continue;
        }

        const bool selfClosing =
            !closing && isSelfClosing(xml, nameEnd, tagEnd);
        if (closing) {
            if (tagDepth == 0 || nameLength >= sizeof(tagStack[0]) ||
                !equalsIgnoreCaseN(tagStack[tagDepth - 1], xml + nameStart,
                                   nameLength) ||
                tagStack[tagDepth - 1][nameLength] != '\0') {
                error = OpmlParseError::Malformed;
                return false;
            }
            --tagDepth;
        } else if (!selfClosing) {
            if (tagDepth >= kOpmlMaxNesting ||
                nameLength >= sizeof(tagStack[0])) {
                error = OpmlParseError::Malformed;
                return false;
            }
            std::memcpy(tagStack[tagDepth], xml + nameStart, nameLength);
            tagStack[tagDepth][nameLength] = '\0';
            ++tagDepth;
        }

        if (nameLength == 4 && equalsIgnoreCaseN(xml + nameStart, "opml", 4)) {
            if (closing) {
                if (!seenOpml || closedOpml) {
                    error = OpmlParseError::Malformed;
                    return false;
                }
                closedOpml = true;
            } else {
                if (seenOpml) {
                    error = OpmlParseError::Malformed;
                    return false;
                }
                seenOpml = true;
                char version[8] = {0};
                if (findAttribute(xml, nameEnd, tagEnd, "version", version,
                                  sizeof(version)) == AttributeResult::NotFound ||
                    (std::strcmp(version, "1.0") != 0 &&
                     std::strcmp(version, "2.0") != 0)) {
                    error = OpmlParseError::Unsupported;
                    return false;
                }
            }
        } else if (nameLength == 4 &&
                   equalsIgnoreCaseN(xml + nameStart, "body", 4)) {
            if (closing) {
                if (!seenBody) {
                    error = OpmlParseError::Malformed;
                    return false;
                }
            } else {
                seenBody = true;
            }
        } else if (nameLength == 7 &&
                   equalsIgnoreCaseN(xml + nameStart, "outline", 7)) {
            if (!seenBody) {
                error = OpmlParseError::Malformed;
                return false;
            }
            if (closing) {
                if (outlineDepth == 0) {
                    error = OpmlParseError::Malformed;
                    return false;
                }
                --outlineDepth;
                groupStack[outlineDepth][0] = '\0';
            } else {
                char xmlUrl[kRssMaxUrl + 1] = {0};
                const AttributeResult xmlUrlResult =
                    findAttribute(xml, nameEnd, tagEnd, "xmlUrl", xmlUrl,
                                  sizeof(xmlUrl));
                if (xmlUrlResult != AttributeResult::NotFound) {
                    ++out.feedOutlineCount;
                    char normalized[kRssMaxUrl + 1] = {0};
                    ConfigError configError = ConfigError::None;
                    const bool valid =
                        xmlUrlResult == AttributeResult::Found &&
                        normalizeFeedUrl(xmlUrl, normalized, sizeof(normalized),
                                         configError);
                    if (!valid) {
                        ++out.invalidCount;
                    } else if (existingDuplicate(existingCatalog, normalized) ||
                               documentDuplicate(out, normalized)) {
                        ++out.duplicateCount;
                    } else {
                        const size_t available =
                            existingCatalog.feedCount() < kRssMaxFeeds
                                ? kRssMaxFeeds - existingCatalog.feedCount()
                                : 0;
                        if (out.subscriptionCount >= available) {
                            ++out.capacitySkippedCount;
                        } else {
                            OpmlSubscription& subscription =
                                out.subscriptions[out.subscriptionCount++];
                            outlineLabel(xml, nameEnd, tagEnd,
                                         subscription.title,
                                         sizeof(subscription.title));
                            if (subscription.title[0] == '\0') {
                                subscription.autoTitle = true;
                                defaultFeedName(normalized, subscription.title,
                                                sizeof(subscription.title));
                            }
                            copyBounded(subscription.url, sizeof(subscription.url),
                                        xmlUrl);
                            copyBounded(subscription.groupName,
                                        sizeof(subscription.groupName),
                                        currentGroup(groupStack, outlineDepth));
                            addGroup(out, subscription.groupName);
                        }
                    }
                }

                if (!isSelfClosing(xml, nameEnd, tagEnd)) {
                    if (outlineDepth >= kOpmlMaxNesting) {
                        error = OpmlParseError::Malformed;
                        return false;
                    }
                    outlineLabel(xml, nameEnd, tagEnd,
                                 groupStack[outlineDepth],
                                 sizeof(groupStack[outlineDepth]));
                    ++outlineDepth;
                }
            }
        }

        cursor = tagEnd + 1;
    }

    if (!seenOpml || !seenBody || !closedOpml || outlineDepth != 0 ||
        tagDepth != 0) {
        error = OpmlParseError::Malformed;
        return false;
    }
    if (out.feedOutlineCount == 0) {
        error = OpmlParseError::NoFeedOutlines;
        return false;
    }
    return true;
}

}  // namespace rss_reader
}  // namespace cardputer_os
