#pragma once

#include <cstddef>
#include <cstdint>

#include "FeedParser.h"
#include "RssConfigStore.h"

namespace cardputer_os {
namespace rss_reader {

constexpr size_t kRssMaxIndexArticles = 48;
constexpr size_t kRssMaxFeedCacheBytes = 32768;

struct ArticleSummary {
    uint64_t id = 0;
    uint32_t feedId = 0;
    bool read = false;
    char title[kRssMaxArticleTitle + 1] = {0};
    char link[kRssMaxArticleLink + 1] = {0};
    char published[kRssMaxArticleDate + 1] = {0};
};

struct CachedArticle {
    ArticleSummary summary;
    char guid[kRssMaxArticleGuid + 1] = {0};
    char text[kRssMaxArticleText + 1] = {0};
};

struct FeedCache {
    uint32_t feedId = 0;
    char feedTitle[kRssMaxFeedTitle + 1] = {0};
    char feedDescription[kRssMaxFeedDescription + 1] = {0};
    size_t articleCount = 0;
    CachedArticle articles[kRssArticlesPerFeed];
};

class FeedCacheStore {
public:
    static constexpr uint32_t kSchemaVersion = 1;
    static constexpr const char* kIndexPath = "/data/rss-reader/articles.json";

    explicit FeedCacheStore(IRssFileSystem& filesystem) : filesystem_(filesystem) {}

    // Per-feed full-content caches stay on SD. The index contains summaries only
    // and is bounded independently of the per-feed cache files.
    StoreError loadFeed(uint32_t feedId, FeedCache& out);
    StoreError saveFeed(const FeedCache& cache);
    // Merge separately so the worker can free its parsed feed before writing
    // JSON and allocating readback buffers. Existing mergeAndSave callers stay
    // supported and retain the same on-disk format.
    StoreError mergeFeed(uint32_t feedId, const ParsedFeed& parsed, FeedCache& merged);
    StoreError mergeAndSave(uint32_t feedId,
                            const ParsedFeed& parsed,
                            FeedCache& merged,
                            StoreError& writeError);

    StoreError loadIndex(ArticleSummary* out, size_t maxEntries, size_t& outCount);
    StoreError saveIndex(const ArticleSummary* summaries, size_t count);
    StoreError loadArticle(uint32_t feedId, uint64_t articleId, CachedArticle& out);
    StoreError markRead(uint32_t feedId, uint64_t articleId, bool read);

private:
    StoreError ensureReady();
    StoreError replaceFile(const char* targetPath,
                           const char* tempPath,
                           const char* backupPath,
                           const char* data,
                           size_t length);
    void feedPaths(uint32_t feedId,
                   char* target,
                   size_t targetCapacity,
                   char* temp,
                   size_t tempCapacity,
                   char* backup,
                   size_t backupCapacity) const;

    IRssFileSystem& filesystem_;
};

}  // namespace rss_reader
}  // namespace cardputer_os
