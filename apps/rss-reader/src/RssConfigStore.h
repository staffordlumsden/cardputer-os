#pragma once

#include <cstddef>
#include <cstdint>

#include "RssCatalog.h"

namespace cardputer_os {
namespace rss_reader {

enum class StoreError : uint8_t {
    Ok = 0,
    NoSdCard,
    UsbOwned,
    Memory,
    NotFound,
    InvalidData,
    TooLarge,
    ReadFailed,
    WriteFailed,
    VerifyFailed,
    ReplaceFailed,
};

const char* storeErrorMessage(StoreError error);

constexpr size_t kRssMaxFileName = 255;
constexpr size_t kRssMaxSdPath = 255;

struct RssDirectoryEntry {
    char name[kRssMaxFileName + 1] = {0};
    bool isDirectory = false;
};

// Host-testable filesystem boundary. Every operation must be bounded and must
// not expose FAT-only Arduino types to the configuration model.
class IRssFileSystem {
public:
    virtual ~IRssFileSystem() = default;

    virtual bool isMounted() = 0;
    virtual bool isUsbOwned() = 0;
    virtual bool tryMount() = 0;
    virtual bool ensureAppDataDir() = 0;
    virtual bool exists(const char* path) = 0;
    virtual bool remove(const char* path) = 0;
    virtual bool rename(const char* fromPath, const char* toPath) = 0;
    virtual bool readFile(const char* path,
                          char* outBuffer,
                          size_t maxBytes,
                          size_t& outSize,
                          bool& outTooLarge) = 0;
    virtual bool writeFile(const char* path, const char* data, size_t length) = 0;
    // Optional metadata probe to allocate only the bytes a cache read needs.
    // Implementations without this facility retain the bounded fallback.
    virtual bool fileSize(const char* path, size_t& size) {
        (void)path;
        size = 0;
        return false;
    }
    // Lists visible directories and files matching an optional extension.
    // Implementations may leave this unimplemented for configuration-only fakes.
    virtual bool listDirectory(const char* path,
                               const char* extension,
                               RssDirectoryEntry* entries,
                               size_t maxEntries,
                               size_t& outCount,
                               bool& outTruncated) {
        (void)path;
        (void)extension;
        (void)entries;
        (void)maxEntries;
        outCount = 0;
        outTruncated = false;
        return false;
    }
};

class RssConfigStore {
public:
    static constexpr const char* kConfigPath = "/data/rss-reader/config.json";
    static constexpr const char* kTempPath = "/data/rss-reader/config.json.tmp";
    static constexpr const char* kBackupPath = "/data/rss-reader/config.json.bak";
    static constexpr uint32_t kSchemaVersion = 2;
    static constexpr size_t kMaxConfigBytes = 24576;

    explicit RssConfigStore(IRssFileSystem& filesystem) : filesystem_(filesystem) {}

    // Loads a strictly validated versioned configuration. Output is changed
    // only when the complete configuration is valid.
    StoreError load(RssCatalog& outCatalog);

    // Writes config.json.tmp, verifies exact readback, rotates an existing file
    // to config.json.bak, replaces it, rolls back on failure, and removes the
    // backup only after success. FAT32 rename is failure-aware, not power-loss
    // atomic; see the application README.
    StoreError save(const RssCatalog& catalog);

private:
    StoreError ensureReady();
    StoreError replaceFile(const char* data, size_t length);

    IRssFileSystem& filesystem_;
};

}  // namespace rss_reader
}  // namespace cardputer_os
