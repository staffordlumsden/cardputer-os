#include "SdFileSystem.h"

#include "PathSafety.h"

#include <SD.h>
#include <algorithm>
#include <cstring>

namespace cardputer_os {
namespace markdown_editor {

SdFileSystem::SdFileSystem(StorageManager& storage) : storage_(storage) {}

bool SdFileSystem::isMounted() {
    return storage_.isMounted();
}

bool SdFileSystem::isUsbOwned() {
    return storage_.isUsbOwned();
}

bool SdFileSystem::tryMount() {
    if (storage_.isUsbOwned()) return false;
    return storage_.begin();
}

bool SdFileSystem::exists(const char* path) {
    if (!path || !storage_.isMounted()) return false;
    SpiBusLock lock(storage_.spiMutex());
    if (!lock.locked()) return false;
    return SD.exists(path);
}

bool SdFileSystem::mkdir(const char* path) {
    if (!path || !storage_.isMounted()) return false;
    SpiBusLock lock(storage_.spiMutex());
    if (!lock.locked()) return false;
    if (SD.exists(path)) return true;
    return SD.mkdir(path);
}

bool SdFileSystem::remove(const char* path) {
    if (!path || !storage_.isMounted()) return false;
    SpiBusLock lock(storage_.spiMutex());
    if (!lock.locked()) return false;
    if (!SD.exists(path)) return true;
    return SD.remove(path);
}

bool SdFileSystem::rename(const char* fromPath, const char* toPath) {
    if (!fromPath || !toPath || !storage_.isMounted()) return false;
    SpiBusLock lock(storage_.spiMutex());
    if (!lock.locked()) return false;
    return SD.rename(fromPath, toPath);
}

bool SdFileSystem::listDir(const char* dirPath,
                           BrowserEntry* outEntries,
                           size_t maxEntries,
                           size_t& outCount) {
    outCount = 0;
    if (!dirPath || !outEntries || maxEntries == 0 || !storage_.isMounted()) {
        return false;
    }

    SpiBusLock lock(storage_.spiMutex(), pdMS_TO_TICKS(1500));
    if (!lock.locked()) return false;

    File dir = SD.open(dirPath);
    if (!dir || !dir.isDirectory()) {
        if (dir) dir.close();
        return false;
    }

    File entry = dir.openNextFile();
    while (entry && outCount < maxEntries) {
        // Copy basename before closing the File handle (ESP32 SD lifetime rule).
        char base[kMaxFilenameLen + 1] = {0};
        extractBasename(entry.name(), base, sizeof(base));
        const bool isDir = entry.isDirectory();
        const uint32_t sz = isDir ? 0 : static_cast<uint32_t>(entry.size());
        entry.close();

        if (base[0] != '\0') {
            BrowserEntry& dst = outEntries[outCount++];
            dst = BrowserEntry{};
            std::strncpy(dst.name, base, sizeof(dst.name) - 1);
            dst.name[sizeof(dst.name) - 1] = '\0';
            dst.isDir = isDir;
            dst.sizeBytes = sz;
        }
        entry = dir.openNextFile();
    }

    dir.close();
    return true;
}

bool SdFileSystem::readFile(const char* path,
                            char* outBuf,
                            size_t maxBytes,
                            size_t& outSize,
                            bool& outTooLarge) {
    outSize = 0;
    outTooLarge = false;
    if (!path || !outBuf || !storage_.isMounted()) return false;

    SpiBusLock lock(storage_.spiMutex(), pdMS_TO_TICKS(1500));
    if (!lock.locked()) return false;

    File f = SD.open(path, FILE_READ);
    if (!f || f.isDirectory()) {
        if (f) f.close();
        return false;
    }

    const size_t total = static_cast<size_t>(f.size());
    if (total > maxBytes) {
        f.close();
        outTooLarge = true;
        return false;
    }

    size_t received = 0;
    while (received < total) {
        const size_t chunk = std::min<size_t>(1024, total - received);
        const int n = f.read(reinterpret_cast<uint8_t*>(outBuf + received), chunk);
        if (n <= 0) {
            f.close();
            return false;
        }
        received += static_cast<size_t>(n);
    }

    f.close();
    outBuf[received] = '\0';
    outSize = received;
    return true;
}

bool SdFileSystem::writeFile(const char* path, const char* data, size_t len) {
    if (!path || (!data && len > 0) || !storage_.isMounted()) return false;

    SpiBusLock lock(storage_.spiMutex(), pdMS_TO_TICKS(2000));
    if (!lock.locked()) return false;

    File f = SD.open(path, FILE_WRITE);
    if (!f) return false;

    size_t writtenTotal = 0;
    while (writtenTotal < len) {
        const size_t chunk = std::min<size_t>(1024, len - writtenTotal);
        const size_t written = f.write(
            reinterpret_cast<const uint8_t*>(data + writtenTotal), chunk);
        if (written != chunk) {
            f.close();
            return false;
        }
        writtenTotal += written;
    }

    f.flush();
    f.close();
    return true;
}

}  // namespace markdown_editor
}  // namespace cardputer_os
