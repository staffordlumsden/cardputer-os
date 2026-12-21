#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>

#include "RssConfigStore.h"

using namespace cardputer_os::rss_reader;

namespace {

class FakeRssFileSystem : public IRssFileSystem {
public:
    bool mounted = true;
    bool usbOwned = false;
    bool mountSucceeds = true;
    bool appDirReady = true;
    bool failWrite = false;
    bool corruptNextReadback = false;
    int failRenameCall = 0;
    int renameCall = 0;
    std::map<std::string, std::string> files;

    bool isMounted() override { return mounted && !usbOwned; }
    bool isUsbOwned() override { return usbOwned; }
    bool tryMount() override {
        if (usbOwned || !mountSucceeds) return false;
        mounted = true;
        return true;
    }
    bool ensureAppDataDir() override { return appDirReady && !usbOwned; }
    bool exists(const char* path) override {
        return path && files.count(path) > 0;
    }
    bool remove(const char* path) override {
        if (!path) return false;
        files.erase(path);
        return true;
    }
    bool rename(const char* fromPath, const char* toPath) override {
        if (!fromPath || !toPath) return false;
        ++renameCall;
        if (failRenameCall > 0 && renameCall == failRenameCall) return false;
        auto it = files.find(fromPath);
        if (it == files.end()) return false;
        const std::string value = it->second;
        files.erase(it);
        files[toPath] = value;
        return true;
    }
    bool readFile(const char* path,
                  char* outBuffer,
                  size_t maxBytes,
                  size_t& outSize,
                  bool& outTooLarge) override {
        outSize = 0;
        outTooLarge = false;
        if (!path || !outBuffer) return false;
        auto it = files.find(path);
        if (it == files.end()) return false;
        if (it->second.size() > maxBytes) {
            outTooLarge = true;
            return false;
        }
        std::memcpy(outBuffer, it->second.data(), it->second.size());
        if (corruptNextReadback &&
            std::string(path).find(".tmp") != std::string::npos &&
            it->second.size() > 0) {
            corruptNextReadback = false;
            outBuffer[0] ^= 0x01;
        }
        outSize = it->second.size();
        outBuffer[outSize] = '\0';
        return true;
    }
    bool writeFile(const char* path, const char* data, size_t length) override {
        if (!path || (!data && length > 0) || failWrite) return false;
        files[path] = std::string(data, length);
        return true;
    }
};

RssCatalog makeCatalog() {
    RssCatalog catalog;
    ConfigError error = ConfigError::None;
    assert(catalog.createCategory("TECHNOLOGY", error));
    assert(catalog.createCategory("NEWS", error));

    uint32_t id = 0;
    assert(catalog.addFeed("https://example.com/feed.xml", "CORE UPDATES",
                           0, error, &id));
    assert(id == 1);
    assert(catalog.addFeed("https://news.example.com/rss", "DAILY NEWS",
                           1, error, &id));
    assert(id == 2);
    assert(catalog.addFeed("https://uncat.example.com/atom", "UNFILED",
                           RssCatalog::kUncategorised, error, &id));
    assert(id == 3);
    return catalog;
}

void testRoundTripAndDefensiveReplacement() {
    FakeRssFileSystem fs;
    RssConfigStore store(fs);
    RssCatalog original = makeCatalog();
    assert(store.save(original) == StoreError::Ok);
    assert(fs.files.count(RssConfigStore::kConfigPath) == 1);
    assert(fs.files.count(RssConfigStore::kTempPath) == 0);
    assert(fs.files.count(RssConfigStore::kBackupPath) == 0);

    RssCatalog loaded;
    assert(store.load(loaded) == StoreError::Ok);
    assert(loaded.categoryCount() == 2);
    assert(loaded.feedCount() == 3);
    assert(loaded.nextFeedId() == 4);
    assert(std::strcmp(loaded.category(0).name, "TECHNOLOGY") == 0);
    assert(loaded.feed(0).id == 1);
    assert(std::strcmp(loaded.feed(0).name, "CORE UPDATES") == 0);
    assert(std::strcmp(loaded.feed(0).url, "https://example.com/feed.xml") == 0);
    assert(loaded.feed(0).categoryIndex == 0);
    assert(loaded.feed(2).categoryIndex == RssCatalog::kUncategorised);

    // Saving again exercises the rotate-to-backup replacement path.
    assert(store.save(loaded) == StoreError::Ok);
    assert(fs.files.count(RssConfigStore::kConfigPath) == 1);
    assert(fs.files.count(RssConfigStore::kTempPath) == 0);
    assert(fs.files.count(RssConfigStore::kBackupPath) == 0);
}

void testMissingCardUsbAndMissingConfig() {
    FakeRssFileSystem fs;
    RssConfigStore store(fs);
    RssCatalog output = makeCatalog();

    assert(store.load(output) == StoreError::NotFound);

    fs.usbOwned = true;
    assert(store.load(output) == StoreError::UsbOwned);
    assert(store.save(output) == StoreError::UsbOwned);

    fs.usbOwned = false;
    fs.mounted = false;
    fs.mountSucceeds = false;
    assert(store.load(output) == StoreError::NoSdCard);
    assert(store.save(output) == StoreError::NoSdCard);

    fs.mounted = true;
    fs.mountSucceeds = true;
    fs.appDirReady = false;
    assert(store.load(output) == StoreError::WriteFailed);
    assert(store.save(output) == StoreError::WriteFailed);
}

void writeRaw(FakeRssFileSystem& fs, const char* json) {
    fs.files[RssConfigStore::kConfigPath] = json;
}

void testInvalidConfigurationRejected() {
    FakeRssFileSystem fs;
    RssConfigStore store(fs);
    RssCatalog output;
    ConfigError error = ConfigError::None;
    assert(output.createCategory("KEEP", error));

    writeRaw(fs, "{\"schema_version\":3,\"next_feed_id\":1,\"categories\":[],\"feeds\":[]}");
    assert(store.load(output) == StoreError::InvalidData);
    assert(output.categoryCount() == 1);  // Output remains untouched by invalid load.

    writeRaw(fs,
             "{\"schema_version\":1,\"next_feed_id\":2,\"categories\":[\"NEWS\",\"news\"],"
             "\"feeds\":[]}");
    assert(store.load(output) == StoreError::InvalidData);

    writeRaw(fs,
             "{\"schema_version\":1,\"next_feed_id\":1,"
             "\"categories\":[\"A\",\"B\",\"C\",\"D\",\"E\",\"F\"],\"feeds\":[]}");
    assert(store.load(output) == StoreError::InvalidData);

    writeRaw(fs,
             "{\"schema_version\":1,\"next_feed_id\":1,\"categories\":[],"
             "\"feeds\":[{\"id\":1,\"url\":\"https://example.com/feed\", "
             "\"name\":\"BAD\",\"category\":-1}]}");
    assert(store.load(output) == StoreError::InvalidData);

    writeRaw(fs,
             "{\"schema_version\":1,\"next_feed_id\":2,\"categories\":[\"NEWS\"],"
             "\"feeds\":[{\"id\":1,\"url\":\"ftp://example.com/feed\","
             "\"name\":\"BAD\",\"category\":-1}]}");
    assert(store.load(output) == StoreError::InvalidData);

    writeRaw(fs,
             "{\"schema_version\":1,\"next_feed_id\":2,\"categories\":[\"NEWS\"],"
             "\"feeds\":[{\"id\":1,\"url\":\"https://example.com/feed\","
             "\"name\":\"BAD\",\"category\":3}]}");
    assert(store.load(output) == StoreError::InvalidData);

    writeRaw(fs,
             "{\"schema_version\":1,\"next_feed_id\":2,\"categories\":[],"
             "\"feeds\":[{\"id\":0,\"url\":\"https://example.com/feed\","
             "\"name\":\"BAD\",\"category\":-1}]}");
    assert(store.load(output) == StoreError::InvalidData);

    writeRaw(fs, "not-json");
    assert(store.load(output) == StoreError::InvalidData);

    fs.files[RssConfigStore::kConfigPath] =
        std::string(RssConfigStore::kMaxConfigBytes + 1, 'x');
    assert(store.load(output) == StoreError::TooLarge);
}

void testVersionOneMigrationAndAutoNameFlag() {
    FakeRssFileSystem fs;
    RssConfigStore store(fs);
    writeRaw(fs,
             "{\"schema_version\":1,\"next_feed_id\":2,\"categories\":[\"NEWS\"],"
             "\"feeds\":[{\"id\":1,\"url\":\"https://example.com/feed\", "
             "\"name\":\"LEGACY NAME\",\"category\":0}]}");
    RssCatalog loaded;
    assert(store.load(loaded) == StoreError::Ok);
    assert(loaded.feedCount() == 1);
    assert(!loaded.feed(0).autoName);

    writeRaw(fs,
             "{\"schema_version\":2,\"next_feed_id\":2,\"categories\":[\"NEWS\"],"
             "\"feeds\":[{\"id\":1,\"url\":\"https://example.com/feed\", "
             "\"name\":\"example.com\",\"category\":0,\"auto_name\":true}]}");
    assert(store.load(loaded) == StoreError::Ok);
    assert(loaded.feed(0).autoName);
}

void testInterruptedReplaceRecovery() {
    FakeRssFileSystem fs;
    RssConfigStore store(fs);
    RssCatalog original = makeCatalog();
    assert(store.save(original) == StoreError::Ok);

    fs.files[RssConfigStore::kBackupPath] = fs.files[RssConfigStore::kConfigPath];
    fs.files.erase(RssConfigStore::kConfigPath);
    RssCatalog recovered;
    assert(store.load(recovered) == StoreError::Ok);
    assert(recovered.feedCount() == 3);
    assert(fs.files.count(RssConfigStore::kConfigPath) == 1);
    assert(fs.files.count(RssConfigStore::kBackupPath) == 0);

    assert(store.save(original) == StoreError::Ok);
    fs.files[RssConfigStore::kTempPath] = fs.files[RssConfigStore::kConfigPath];
    fs.files.erase(RssConfigStore::kConfigPath);
    assert(store.load(recovered) == StoreError::Ok);
    assert(recovered.feedCount() == 3);
    assert(fs.files.count(RssConfigStore::kConfigPath) == 1);
    assert(fs.files.count(RssConfigStore::kTempPath) == 0);
}

void testStorageFailuresPreservePreviousConfiguration() {
    FakeRssFileSystem fs;
    RssConfigStore store(fs);
    RssCatalog original = makeCatalog();
    assert(store.save(original) == StoreError::Ok);
    const std::string previous = fs.files[RssConfigStore::kConfigPath];

    RssCatalog changed = original;
    ConfigError error = ConfigError::None;
    assert(changed.updateFeed(1, "https://example.com/changed", "CHANGED",
                              0, error));

    fs.failWrite = true;
    assert(store.save(changed) == StoreError::WriteFailed);
    assert(fs.files[RssConfigStore::kConfigPath] == previous);
    assert(fs.files.count(RssConfigStore::kTempPath) == 0);
    fs.failWrite = false;

    fs.corruptNextReadback = true;
    assert(store.save(changed) == StoreError::VerifyFailed);
    assert(fs.files[RssConfigStore::kConfigPath] == previous);
    assert(fs.files.count(RssConfigStore::kTempPath) == 0);

    fs.renameCall = 0;
    fs.failRenameCall = 2;
    assert(store.save(changed) == StoreError::ReplaceFailed);
    assert(fs.files[RssConfigStore::kConfigPath] == previous);
    assert(fs.files.count(RssConfigStore::kTempPath) == 0);
    assert(fs.files.count(RssConfigStore::kBackupPath) == 0);
}

void testFeedEditSurvivesReloadWithStableId() {
    FakeRssFileSystem fs;
    RssConfigStore store(fs);
    RssCatalog catalog = makeCatalog();
    const uint32_t stableId = catalog.feed(0).id;
    ConfigError error = ConfigError::None;
    assert(catalog.updateFeed(stableId, "https://example.com/edited.xml",
                              "EDITED FEED", 1, error));
    assert(store.save(catalog) == StoreError::Ok);

    RssCatalog loaded;
    assert(store.load(loaded) == StoreError::Ok);
    const Feed* feed = loaded.findFeed(stableId);
    assert(feed != nullptr);
    assert(std::strcmp(feed->name, "EDITED FEED") == 0);
    assert(std::strcmp(feed->url, "https://example.com/edited.xml") == 0);
    assert(feed->categoryIndex == 1);
}

void testMaximumFeedConfigurationFitsBoundedBuffer() {
    FakeRssFileSystem fs;
    RssConfigStore store(fs);
    RssCatalog catalog;
    ConfigError error = ConfigError::None;
    for (int i = 0; i < static_cast<int>(RssCatalog::kMaxFeeds); ++i) {
        char url[kRssMaxUrl + 1] = {0};
        char name[kRssMaxFeedName + 1] = {0};
        std::snprintf(url, sizeof(url),
                      "https://feed%02d.example.com/%0140d.xml",
                      i, i);
        std::memset(name, 'A' + (i % 26), kRssMaxFeedName);
        name[kRssMaxFeedName] = '\0';
        assert(catalog.addFeed(url, name, RssCatalog::kUncategorised,
                               error, nullptr));
    }
    assert(catalog.feedCount() == RssCatalog::kMaxFeeds);
    assert(store.save(catalog) == StoreError::Ok);

    RssCatalog loaded;
    assert(store.load(loaded) == StoreError::Ok);
    assert(loaded.feedCount() == RssCatalog::kMaxFeeds);
    assert(loaded.nextFeedId() == RssCatalog::kMaxFeeds + 1);
}

void testCategoryDeletionRoundTrip() {
    FakeRssFileSystem fs;
    RssConfigStore store(fs);
    RssCatalog catalog = makeCatalog();
    size_t moved = 0;
    ConfigError error = ConfigError::None;
    assert(catalog.deleteCategory(0, moved, error));
    assert(moved == 1);
    assert(store.save(catalog) == StoreError::Ok);

    RssCatalog loaded;
    assert(store.load(loaded) == StoreError::Ok);
    assert(loaded.feedCount() == 3);
    assert(loaded.categoryCount() == 1);
    assert(std::strcmp(loaded.category(0).name, "NEWS") == 0);
    assert(loaded.feed(0).categoryIndex == RssCatalog::kUncategorised);
    assert(loaded.feed(1).categoryIndex == 0);
}

}  // namespace

int main() {
    testRoundTripAndDefensiveReplacement();
    testMissingCardUsbAndMissingConfig();
    testInvalidConfigurationRejected();
    testVersionOneMigrationAndAutoNameFlag();
    testInterruptedReplaceRecovery();
    testStorageFailuresPreservePreviousConfiguration();
    testFeedEditSurvivesReloadWithStableId();
    testMaximumFeedConfigurationFitsBoundedBuffer();
    testCategoryDeletionRoundTrip();
    std::printf("RSS Reader persistence C++ host tests passed!\n");
    return 0;
}
