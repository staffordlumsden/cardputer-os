#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>

#include "ArticleCache.h"

using namespace cardputer_os::rss_reader;

namespace {

class FakeCacheFileSystem : public IRssFileSystem {
public:
    bool mounted = true;
    bool usbOwned = false;
    bool mountSucceeds = true;
    bool appDirReady = true;
    bool failWrite = false;
    bool failRead = false;
    bool corruptNextReadback = false;
    std::map<std::string, std::string> files;

    bool isMounted() override { return mounted && !usbOwned; }
    bool isUsbOwned() override { return usbOwned; }
    bool tryMount() override {
        if (usbOwned || !mountSucceeds) return false;
        mounted = true;
        return true;
    }
    bool ensureAppDataDir() override { return appDirReady && !usbOwned; }
    bool exists(const char* path) override { return path && files.count(path) > 0; }
    bool remove(const char* path) override {
        if (!path) return false;
        files.erase(path);
        return true;
    }
    bool rename(const char* fromPath, const char* toPath) override {
        if (!fromPath || !toPath) return false;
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
        if (!path || !outBuffer || failRead) return false;
        auto it = files.find(path);
        if (it == files.end()) return false;
        if (it->second.size() > maxBytes) {
            outTooLarge = true;
            return false;
        }
        assert(maxBytes == it->second.size());  // Cache buffers use measured sizes.
        std::memcpy(outBuffer, it->second.data(), it->second.size());
        if (corruptNextReadback && std::string(path).find(".tmp") != std::string::npos &&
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
    bool fileSize(const char* path, size_t& size) override {
        const auto found = files.find(path);
        if (found == files.end()) return false;
        size = found->second.size();
        return true;
    }
};

ParsedFeed makeParsedFeed() {
    ParsedFeed parsed;
    parsed.format = FeedFormat::Rss20;
    std::strcpy(parsed.title, "CACHED FEED");
    std::strcpy(parsed.description, "Cached description");
    parsed.articleCount = 2;
    parsed.articles[0].id = 101;
    std::strcpy(parsed.articles[0].guid, "guid-101");
    std::strcpy(parsed.articles[0].title, "Article 101");
    std::strcpy(parsed.articles[0].link, "https://example.test/101");
    std::strcpy(parsed.articles[0].published, "2026-11-27");
    std::strcpy(parsed.articles[0].text, "Article 101 text.");
    parsed.articles[1].id = 102;
    std::strcpy(parsed.articles[1].guid, "guid-102");
    std::strcpy(parsed.articles[1].title, "Article 102");
    std::strcpy(parsed.articles[1].link, "https://example.test/102");
    std::strcpy(parsed.articles[1].published, "2026-11-26");
    std::strcpy(parsed.articles[1].text, "Article 102 text.");
    return parsed;
}

void testCacheRoundTripAndArticleLookup() {
    FakeCacheFileSystem fs;
    FeedCacheStore store(fs);
    const ParsedFeed parsed = makeParsedFeed();
    FeedCache merged;
    StoreError writeError = StoreError::Ok;
    assert(store.mergeAndSave(5, parsed, merged, writeError) == StoreError::Ok);
    assert(writeError == StoreError::Ok);
    assert(merged.articleCount == 2);
    assert(merged.articles[0].summary.feedId == 5);
    assert(std::strcmp(merged.articles[0].text, "Article 101 text.") == 0);

    FeedCache loaded;
    assert(store.loadFeed(5, loaded) == StoreError::Ok);
    assert(std::strcmp(loaded.feedTitle, "CACHED FEED") == 0);
    assert(loaded.articleCount == 2);
    assert(loaded.articles[0].summary.feedId == 5);

    CachedArticle article;
    assert(store.loadArticle(5, 102, article) == StoreError::Ok);
    assert(std::strcmp(article.summary.title, "Article 102") == 0);
    assert(std::strcmp(article.text, "Article 102 text.") == 0);
    assert(store.loadArticle(5, 999, article) == StoreError::NotFound);
}

void testMergePreservesReadAndDeduplicates() {
    FakeCacheFileSystem fs;
    FeedCacheStore store(fs);
    const ParsedFeed parsed = makeParsedFeed();
    FeedCache merged;
    StoreError writeError = StoreError::Ok;
    assert(store.mergeAndSave(5, parsed, merged, writeError) == StoreError::Ok);

    assert(store.markRead(5, 101, true) == StoreError::Ok);
    assert(store.markRead(5, 999, true) == StoreError::NotFound);

    FeedCache updated;
    assert(store.mergeAndSave(5, parsed, updated, writeError) == StoreError::Ok);
    assert(updated.articleCount == 2);
    assert(updated.articles[0].summary.read);
    assert(updated.articles[1].summary.read == false);

    assert(store.mergeAndSave(5, parsed, updated, writeError) == StoreError::Ok);
    assert(updated.articleCount == 2);
}

void testIndexRoundTripAndLimits() {
    FakeCacheFileSystem fs;
    FeedCacheStore store(fs);
    ArticleSummary summaries[2];
    summaries[0].id = 101;
    summaries[0].feedId = 5;
    summaries[0].read = true;
    std::strcpy(summaries[0].title, "Article 101");
    std::strcpy(summaries[0].link, "https://example.test/101");
    std::strcpy(summaries[0].published, "2026-11-27");
    summaries[1].id = 102;
    summaries[1].feedId = 5;
    std::strcpy(summaries[1].title, "Article 102");
    std::strcpy(summaries[1].link, "https://example.test/102");
    std::strcpy(summaries[1].published, "2026-11-26");
    assert(store.saveIndex(summaries, 2) == StoreError::Ok);

    ArticleSummary loaded[2] = {};
    size_t count = 0;
    assert(store.loadIndex(loaded, 2, count) == StoreError::Ok);
    assert(count == 2);
    assert(loaded[0].id == 101 && loaded[0].read);
    assert(std::strcmp(loaded[1].title, "Article 102") == 0);

    fs.files["/data/rss-reader/articles.json.bak"] =
        fs.files[FeedCacheStore::kIndexPath];
    fs.files.erase(FeedCacheStore::kIndexPath);
    assert(store.loadIndex(loaded, 2, count) == StoreError::Ok);
    assert(count == 2);
    assert(fs.files.count(FeedCacheStore::kIndexPath) == 1);
}

void testMaximumTwentyArticleCacheFitsBoundedFile() {
    FakeCacheFileSystem fs;
    FeedCacheStore store(fs);
    ParsedFeed parsed;
    parsed.format = FeedFormat::Rss20;
    std::strcpy(parsed.title, "MAX CACHE FEED");
    std::strcpy(parsed.description, "Maximum bounded feed cache");
    parsed.articleCount = kRssArticlesPerFeed;
    for (size_t i = 0; i < parsed.articleCount; ++i) {
        ParsedArticle& article = parsed.articles[i];
        article.id = 10000 + i;
        std::memset(article.title, 'T', kRssMaxArticleTitle);
        article.title[kRssMaxArticleTitle] = '\0';
        std::memset(article.guid, 'G', kRssMaxArticleGuid);
        article.guid[kRssMaxArticleGuid] = '\0';
        std::snprintf(article.link, sizeof(article.link),
                      "https://example.test/article/%02u", static_cast<unsigned>(i));
        std::memset(article.published, 'D', kRssMaxArticleDate);
        article.published[kRssMaxArticleDate] = '\0';
        std::memset(article.text, 'X', kRssMaxArticleText);
        article.text[kRssMaxArticleText] = '\0';
    }
    FeedCache merged;
    StoreError writeError = StoreError::Ok;
    assert(store.mergeAndSave(9, parsed, merged, writeError) == StoreError::Ok);
    assert(writeError == StoreError::Ok);
    assert(merged.articleCount == kRssArticlesPerFeed);
    FeedCache loaded;
    assert(store.loadFeed(9, loaded) == StoreError::Ok);
    assert(loaded.articleCount == kRssArticlesPerFeed);
}

void testFailureDoesNotDeleteExistingCache() {
    FakeCacheFileSystem fs;
    FeedCacheStore store(fs);
    const ParsedFeed parsed = makeParsedFeed();
    FeedCache merged;
    StoreError writeError = StoreError::Ok;
    assert(store.mergeAndSave(5, parsed, merged, writeError) == StoreError::Ok);
    const std::string before = fs.files["/data/rss-reader/feed-5.json"];
    assert(!before.empty());

    ParsedFeed changed = parsed;
    std::strcpy(changed.articles[0].text, "Replacement should not be stored.");
    fs.failWrite = true;
    assert(store.mergeAndSave(5, changed, merged, writeError) == StoreError::WriteFailed);
    assert(writeError == StoreError::WriteFailed);
    assert(fs.files["/data/rss-reader/feed-5.json"] == before);
    assert(fs.files.count("/data/rss-reader/feed-5.json.tmp") == 0);
    fs.failWrite = false;

    fs.corruptNextReadback = true;
    assert(store.mergeAndSave(5, changed, merged, writeError) == StoreError::VerifyFailed);
    assert(fs.files["/data/rss-reader/feed-5.json"] == before);
    assert(fs.files.count("/data/rss-reader/feed-5.json.tmp") == 0);
}

void testMissingUsbAndInvalidCache() {
    FakeCacheFileSystem fs;
    FeedCacheStore store(fs);
    FeedCache cache;
    assert(store.loadFeed(5, cache) == StoreError::NotFound);
    fs.usbOwned = true;
    assert(store.loadFeed(5, cache) == StoreError::UsbOwned);
    assert(store.saveFeed(cache) == StoreError::UsbOwned);
    fs.usbOwned = false;
    fs.mounted = false;
    fs.mountSucceeds = false;
    assert(store.loadFeed(5, cache) == StoreError::NoSdCard);
    assert(store.saveFeed(cache) == StoreError::NoSdCard);

    fs.mounted = true;
    fs.mountSucceeds = true;
    fs.files["/data/rss-reader/feed-5.json"] = "not-json";
    assert(store.loadFeed(5, cache) == StoreError::InvalidData);
    StoreError writeError = StoreError::Ok;
    const ParsedFeed parsed = makeParsedFeed();
    assert(store.mergeAndSave(5, parsed, cache, writeError) == StoreError::InvalidData);
    assert(fs.files["/data/rss-reader/feed-5.json"] == "not-json");
}

void testInPlaceMergeOrderingAndReadStateAtCapacity() {
    FakeCacheFileSystem fs;
    FeedCacheStore store(fs);
    ParsedFeed parsed = makeParsedFeed();
    parsed.articleCount = kRssArticlesPerFeed;
    for (size_t i = 0; i < parsed.articleCount; ++i) {
        parsed.articles[i].id = 100 + i;
        std::strcpy(parsed.articles[i].title, "Old article");
    }
    FeedCache merged;
    StoreError writeError;
    assert(store.mergeAndSave(5, parsed, merged, writeError) == StoreError::Ok);
    assert(store.markRead(5, 119, true) == StoreError::Ok);
    parsed.articleCount = 3;
    parsed.articles[0].id = 119;
    parsed.articles[1].id = 999;
    parsed.articles[2].id = 101;
    assert(store.mergeAndSave(5, parsed, merged, writeError) == StoreError::Ok);
    assert(merged.articleCount == 20);
    assert(merged.articles[0].summary.id == 119 && merged.articles[0].summary.read);
    assert(merged.articles[1].summary.id == 999);
    assert(merged.articles[2].summary.id == 101);
    assert(merged.articles[3].summary.id == 100);
    const auto before = fs.files;
    fs.failRead = true;
    assert(store.mergeAndSave(5, parsed, merged, writeError) == StoreError::ReadFailed);
    assert(fs.files == before);
}

}  // namespace

int main() {
    testCacheRoundTripAndArticleLookup();
    testMergePreservesReadAndDeduplicates();
    testIndexRoundTripAndLimits();
    testMaximumTwentyArticleCacheFitsBoundedFile();
    testFailureDoesNotDeleteExistingCache();
    testMissingUsbAndInvalidCache();
    testInPlaceMergeOrderingAndReadStateAtCapacity();
    std::printf("RSS Reader cache C++ host tests passed!\n");
    return 0;
}
