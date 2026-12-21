#pragma once

#include <cstddef>
#include <cstdint>

namespace cardputer_os {
namespace rss_reader {

constexpr size_t kRssMaxResponseBytes = 32768;
constexpr size_t kRssArticlesPerFeed = 20;
constexpr size_t kRssMaxArticleTitle = 95;
constexpr size_t kRssMaxArticleLink = 191;
constexpr size_t kRssMaxArticleGuid = 95;
constexpr size_t kRssMaxArticleDate = 31;
constexpr size_t kRssMaxArticleText = 768;
constexpr size_t kRssMaxFeedTitle = 63;
constexpr size_t kRssMaxFeedDescription = 159;

enum class FeedFormat : uint8_t {
    Unknown = 0,
    Rss20,
    Atom10,
};

enum class FeedParseError : uint8_t {
    None = 0,
    Empty,
    TooLarge,
    Unsupported,
    Malformed,
};

const char* feedParseErrorText(FeedParseError error);

struct ParsedArticle {
    uint64_t id = 0;
    char guid[kRssMaxArticleGuid + 1] = {0};
    char title[kRssMaxArticleTitle + 1] = {0};
    char link[kRssMaxArticleLink + 1] = {0};
    char published[kRssMaxArticleDate + 1] = {0};
    char text[kRssMaxArticleText + 1] = {0};
    bool read = false;
};

struct ParsedFeed {
    FeedFormat format = FeedFormat::Unknown;
    char title[kRssMaxFeedTitle + 1] = {0};
    char description[kRssMaxFeedDescription + 1] = {0};
    size_t articleCount = 0;
    ParsedArticle articles[kRssArticlesPerFeed];
};

bool parseRssAtomFeed(const char* body,
                      size_t size,
                      uint32_t feedId,
                      ParsedFeed& out,
                      FeedParseError& error);

uint64_t stableArticleId(uint32_t feedId,
                         const char* guid,
                         const char* link,
                         const char* title,
                         const char* published);

// Bounded conversion used by the parser and directly testable on host.
bool htmlToPlainText(const char* input,
                     size_t inputLength,
                     char* output,
                     size_t outputCapacity);

// Entity decoding without interpreting angle brackets as HTML (URLs, dates,
// identifiers and feed metadata). Shared with the incremental parser.
bool decodeFeedText(const char* input, size_t inputLength,
                    char* output, size_t outputCapacity);

}  // namespace rss_reader
}  // namespace cardputer_os
