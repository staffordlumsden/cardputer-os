#pragma once

#include "EditorTypes.h"
#include "TextDocument.h"

#include <cstddef>
#include <cstdint>

namespace cardputer_os {
namespace markdown_editor {

enum class FsError : uint8_t {
    Ok = 0,
    NoSdCard,
    UsbOwned,
    InvalidPath,
    NotFound,
    TooLarge,
    WriteFailed,
    VerifyFailed,
    RenameFailed,
    ReadFailed,
};

const char* fsErrorMessage(FsError err);

struct BrowserEntry {
    char name[kMaxFilenameLen + 1] = {0};
    bool isDir = false;
    bool isParent = false;
    bool isMarkdown = false;
    uint32_t sizeBytes = 0;
};

// Abstract filesystem boundary so all SD operations (including missing SD,
// full disk, short writes, verify failures, and interrupted saves) can be
// deterministically verified on host and backed by StorageManager + SpiBusLock
// on ESP32-S3.
class IFileSystem {
public:
    virtual ~IFileSystem() = default;

    virtual bool isMounted() = 0;
    virtual bool isUsbOwned() = 0;
    virtual bool tryMount() = 0;

    virtual bool exists(const char* path) = 0;
    virtual bool mkdir(const char* path) = 0;
    virtual bool remove(const char* path) = 0;
    virtual bool rename(const char* fromPath, const char* toPath) = 0;

    virtual bool listDir(const char* dirPath,
                         BrowserEntry* outEntries,
                         size_t maxEntries,
                         size_t& outCount) = 0;

    virtual bool readFile(const char* path,
                          char* outBuf,
                          size_t maxBytes,
                          size_t& outSize,
                          bool& outTooLarge) = 0;

    // Writes exact byte count to path (truncating/creating). Must return false
    // on open error, short write, or flush failure.
    virtual bool writeFile(const char* path, const char* data, size_t len) = 0;
};

class DocumentStore {
public:
    static FsError ensureDocumentsRoot(IFileSystem& fs);

    static FsError listDirectory(IFileSystem& fs,
                                 const char* dirPath,
                                 BrowserEntry* outEntries,
                                 size_t maxEntries,
                                 size_t& outCount);

    static FsError loadDocument(IFileSystem& fs,
                                const char* path,
                                TextDocument& doc);

    // Failure-aware save: writes to <path>.tmp, verifies byte-for-byte readback,
    // rotates existing file to <path>.bak, moves <path>.tmp into place, rolls
    // back if replacement fails, and cleans up <path>.bak on success.
    // Note: FAT32 on microSD does not provide kernel-level atomic rename across
    // power loss, so this procedure is failure-aware rather than claiming strict
    // hardware atomicity.
    static FsError saveDocument(IFileSystem& fs,
                                const char* path,
                                const TextDocument& doc);

    static bool fileExists(IFileSystem& fs, const char* path, FsError& outErr);
};

}  // namespace markdown_editor
}  // namespace cardputer_os
