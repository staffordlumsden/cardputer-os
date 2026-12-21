#pragma once

#include <cstddef>
#include <cstdint>

namespace cardputer_os {
namespace rss_reader {

// Resolves an HTTP Location header against the current absolute HTTP/HTTPS
// URL. Returns false for unsupported schemes, missing authorities, overflow,
// or an HTTPS-to-HTTP downgrade.
bool resolveFeedRedirect(const char* currentUrl,
                         const char* location,
                         char* out,
                         size_t capacity);

bool isHttpsFeedUrl(const char* url);
bool isHttpFeedUrl(const char* url);

enum class FetchPolicyError : uint8_t {
    None = 0,
    Http,
    TooLarge,
    Incomplete,
    Redirect,
};

FetchPolicyError classifyFeedHttpStatus(int status);
FetchPolicyError validateFeedDownloadSize(int declaredLength,
                                           size_t received,
                                           size_t maxBytes);
FetchPolicyError validateFeedRedirect(uint8_t redirectCount, uint8_t maxRedirects);

}  // namespace rss_reader
}  // namespace cardputer_os
