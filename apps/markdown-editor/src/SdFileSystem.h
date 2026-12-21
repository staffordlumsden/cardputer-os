#pragma once

#include "DocumentStore.h"
#include "StorageManager.h"

namespace cardputer_os {
namespace markdown_editor {

// Arduino/ESP32-S3 SD implementation of IFileSystem backed by StorageManager
// and SpiBusLock so every microSD operation coordinates safely with the
// shared SPI3/HSPI external ILI9341 display and USB mass-storage ownership.
class SdFileSystem : public IFileSystem {
public:
    explicit SdFileSystem(StorageManager& storage);

    bool isMounted() override;
    bool isUsbOwned() override;
    bool tryMount() override;

    bool exists(const char* path) override;
    bool mkdir(const char* path) override;
    bool remove(const char* path) override;
    bool rename(const char* fromPath, const char* toPath) override;

    bool listDir(const char* dirPath,
                 BrowserEntry* outEntries,
                 size_t maxEntries,
                 size_t& outCount) override;

    bool readFile(const char* path,
                  char* outBuf,
                  size_t maxBytes,
                  size_t& outSize,
                  bool& outTooLarge) override;

    bool writeFile(const char* path, const char* data, size_t len) override;

private:
    StorageManager& storage_;
};

}  // namespace markdown_editor
}  // namespace cardputer_os
