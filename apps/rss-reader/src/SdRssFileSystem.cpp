#include "SdRssFileSystem.h"

#include <SD.h>
#include <algorithm>
#include <cctype>
#include <cstring>

namespace cardputer_os {
namespace rss_reader {

namespace {

char lowerAscii(char value) {
    const unsigned char byte = static_cast<unsigned char>(value);
    return byte >= 'A' && byte <= 'Z'
               ? static_cast<char>(byte - 'A' + 'a')
               : value;
}

bool extensionMatches(const char* name, const char* extension) {
    if (!extension || extension[0] == '\0') return true;
    if (!name) return false;
    const char* dot = std::strrchr(name, '.');
    if (!dot) return false;
    const size_t nameLength = std::strlen(dot);
    const size_t extensionLength = std::strlen(extension);
    if (nameLength != extensionLength) return false;
    for (size_t i = 0; i < nameLength; ++i) {
        if (lowerAscii(dot[i]) != lowerAscii(extension[i])) return false;
    }
    return true;
}

bool entryNameLess(const RssDirectoryEntry& left, const RssDirectoryEntry& right) {
    if (left.isDirectory != right.isDirectory) return left.isDirectory;
    const char* a = left.name;
    const char* b = right.name;
    while (*a && *b) {
        const char lowerA = lowerAscii(*a);
        const char lowerB = lowerAscii(*b);
        if (lowerA != lowerB) return lowerA < lowerB;
        ++a;
        ++b;
    }
    return *a == '\0' && *b != '\0';
}

}  // namespace

bool SdRssFileSystem::isMounted() {
    return storage_.isMounted();
}

bool SdRssFileSystem::isUsbOwned() {
    return storage_.isUsbOwned();
}

bool SdRssFileSystem::tryMount() {
    if (storage_.isUsbOwned()) return false;
    return storage_.begin();
}

bool SdRssFileSystem::ensureAppDataDir() {
    String directory;
    return storage_.ensureAppDataDir("rss-reader", directory);
}

bool SdRssFileSystem::exists(const char* path) {
    if (!path || !storage_.isMounted()) return false;
    SpiBusLock lock(storage_.spiMutex());
    if (!lock.locked()) return false;
    return SD.exists(path);
}

bool SdRssFileSystem::remove(const char* path) {
    if (!path || !storage_.isMounted()) return false;
    SpiBusLock lock(storage_.spiMutex());
    if (!lock.locked()) return false;
    if (!SD.exists(path)) return true;
    return SD.remove(path);
}

bool SdRssFileSystem::rename(const char* fromPath, const char* toPath) {
    if (!fromPath || !toPath || !storage_.isMounted()) return false;
    SpiBusLock lock(storage_.spiMutex());
    if (!lock.locked()) return false;
    return SD.rename(fromPath, toPath);
}

bool SdRssFileSystem::readFile(const char* path,
                               char* outBuffer,
                               size_t maxBytes,
                               size_t& outSize,
                               bool& outTooLarge) {
    outSize = 0;
    outTooLarge = false;
    if (!path || !outBuffer || !storage_.isMounted()) return false;

    SpiBusLock lock(storage_.spiMutex(), pdMS_TO_TICKS(2000));
    if (!lock.locked()) return false;

    File file = SD.open(path, FILE_READ);
    if (!file || file.isDirectory()) {
        if (file) file.close();
        return false;
    }
    const size_t total = static_cast<size_t>(file.size());
    if (total > maxBytes) {
        file.close();
        outTooLarge = true;
        return false;
    }

    size_t received = 0;
    while (received < total) {
        const size_t chunk = std::min<size_t>(1024, total - received);
        const int count = file.read(
            reinterpret_cast<uint8_t*>(outBuffer + received), chunk);
        if (count <= 0) {
            file.close();
            return false;
        }
        received += static_cast<size_t>(count);
    }
    file.close();
    outBuffer[received] = '\0';
    outSize = received;
    return true;
}

bool SdRssFileSystem::fileSize(const char* path, size_t& size) {
    size = 0;
    if (!path || storage_.isUsbOwned() || !storage_.isMounted()) return false;
    SpiBusLock lock(storage_.spiMutex(), pdMS_TO_TICKS(2000));
    if (!lock.locked()) return false;
    File file = SD.open(path, FILE_READ);
    if (!file || file.isDirectory()) {
        if (file) file.close();
        return false;
    }
    size = static_cast<size_t>(file.size());
    file.close();
    return true;
}

bool SdRssFileSystem::writeFile(const char* path, const char* data, size_t length) {
    if (!path || (!data && length > 0) || !storage_.isMounted()) return false;

    SpiBusLock lock(storage_.spiMutex(), pdMS_TO_TICKS(2500));
    if (!lock.locked()) return false;

    File file = SD.open(path, FILE_WRITE);
    if (!file) return false;

    size_t writtenTotal = 0;
    while (writtenTotal < length) {
        const size_t chunk = std::min<size_t>(1024, length - writtenTotal);
        const size_t written = file.write(
            reinterpret_cast<const uint8_t*>(data + writtenTotal), chunk);
        if (written != chunk) {
            file.close();
            return false;
        }
        writtenTotal += written;
    }
    file.flush();
    file.close();
    return true;
}

bool SdRssFileSystem::listDirectory(const char* path,
                                       const char* extension,
                                       RssDirectoryEntry* entries,
                                       size_t maxEntries,
                                       size_t& outCount,
                                       bool& outTruncated) {
    outCount = 0;
    outTruncated = false;
    if (!path || !entries || maxEntries == 0 || !storage_.isMounted()) {
        return false;
    }

    SpiBusLock lock(storage_.spiMutex(), pdMS_TO_TICKS(2000));
    if (!lock.locked()) return false;

    File directory = SD.open(path, FILE_READ);
    if (!directory || !directory.isDirectory()) {
        if (directory) directory.close();
        return false;
    }

    File entry = directory.openNextFile();
    while (entry) {
        const char* rawName = entry.name();
        const char* slash = rawName ? std::strrchr(rawName, '/') : nullptr;
        const char* entryName = slash ? slash + 1 : rawName;
        if (entryName && entryName[0] != '\0' && entryName[0] != '.') {
            const bool isDirectory = entry.isDirectory();
            if (isDirectory || extensionMatches(entryName, extension)) {
                if (outCount >= maxEntries) {
                    outTruncated = true;
                    entry.close();
                    break;
                }
                RssDirectoryEntry& output = entries[outCount];
                output = RssDirectoryEntry{};
                std::strncpy(output.name, entryName, sizeof(output.name) - 1);
                output.name[sizeof(output.name) - 1] = '\0';
                output.isDirectory = isDirectory;
                ++outCount;
            }
        }
        entry.close();
        entry = directory.openNextFile();
    }
    directory.close();

    std::sort(entries, entries + outCount, entryNameLess);
    return true;
}

}  // namespace rss_reader
}  // namespace cardputer_os
