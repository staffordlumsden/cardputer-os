#pragma once

#include <cstddef>
#include <cstdint>

#include "RssCatalog.h"

namespace cardputer_os {
namespace rss_reader {

constexpr size_t kOpmlMaxFileBytes = 65536;
constexpr size_t kOpmlMaxGroups = kRssMaxFeeds;
constexpr size_t kOpmlMaxNesting = 16;

struct OpmlSubscription {
    char title[kRssMaxFeedName + 1] = {0};
    char url[kRssMaxUrl + 1] = {0};
    char groupName[kRssMaxCategoryName + 1] = {0};
    bool autoTitle = false;
};

struct OpmlImportData {
    OpmlSubscription subscriptions[kRssMaxFeeds];
    size_t subscriptionCount = 0;
    char groups[kOpmlMaxGroups][kRssMaxCategoryName + 1] = {};
    size_t groupCount = 0;
    size_t duplicateCount = 0;
    size_t invalidCount = 0;
    size_t capacitySkippedCount = 0;
    size_t feedOutlineCount = 0;
};

enum class OpmlParseError : uint8_t {
    None = 0,
    Empty,
    TooLarge,
    Malformed,
    Unsupported,
    NoFeedOutlines,
};

const char* opmlParseErrorMessage(OpmlParseError error);

// Parses an already bounded OPML 1.0/2.0 document into fixed-capacity state.
// URLs already present in existingCatalog and duplicates inside the document
// are counted and omitted. Invalid URLs are counted and omitted.
bool parseOpml(const char* xml,
               size_t size,
               const RssCatalog& existingCatalog,
               OpmlImportData& out,
               OpmlParseError& error);

}  // namespace rss_reader
}  // namespace cardputer_os
