#include "FeedRefreshClient.h"

#include <cstdio>

namespace cardputer_os {
namespace rss_reader {

void formatFeedRefreshFailure(const FeedRefreshResult& result,
                              char* output, size_t capacity) {
    if (!output || !capacity) return;
    if (result.error == FeedRefreshError::Http) {
        std::snprintf(output, capacity, "HTTP %d - FEED SERVER REFUSED", result.httpStatus);
    } else if (result.error == FeedRefreshError::Tls && result.tlsError == -12288) {
        std::snprintf(output, capacity, "TLS TRUST CHAIN FAILED (-12288)");
    } else if (result.error == FeedRefreshError::Tls && result.tlsError) {
        std::snprintf(output, capacity, "TLS ERROR %d", result.tlsError);
    } else if (result.error == FeedRefreshError::Transport) {
        std::snprintf(output, capacity, "CONNECTION FAILED (%d)", result.transportError);
    } else if (result.error == FeedRefreshError::Cache) {
        std::snprintf(output, capacity, "CACHE: %s", storeErrorMessage(result.cacheError));
    } else if (result.error == FeedRefreshError::Parse) {
        std::snprintf(output, capacity, "%s", feedParseErrorText(result.parseError));
    } else {
        std::snprintf(output, capacity, "%s", feedRefreshErrorText(result.error));
    }
}

void formatFeedRefreshSummary(const char* lastFailure, size_t failures,
                              size_t total, char* output, size_t capacity) {
    if (!output || !capacity) return;
    if (!failures) {
        std::snprintf(output, capacity, "REFRESH COMPLETE - CACHE READY");
    } else if (total == 1) {
        std::snprintf(output, capacity, "%s", lastFailure ? lastFailure : "REFRESH FAILED");
    } else {
        std::snprintf(output, capacity, "%.40s (%u/%u FAILED)",
                      lastFailure ? lastFailure : "REFRESH FAILED",
                      static_cast<unsigned>(failures), static_cast<unsigned>(total));
    }
}

}  // namespace rss_reader
}  // namespace cardputer_os
