#pragma once

#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace mp3_player {

constexpr size_t kFolderPathLength = 96;
constexpr size_t kFolderCapacity = 128;

struct FolderEntry {
    char path[kFolderPathLength] = {0};
    size_t trackCount = 0;
};

struct FolderCatalog {
    FolderEntry entries[kFolderCapacity];
    size_t count = 0;
    bool truncated = false;
};

inline bool trackBelongsToFolder(const char* trackPath, const char* folderPath) {
    if (!trackPath || !folderPath || trackPath[0] != '/') return false;
    if (std::strcmp(folderPath, "/") == 0) return true;
    const size_t folderLength = std::strlen(folderPath);
    if (std::strlen(trackPath) <= folderLength) return false;
    return std::strncmp(trackPath, folderPath, folderLength) == 0 &&
           trackPath[folderLength] == '/';
}

inline size_t findFolder(const FolderCatalog& catalog, const char* path) {
    for (size_t i = 0; i < catalog.count; ++i) {
        if (std::strcmp(catalog.entries[i].path, path) == 0) return i;
    }
    return catalog.count;
}

inline bool addFolderTrack(FolderCatalog& catalog, const char* path) {
    size_t index = findFolder(catalog, path);
    if (index == catalog.count) {
        if (catalog.count >= kFolderCapacity) {
            catalog.truncated = true;
            return false;
        }
        index = catalog.count++;
        std::strncpy(catalog.entries[index].path, path, kFolderPathLength - 1);
        catalog.entries[index].path[kFolderPathLength - 1] = '\0';
    }
    ++catalog.entries[index].trackCount;
    return true;
}

inline void clearFolderCatalog(FolderCatalog& catalog) {
    catalog.count = 0;
    catalog.truncated = false;
    for (size_t i = 0; i < kFolderCapacity; ++i) {
        catalog.entries[i].path[0] = '\0';
        catalog.entries[i].trackCount = 0;
    }
}

inline int comparePathCaseInsensitive(const char* a, const char* b) {
    if (!a && !b) return 0;
    if (!a) return -1;
    if (!b) return 1;
    while (*a && *b) {
        const int ca = std::tolower(static_cast<unsigned char>(*a));
        const int cb = std::tolower(static_cast<unsigned char>(*b));
        if (ca != cb) return ca - cb;
        ++a;
        ++b;
    }
    return std::tolower(static_cast<unsigned char>(*a)) -
           std::tolower(static_cast<unsigned char>(*b));
}

inline size_t countVisibleTracks(const char* const* trackPaths,
                                 size_t trackCount,
                                 const char* folderPath) {
    size_t count = 0;
    for (size_t i = 0; i < trackCount; ++i) {
        if (trackBelongsToFolder(trackPaths[i], folderPath)) ++count;
    }
    return count;
}

inline bool visibleTrackAtOrder(const char* const* trackPaths,
                                size_t trackCount,
                                const char* folderPath,
                                bool reverseOrder,
                                size_t ordinal,
                                size_t& outTrackIndex) {
    size_t seen = 0;
    for (size_t step = 0; step < trackCount; ++step) {
        const size_t idx = reverseOrder ? (trackCount - 1 - step) : step;
        if (!trackBelongsToFolder(trackPaths[idx], folderPath)) continue;
        if (seen++ == ordinal) {
            outTrackIndex = idx;
            return true;
        }
    }
    return false;
}

inline size_t visibleOrdinalForOrder(const char* const* trackPaths,
                                     size_t trackCount,
                                     const char* folderPath,
                                     bool reverseOrder,
                                     size_t trackIndex) {
    if (trackIndex >= trackCount) return SIZE_MAX;
    size_t ordinal = 0;
    for (size_t step = 0; step < trackCount; ++step) {
        const size_t idx = reverseOrder ? (trackCount - 1 - step) : step;
        if (!trackBelongsToFolder(trackPaths[idx], folderPath)) continue;
        if (idx == trackIndex) return ordinal;
        ++ordinal;
    }
    return SIZE_MAX;
}

inline bool stepVisibleTrackOrder(const char* const* trackPaths,
                                  size_t trackCount,
                                  const char* folderPath,
                                  bool reverseOrder,
                                  size_t baseIndex,
                                  size_t fallbackIndex,
                                  int delta,
                                  size_t& outTrackIndex) {
    const size_t count = countVisibleTracks(trackPaths, trackCount, folderPath);
    if (count == 0) return false;
    size_t ordinal = visibleOrdinalForOrder(
        trackPaths, trackCount, folderPath, reverseOrder, baseIndex);
    if (ordinal == SIZE_MAX) {
        ordinal = visibleOrdinalForOrder(
            trackPaths, trackCount, folderPath, reverseOrder, fallbackIndex);
    }
    if (ordinal == SIZE_MAX) ordinal = 0;
    const int countInt = static_cast<int>(count);
    int next = (static_cast<int>(ordinal) + delta) % countInt;
    if (next < 0) next += countInt;
    return visibleTrackAtOrder(trackPaths, trackCount, folderPath, reverseOrder,
                               static_cast<size_t>(next), outTrackIndex);
}

inline void buildFolderCatalog(FolderCatalog& catalog,
                               const char* const* trackPaths,
                               size_t trackCount) {
    clearFolderCatalog(catalog);
    catalog.count = 1;
    std::strcpy(catalog.entries[0].path, "/");
    for (size_t i = 0; i < trackCount; ++i) {
        const char* trackPath = trackPaths[i];
        if (!trackPath || trackPath[0] != '/') continue;
        ++catalog.entries[0].trackCount;

        const size_t length = std::strlen(trackPath);
        if (length >= kFolderPathLength) {
            catalog.truncated = true;
            continue;
        }
        char folder[kFolderPathLength] = {0};
        for (size_t pos = 1; pos < length; ++pos) {
            if (trackPath[pos] != '/') continue;
            std::memcpy(folder, trackPath, pos);
            folder[pos] = '\0';
            addFolderTrack(catalog, folder);
        }
    }
    for (size_t i = 1; i < catalog.count; ++i) {
        size_t first = i;
        for (size_t j = i + 1; j < catalog.count; ++j) {
            if (std::strcmp(catalog.entries[j].path,
                            catalog.entries[first].path) < 0) {
                first = j;
            }
        }
        if (first != i) {
            FolderEntry entry = catalog.entries[i];
            catalog.entries[i] = catalog.entries[first];
            catalog.entries[first] = entry;
        }
    }
}

}  // namespace mp3_player
