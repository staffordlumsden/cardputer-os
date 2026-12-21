#include "FileServerPath.h"

#include <cctype>
#include <cstdio>
#include <cstring>

namespace cardputer_os {

namespace {

int hexValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

bool endsWithIgnoreCase(const char* str, const char* suffix) {
    if (!str || !suffix) return false;
    const size_t strLen = std::strlen(str);
    const size_t sufLen = std::strlen(suffix);
    if (sufLen > strLen) return false;
    const char* tail = str + (strLen - sufLen);
    for (size_t i = 0; i < sufLen; ++i) {
        if (std::tolower(static_cast<unsigned char>(tail[i])) !=
            std::tolower(static_cast<unsigned char>(suffix[i]))) {
            return false;
        }
    }
    return true;
}

}  // namespace

bool urlDecodeSafe(const char* raw, char* out, size_t outCap) {
    if (!raw || !out || outCap == 0) return false;
    size_t pos = 0;
    for (size_t i = 0; raw[i] != '\0'; ++i) {
        char ch = raw[i];
        if (ch == '%') {
            const int hi = hexValue(raw[i + 1]);
            const int lo = raw[i + 1] != '\0' ? hexValue(raw[i + 2]) : -1;
            if (hi < 0 || lo < 0) return false;
            ch = static_cast<char>((hi << 4) | lo);
            i += 2;
        } else if (ch == '+') {
            ch = ' ';
        }

        const unsigned char uch = static_cast<unsigned char>(ch);
        if (uch == 0 || uch < 0x20 || uch == 0x7f || ch == '\\') {
            return false;
        }
        if (pos + 1 >= outCap) {
            return false;
        }
        out[pos++] = ch;
    }
    out[pos] = '\0';
    return true;
}

bool normalizeSdPath(const char* rawPath, char* outPath, size_t outCap) {
    if (!outPath || outCap < 2) return false;
    if (!rawPath || rawPath[0] == '\0') {
        outPath[0] = '/';
        outPath[1] = '\0';
        return true;
    }

    const size_t maxAllowed = outCap - 1 < kFileServerMaxPath ? outCap - 1 : kFileServerMaxPath;
    size_t outLen = 0;
    outPath[outLen++] = '/';

    size_t i = 0;
    while (rawPath[i] != '\0') {
        while (rawPath[i] == '/') {
            ++i;
        }
        if (rawPath[i] == '\0') {
            break;
        }

        size_t segStart = i;
        while (rawPath[i] != '\0' && rawPath[i] != '/') {
            const unsigned char uch = static_cast<unsigned char>(rawPath[i]);
            if (uch < 0x20 || uch == 0x7f || rawPath[i] == '\\') {
                return false;
            }
            ++i;
        }
        const size_t segLen = i - segStart;
        if (segLen == 0) continue;
        if (segLen == 1 && rawPath[segStart] == '.') {
            return false;
        }
        if (segLen == 2 && rawPath[segStart] == '.' && rawPath[segStart + 1] == '.') {
            return false;
        }
        if (segLen > kFileServerMaxName) {
            return false;
        }

        const size_t needed = (outLen > 1 ? 1 : 0) + segLen;
        if (outLen + needed > maxAllowed) {
            return false;
        }
        if (outLen > 1) {
            outPath[outLen++] = '/';
        }
        std::memcpy(outPath + outLen, rawPath + segStart, segLen);
        outLen += segLen;
    }

    outPath[outLen] = '\0';
    return true;
}

bool isValidEntryName(const char* name) {
    if (!name || name[0] == '\0') return false;
    const size_t len = std::strlen(name);
    if (len > kFileServerMaxName) return false;
    if (std::strcmp(name, ".") == 0 || std::strcmp(name, "..") == 0) return false;

    for (size_t i = 0; i < len; ++i) {
        const unsigned char uch = static_cast<unsigned char>(name[i]);
        if (uch < 0x20 || uch == 0x7f) return false;
        switch (name[i]) {
            case '/':
            case '\\':
            case '<':
            case '>':
            case ':':
            case '"':
            case '|':
            case '?':
            case '*':
                return false;
            default:
                break;
        }
    }
    return true;
}

bool joinSdPath(const char* dirPath, const char* entryName, char* outPath, size_t outCap) {
    if (!isValidEntryName(entryName)) return false;
    char cleanDir[kFileServerMaxPath + 1];
    if (!normalizeSdPath(dirPath, cleanDir, sizeof(cleanDir))) {
        return false;
    }
    const size_t dirLen = std::strlen(cleanDir);
    const size_t nameLen = std::strlen(entryName);
    const bool isRoot = (dirLen == 1 && cleanDir[0] == '/');
    const size_t totalLen = (isRoot ? 1 : dirLen + 1) + nameLen;
    if (totalLen >= outCap || totalLen > kFileServerMaxPath) {
        return false;
    }
    if (isRoot) {
        std::snprintf(outPath, outCap, "/%s", entryName);
    } else {
        std::snprintf(outPath, outCap, "%s/%s", cleanDir, entryName);
    }
    return true;
}

bool parentSdPath(const char* path, char* outParent, size_t outCap) {
    char clean[kFileServerMaxPath + 1];
    if (!normalizeSdPath(path, clean, sizeof(clean)) || !outParent || outCap < 2) {
        return false;
    }
    if (std::strcmp(clean, "/") == 0) {
        outParent[0] = '/';
        outParent[1] = '\0';
        return true;
    }
    char* lastSlash = std::strrchr(clean, '/');
    if (!lastSlash || lastSlash == clean) {
        outParent[0] = '/';
        outParent[1] = '\0';
        return true;
    }
    *lastSlash = '\0';
    if (std::strlen(clean) >= outCap) {
        return false;
    }
    std::strcpy(outParent, clean);
    return true;
}

void formatByteSize(uint64_t bytes, char* out, size_t outCap) {
    if (!out || outCap == 0) return;
    if (bytes < 1024ULL) {
        std::snprintf(out, outCap, "%llu B", static_cast<unsigned long long>(bytes));
        return;
    }
    const char* units[] = {"KB", "MB", "GB", "TB"};
    double value = static_cast<double>(bytes) / 1024.0;
    size_t unitIndex = 0;
    while (value >= 1024.0 && unitIndex + 1 < 4) {
        value /= 1024.0;
        ++unitIndex;
    }
    std::snprintf(out, outCap, "%.1f %s", value, units[unitIndex]);
}

const char* guessMimeType(const char* path) {
    if (!path) return "application/octet-stream";
    if (endsWithIgnoreCase(path, ".html") || endsWithIgnoreCase(path, ".htm")) {
        return "text/html; charset=utf-8";
    }
    if (endsWithIgnoreCase(path, ".css")) return "text/css; charset=utf-8";
    if (endsWithIgnoreCase(path, ".js")) return "application/javascript; charset=utf-8";
    if (endsWithIgnoreCase(path, ".json")) return "application/json; charset=utf-8";
    if (endsWithIgnoreCase(path, ".txt") || endsWithIgnoreCase(path, ".md") ||
        endsWithIgnoreCase(path, ".csv") || endsWithIgnoreCase(path, ".log")) {
        return "text/plain; charset=utf-8";
    }
    if (endsWithIgnoreCase(path, ".png")) return "image/png";
    if (endsWithIgnoreCase(path, ".jpg") || endsWithIgnoreCase(path, ".jpeg")) {
        return "image/jpeg";
    }
    if (endsWithIgnoreCase(path, ".svg")) return "image/svg+xml";
    return "application/octet-stream";
}

void jsonEscape(const char* src, char* out, size_t outCap) {
    if (!out || outCap == 0) return;
    if (!src) {
        out[0] = '\0';
        return;
    }
    size_t pos = 0;
    for (size_t i = 0; src[i] != '\0'; ++i) {
        const unsigned char ch = static_cast<unsigned char>(src[i]);
        const char* esc = nullptr;
        char unicodeBuf[7] = {0};
        switch (ch) {
            case '"': esc = "\\\""; break;
            case '\\': esc = "\\\\"; break;
            case '\b': esc = "\\b"; break;
            case '\f': esc = "\\f"; break;
            case '\n': esc = "\\n"; break;
            case '\r': esc = "\\r"; break;
            case '\t': esc = "\\t"; break;
            default:
                if (ch < 0x20) {
                    std::snprintf(unicodeBuf, sizeof(unicodeBuf), "\\u%04x", ch);
                    esc = unicodeBuf;
                }
                break;
        }
        if (esc) {
            const size_t escLen = std::strlen(esc);
            if (pos + escLen >= outCap) break;
            std::memcpy(out + pos, esc, escLen);
            pos += escLen;
        } else {
            if (pos + 1 >= outCap) break;
            out[pos++] = static_cast<char>(ch);
        }
    }
    out[pos] = '\0';
}

bool constantTimeEquals(const char* a, const char* b) {
    if (!a || !b) return false;
    const size_t lenA = std::strlen(a);
    const size_t lenB = std::strlen(b);
    unsigned char diff = static_cast<unsigned char>(lenA ^ lenB);
    const size_t minLen = lenA < lenB ? lenA : lenB;
    for (size_t i = 0; i < minLen; ++i) {
        diff |= static_cast<unsigned char>(a[i] ^ b[i]);
    }
    return diff == 0;
}

}  // namespace cardputer_os
