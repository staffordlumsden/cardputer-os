#pragma once

#include <cstddef>
#include <cstdint>

namespace cardputer_os {
namespace rss_reader {

constexpr size_t kRssMaxUserCategories = 5;
constexpr size_t kRssMaxFeeds = 32;
constexpr size_t kRssMaxCategoryName = 31;
constexpr size_t kRssMaxFeedName = 47;
constexpr size_t kRssMaxUrl = 191;

enum class ConfigError : uint8_t {
    None = 0,
    EmptyCategoryName,
    CategoryNameTooLong,
    DuplicateCategoryName,
    CategoryLimit,
    InvalidCategory,
    EmptyUrl,
    UrlTooLong,
    InvalidUrl,
    DuplicateUrl,
    FeedNameTooLong,
    FeedLimit,
    FeedNotFound,
    InvalidFeedId,
};

const char* configErrorMessage(ConfigError error);

struct Category {
    char name[kRssMaxCategoryName + 1] = {0};
};

struct Feed {
    uint32_t id = 0;
    char name[kRssMaxFeedName + 1] = {0};
    char url[kRssMaxUrl + 1] = {0};
    char normalizedUrl[kRssMaxUrl + 1] = {0};
    int16_t categoryIndex = -1;
    // True while the name is a temporary host-derived label. A successfully
    // retrieved feed title may replace only these labels.
    bool autoName = false;
};

// Validates and normalises an HTTP/HTTPS feed URL for duplicate detection.
// Scheme and host are lower-cased, default ports and fragments are removed,
// and an empty root path is stored as no trailing slash.
bool normalizeFeedUrl(const char* input, char* output, size_t outputCapacity,
                      ConfigError& error);

// Produces a bounded temporary display name from the normalised URL host.
void defaultFeedName(const char* normalizedUrl, char* output, size_t outputCapacity);

class RssCatalog {
public:
    static constexpr size_t kMaxCategories = kRssMaxUserCategories;
    static constexpr size_t kMaxFeeds = kRssMaxFeeds;
    static constexpr int16_t kUncategorised = -1;

    void clear();

    size_t categoryCount() const { return categoryCount_; }
    const Category& category(size_t index) const { return categories_[index]; }
    size_t feedCount() const { return feedCount_; }
    const Feed& feed(size_t index) const { return feeds_[index]; }
    uint32_t nextFeedId() const { return nextFeedId_; }

    bool createCategory(const char* name, ConfigError& error);
    bool renameCategory(size_t index, const char* name, ConfigError& error);
    // Moves every affected feed to Uncategorised and shifts later category
    // indices down. The implicit Uncategorised group is never stored.
    bool deleteCategory(size_t index, size_t& movedFeeds, ConfigError& error);

    bool addFeed(const char* url,
                 const char* name,
                 int16_t categoryIndex,
                 ConfigError& error,
                 uint32_t* outId = nullptr);
    bool updateFeed(uint32_t id,
                    const char* url,
                    const char* name,
                    int16_t categoryIndex,
                    ConfigError& error);
    bool removeFeed(uint32_t id);
    // Persistence-only path used after strict validation; preserves stable IDs.
    bool restoreFeed(uint32_t id,
                     const char* url,
                     const char* name,
                     int16_t categoryIndex,
                     ConfigError& error,
                     bool autoName = false);
    bool setRetrievedTitle(uint32_t id, const char* title);
    bool restoreFeedName(uint32_t id, const char* name, bool autoName);

    int16_t findFeedIndex(uint32_t id) const;
    const Feed* findFeed(uint32_t id) const;
    size_t feedCountForCategory(int16_t categoryIndex) const;
    const char* categoryLabel(int16_t categoryIndex) const;

    bool setNextFeedId(uint32_t nextId);

private:
    bool validateCategoryName(const char* name, size_t ignoreIndex,
                              char* normalized, ConfigError& error) const;
    bool appendFeed(uint32_t id,
                    const char* url,
                    const char* name,
                    int16_t categoryIndex,
                    bool autoName,
                    ConfigError& error);

    Category categories_[kMaxCategories];
    Feed feeds_[kMaxFeeds];
    size_t categoryCount_ = 0;
    size_t feedCount_ = 0;
    uint32_t nextFeedId_ = 1;
};

}  // namespace rss_reader
}  // namespace cardputer_os
