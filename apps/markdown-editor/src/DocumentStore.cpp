#include "DocumentStore.h"

#include "PathSafety.h"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace cardputer_os {
namespace markdown_editor {

namespace {

int compareIgnoreCase(const char* a, const char* b) {
    while (*a && *b) {
        const int ca = std::tolower(static_cast<unsigned char>(*a));
        const int cb = std::tolower(static_cast<unsigned char>(*b));
        if (ca != cb) return ca - cb;
        ++a;
        ++b;
    }
    return static_cast<unsigned char>(*a) - static_cast<unsigned char>(*b);
}

bool isInternalTempFile(const char* name) {
    if (!name) return false;
    const size_t len = std::strlen(name);
    if (len > 4 && std::strcmp(name + len - 4, ".tmp") == 0) return true;
    if (len > 4 && std::strcmp(name + len - 4, ".bak") == 0) return true;
    return false;
}

FsError checkFsReady(IFileSystem& fs) {
    if (fs.isUsbOwned()) return FsError::UsbOwned;
    if (!fs.isMounted()) {
        if (!fs.tryMount() || !fs.isMounted()) {
            return FsError::NoSdCard;
        }
    }
    return FsError::Ok;
}

bool ensureParentDirectories(IFileSystem& fs, const char* fullPath) {
    char buf[kMaxPathLen + 1];
    std::strncpy(buf, fullPath, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';

    // Walk slashes and mkdir intermediate directories (e.g. /documents, /documents/sub).
    for (size_t i = 1; buf[i] != '\0'; ++i) {
        if (buf[i] == '/') {
            buf[i] = '\0';
            if (!fs.exists(buf)) {
                if (!fs.mkdir(buf)) return false;
            }
            buf[i] = '/';
        }
    }
    return true;
}

// Single shared staging buffers avoid heap allocation and keep the 8 KiB
// ESP32-S3 Arduino loopTask stack safe during SD directory listing & file I/O.
char sIoBuf[kMaxDocBytes + 1];
BrowserEntry sRawEntries[kMaxBrowserEntries];

}  // namespace

const char* fsErrorMessage(FsError err) {
    switch (err) {
        case FsError::Ok: return "OK";
        case FsError::NoSdCard: return "SD CARD NOT MOUNTED";
        case FsError::UsbOwned: return "SD IN USE BY USB";
        case FsError::InvalidPath: return "INVALID FILENAME OR PATH";
        case FsError::NotFound: return "FILE NOT FOUND";
        case FsError::TooLarge: return "FILE EXCEEDS 32KB LIMIT";
        case FsError::WriteFailed: return "WRITE FAILED / SD FULL";
        case FsError::VerifyFailed: return "SAVE VERIFY FAILED";
        case FsError::RenameFailed: return "FILE REPLACE FAILED";
        case FsError::ReadFailed: return "FILE READ FAILED";
    }
    return "STORAGE ERROR";
}

FsError DocumentStore::ensureDocumentsRoot(IFileSystem& fs) {
    const FsError ready = checkFsReady(fs);
    if (ready != FsError::Ok) return ready;
    if (!fs.exists(kDocumentsRoot)) {
        if (!fs.mkdir(kDocumentsRoot)) {
            return FsError::WriteFailed;
        }
    }
    return FsError::Ok;
}

FsError DocumentStore::listDirectory(IFileSystem& fs,
                                     const char* dirPath,
                                     BrowserEntry* outEntries,
                                     size_t maxEntries,
                                     size_t& outCount) {
    outCount = 0;
    if (!outEntries || maxEntries == 0) return FsError::InvalidPath;

    char normDir[kMaxPathLen + 1];
    if (!normalizeDocumentDir(dirPath, normDir, sizeof(normDir))) {
        return FsError::InvalidPath;
    }

    const FsError rootErr = ensureDocumentsRoot(fs);
    if (rootErr != FsError::Ok) return rootErr;

    if (!fs.exists(normDir)) {
        return FsError::NotFound;
    }

    size_t writeIdx = 0;
    if (std::strcmp(normDir, kDocumentsRoot) != 0 && writeIdx < maxEntries) {
        BrowserEntry& parent = outEntries[writeIdx++];
        parent = BrowserEntry{};
        std::strcpy(parent.name, "..");
        parent.isDir = true;
        parent.isParent = true;
    }

    size_t rawCount = 0;
    const size_t rawCap = std::min(maxEntries - writeIdx, kMaxBrowserEntries);
    if (!fs.listDir(normDir, sRawEntries, rawCap, rawCount)) {
        return FsError::ReadFailed;
    }

    // Filter out hidden/temp artifacts and keep directories + files.
    size_t keptStart = writeIdx;
    for (size_t i = 0; i < rawCount && writeIdx < maxEntries; ++i) {
        const BrowserEntry& e = sRawEntries[i];
        if (e.name[0] == '\0' || e.name[0] == '.') continue;
        if (!e.isDir && isInternalTempFile(e.name)) continue;
        outEntries[writeIdx] = e;
        outEntries[writeIdx].isParent = false;
        outEntries[writeIdx].isMarkdown = !e.isDir && isMarkdownFilename(e.name);
        ++writeIdx;
    }

    // Sort directories first, then Markdown files, then other files, alphabetically.
    if (writeIdx > keptStart + 1) {
        std::sort(outEntries + keptStart, outEntries + writeIdx,
                  [](const BrowserEntry& a, const BrowserEntry& b) {
                      if (a.isDir != b.isDir) return a.isDir;
                      if (a.isMarkdown != b.isMarkdown) return a.isMarkdown;
                      return compareIgnoreCase(a.name, b.name) < 0;
                  });
    }

    outCount = writeIdx;
    return FsError::Ok;
}

bool DocumentStore::fileExists(IFileSystem& fs, const char* path, FsError& outErr) {
    outErr = checkFsReady(fs);
    if (outErr != FsError::Ok) return false;
    if (!path || std::strncmp(path, kDocumentsRoot, std::strlen(kDocumentsRoot)) != 0) {
        outErr = FsError::InvalidPath;
        return false;
    }
    return fs.exists(path);
}

FsError DocumentStore::loadDocument(IFileSystem& fs,
                                    const char* path,
                                    TextDocument& doc) {
    const FsError ready = checkFsReady(fs);
    if (ready != FsError::Ok) return ready;

    if (!path || path[0] == '\0') return FsError::InvalidPath;
    // Validate directory and filename components stay strictly within /documents.
    const char* lastSlash = std::strrchr(path, '/');
    if (!lastSlash || lastSlash == path) return FsError::InvalidPath;
    char dirPart[kMaxPathLen + 1];
    const size_t dirLen = static_cast<size_t>(lastSlash - path);
    if (dirLen >= sizeof(dirPart)) return FsError::InvalidPath;
    std::memcpy(dirPart, path, dirLen);
    dirPart[dirLen] = '\0';
    char normPath[kMaxPathLen + 1];
    if (!joinDocumentPath(dirPart, lastSlash + 1, normPath, sizeof(normPath))) {
        return FsError::InvalidPath;
    }

    if (!fs.exists(normPath)) {
        return FsError::NotFound;
    }

    size_t bytesRead = 0;
    bool tooLarge = false;
    if (!fs.readFile(normPath, sIoBuf, kMaxDocBytes, bytesRead, tooLarge)) {
        return tooLarge ? FsError::TooLarge : FsError::ReadFailed;
    }
    if (tooLarge) {
        return FsError::TooLarge;
    }

    if (doc.loadFromBuffer(sIoBuf, bytesRead) != DocLoadResult::Ok) {
        return FsError::TooLarge;
    }
    return FsError::Ok;
}

FsError DocumentStore::saveDocument(IFileSystem& fs,
                                    const char* path,
                                    const TextDocument& doc) {
    const FsError ready = checkFsReady(fs);
    if (ready != FsError::Ok) return ready;

    if (!path || path[0] == '\0') return FsError::InvalidPath;
    const char* lastSlash = std::strrchr(path, '/');
    if (!lastSlash || lastSlash == path) return FsError::InvalidPath;
    char dirPart[kMaxPathLen + 1];
    const size_t dirLen = static_cast<size_t>(lastSlash - path);
    if (dirLen >= sizeof(dirPart)) return FsError::InvalidPath;
    std::memcpy(dirPart, path, dirLen);
    dirPart[dirLen] = '\0';

    char normPath[kMaxPathLen + 1];
    if (!joinDocumentPath(dirPart, lastSlash + 1, normPath, sizeof(normPath))) {
        return FsError::InvalidPath;
    }

    char tmpPath[kMaxPathLen + 1];
    char bakPath[kMaxPathLen + 1];
    if (!makeTempSavePath(normPath, tmpPath, sizeof(tmpPath)) ||
        !makeBackupSavePath(normPath, bakPath, sizeof(bakPath))) {
        return FsError::InvalidPath;
    }

    if (!ensureParentDirectories(fs, normPath)) {
        return FsError::WriteFailed;
    }

    // Step 1: Write full UTF-8 document bytes into temporary sibling file.
    if (fs.exists(tmpPath)) {
        fs.remove(tmpPath);
    }
    if (!fs.writeFile(tmpPath, doc.data(), doc.length())) {
        fs.remove(tmpPath);
        return FsError::WriteFailed;
    }

    // Step 2: Verify temporary file size and exact byte-for-byte content.
    size_t verifiedLen = 0;
    bool tooLarge = false;
    const bool readOk = fs.readFile(tmpPath, sIoBuf, kMaxDocBytes, verifiedLen, tooLarge);
    if (!readOk || tooLarge || verifiedLen != doc.length() ||
        (verifiedLen > 0 && std::memcmp(sIoBuf, doc.data(), verifiedLen) != 0)) {
        fs.remove(tmpPath);
        return FsError::VerifyFailed;
    }

    // Step 3: Controlled replacement with rollback protection.
    const bool targetExisted = fs.exists(normPath);
    if (targetExisted) {
        if (fs.exists(bakPath)) {
            fs.remove(bakPath);
        }
        if (!fs.rename(normPath, bakPath)) {
            fs.remove(tmpPath);
            return FsError::RenameFailed;
        }
        if (!fs.rename(tmpPath, normPath)) {
            // Attempt rollback so the previous version is preserved on disk.
            fs.rename(bakPath, normPath);
            fs.remove(tmpPath);
            return FsError::RenameFailed;
        }
        fs.remove(bakPath);
    } else {
        if (!fs.rename(tmpPath, normPath)) {
            fs.remove(tmpPath);
            return FsError::RenameFailed;
        }
    }

    return FsError::Ok;
}

}  // namespace markdown_editor
}  // namespace cardputer_os
