#pragma once

#include "RssConfigStore.h"
#include "StorageManager.h"

namespace cardputer_os {
namespace rss_reader {

class SdRssFileSystem : public IRssFileSystem {
public:
    explicit SdRssFileSystem(StorageManager& storage) : storage_(storage) {}

    bool isMounted() override;
    bool isUsbOwned() override;
    bool tryMount() override;
    bool ensureAppDataDir() override;
    bool exists(const char* path) override;
    bool remove(const char* path) override;
    bool rename(const char* fromPath, const char* toPath) override;
    bool readFile(const char* path,
                  char* outBuffer,
                  size_t maxBytes,
                  size_t& outSize,
                  bool& outTooLarge) override;
    bool writeFile(const char* path, const char* data, size_t length) override;
    bool fileSize(const char* path, size_t& size) override;
    bool listDirectory(const char* path,
                       const char* extension,
                       RssDirectoryEntry* entries,
                       size_t maxEntries,
                       size_t& outCount,
                       bool& outTruncated) override;

private:
    StorageManager& storage_;
};

}  // namespace rss_reader
}  // namespace cardputer_os
