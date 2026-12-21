#include "PathSafety.h"

#include "EditorTypes.h"

#include <cctype>
#include <cstdio>
#include <cstring>

namespace cardputer_os {
namespace markdown_editor {

namespace {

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

bool isIllegalFatChar(char c) {
    switch (c) {
        case '/':
        case '\\':
        case ':':
        case '*':
        case '?':
        case '"':
        case '<':
        case '>':
        case '|':
            return true;
        default:
            return false;
    }
}

}  // namespace

bool isValidDocumentName(const char* name) {
    if (!name || name[0] == '\0') return false;
    const size_t len = std::strlen(name);
    if (len == 0 || len > kMaxFilenameLen) return false;
    if (std::strcmp(name, ".") == 0 || std::strcmp(name, "..") == 0) return false;
    // Reject leading/trailing whitespace or trailing dot (FAT32 portability).
    if (name[0] == ' ' || name[len - 1] == ' ' || name[len - 1] == '.') return false;

    for (size_t i = 0; i < len; ++i) {
        const unsigned char uch = static_cast<unsigned char>(name[i]);
        if (uch < 0x20 || uch == 0x7f) return false;
        if (isIllegalFatChar(name[i])) return false;
    }
    return true;
}

bool isMarkdownFilename(const char* name) {
    if (!name || name[0] == '\0') return false;
    return endsWithIgnoreCase(name, ".md") || endsWithIgnoreCase(name, ".markdown");
}

bool ensureMarkdownExtension(const char* input, char* out, size_t outCap) {
    if (!input || !out || outCap == 0) return false;

    // Trim leading/trailing spaces before validation.
    size_t start = 0;
    while (input[start] == ' ') ++start;
    size_t end = std::strlen(input);
    while (end > start && input[end - 1] == ' ') --end;

    const size_t trimmedLen = end - start;
    if (trimmedLen == 0 || trimmedLen > kMaxFilenameLen) return false;

    char base[kMaxFilenameLen + 1];
    std::memcpy(base, input + start, trimmedLen);
    base[trimmedLen] = '\0';

    // Strip any trailing dots only if nothing valid remains -> reject.
    if (!isValidDocumentName(base)) return false;

    if (isMarkdownFilename(base)) {
        if (trimmedLen + 1 > outCap) return false;
        std::memcpy(out, base, trimmedLen + 1);
        return true;
    }

    if (trimmedLen + 3 > kMaxFilenameLen || trimmedLen + 4 > outCap) return false;
    std::snprintf(out, outCap, "%s.md", base);
    return isValidDocumentName(out);
}

bool normalizeDocumentDir(const char* rawDir, char* outDir, size_t outCap) {
    if (!outDir || outCap < 12) return false;
    const size_t rootLen = std::strlen(kDocumentsRoot);
    if (!rawDir || rawDir[0] == '\0') {
        if (rootLen + 1 > outCap) return false;
        std::memcpy(outDir, kDocumentsRoot, rootLen + 1);
        return true;
    }

    // Build normalized segments starting from root.
    char buf[kMaxPathLen + 1];
    size_t pos = 0;
    size_t i = 0;

    // Require rawDir to start with /documents (or equal /documents).
    while (rawDir[i] == '/') ++i;
    if (std::strncmp(rawDir + i, "documents", 9) != 0) return false;
    i += 9;
    if (rawDir[i] != '\0' && rawDir[i] != '/') return false;

    std::memcpy(buf, kDocumentsRoot, rootLen);
    pos = rootLen;

    while (rawDir[i] != '\0') {
        while (rawDir[i] == '/') ++i;
        if (rawDir[i] == '\0') break;
        const size_t segStart = i;
        while (rawDir[i] != '\0' && rawDir[i] != '/') {
            if (rawDir[i] == '\\') return false;
            ++i;
        }
        const size_t segLen = i - segStart;
        if (segLen == 0 || segLen > kMaxFilenameLen) return false;
        char seg[kMaxFilenameLen + 1];
        std::memcpy(seg, rawDir + segStart, segLen);
        seg[segLen] = '\0';
        if (!isValidDocumentName(seg)) return false;
        if (pos + 1 + segLen >= kMaxPathLen || pos + 1 + segLen >= outCap) return false;
        buf[pos++] = '/';
        std::memcpy(buf + pos, seg, segLen);
        pos += segLen;
    }

    buf[pos] = '\0';
    if (pos + 1 > outCap) return false;
    std::memcpy(outDir, buf, pos + 1);
    return true;
}

bool joinDocumentPath(const char* dir, const char* entryName, char* outPath, size_t outCap) {
    if (!outPath || outCap == 0 || !isValidDocumentName(entryName)) return false;
    char normDir[kMaxPathLen + 1];
    if (!normalizeDocumentDir(dir, normDir, sizeof(normDir))) return false;
    const size_t dirLen = std::strlen(normDir);
    const size_t nameLen = std::strlen(entryName);
    if (dirLen + 1 + nameLen >= kMaxPathLen || dirLen + 1 + nameLen >= outCap) return false;
    std::snprintf(outPath, outCap, "%s/%s", normDir, entryName);
    return true;
}

bool parentDocumentDir(const char* dir, char* outParent, size_t outCap) {
    char normDir[kMaxPathLen + 1];
    if (!normalizeDocumentDir(dir, normDir, sizeof(normDir))) return false;
    if (std::strcmp(normDir, kDocumentsRoot) == 0) {
        if (std::strlen(kDocumentsRoot) + 1 > outCap) return false;
        std::strcpy(outParent, kDocumentsRoot);
        return true;
    }
    char* lastSlash = std::strrchr(normDir, '/');
    if (!lastSlash || lastSlash == normDir) {
        if (std::strlen(kDocumentsRoot) + 1 > outCap) return false;
        std::strcpy(outParent, kDocumentsRoot);
        return true;
    }
    *lastSlash = '\0';
    if (std::strlen(normDir) < std::strlen(kDocumentsRoot)) {
        if (std::strlen(kDocumentsRoot) + 1 > outCap) return false;
        std::strcpy(outParent, kDocumentsRoot);
        return true;
    }
    if (std::strlen(normDir) + 1 > outCap) return false;
    std::strcpy(outParent, normDir);
    return true;
}

void extractBasename(const char* path, char* outName, size_t outCap) {
    if (!outName || outCap == 0) return;
    if (!path || path[0] == '\0') {
        outName[0] = '\0';
        return;
    }
    const char* slash = std::strrchr(path, '/');
    const char* base = slash ? (slash + 1) : path;
    std::strncpy(outName, base, outCap - 1);
    outName[outCap - 1] = '\0';
}

bool makeTempSavePath(const char* targetPath, char* outTmp, size_t outCap) {
    if (!targetPath || targetPath[0] == '\0' || !outTmp || outCap == 0) return false;
    const size_t len = std::strlen(targetPath);
    if (len + 5 > outCap || len + 5 > kMaxPathLen) return false;
    std::snprintf(outTmp, outCap, "%s.tmp", targetPath);
    return true;
}

bool makeBackupSavePath(const char* targetPath, char* outBak, size_t outCap) {
    if (!targetPath || targetPath[0] == '\0' || !outBak || outCap == 0) return false;
    const size_t len = std::strlen(targetPath);
    if (len + 5 > outCap || len + 5 > kMaxPathLen) return false;
    std::snprintf(outBak, outCap, "%s.bak", targetPath);
    return true;
}

}  // namespace markdown_editor
}  // namespace cardputer_os
