#pragma once

#include <cstddef>
#include <cstdint>

#include "ArticleCache.h"

namespace cardputer_os {
namespace rss_reader {

enum class FeedRefreshError : uint8_t {
    None = 0,
    QueueFull,
    Memory,
    Transport,
    Tls,
    Http,
    Redirect,
    TooLarge,
    Incomplete,
    Parse,
    Unsupported,
    Cache,
    Clock,
    Timeout,
    Encoding,
};

struct FeedRefreshJob {
    uint32_t feedId = 0;
    char url[kRssMaxUrl + 1] = {0};
};

struct FeedRefreshResult {
    uint32_t feedId = 0;
    bool networkOk = false;
    bool cachedOk = false;
    FeedRefreshError error = FeedRefreshError::None;
    StoreError cacheError = StoreError::Ok;
    int httpStatus = 0;
    int transportError = 0;
    int tlsError = 0;
    FeedParseError parseError = FeedParseError::None;
    size_t receivedBytes = 0;
    uint8_t redirectCount = 0;
    char feedTitle[kRssMaxFeedTitle + 1] = {0};
    char feedDescription[kRssMaxFeedDescription + 1] = {0};
    size_t summaryCount = 0;
    ArticleSummary summaries[kRssArticlesPerFeed];
};

bool feedRefreshInit(FeedCacheStore& cacheStore);
bool feedRefreshStart(const FeedRefreshJob& job);
bool feedRefreshPoll(FeedRefreshResult& result);
const char* feedRefreshErrorText(FeedRefreshError error);
void formatFeedRefreshFailure(const FeedRefreshResult& result,
                              char* output, size_t capacity);
void formatFeedRefreshSummary(const char* lastFailure, size_t failures,
                              size_t total, char* output, size_t capacity);

}  // namespace rss_reader
}  // namespace cardputer_os
