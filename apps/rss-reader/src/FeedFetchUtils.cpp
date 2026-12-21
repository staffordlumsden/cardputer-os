#include "FeedFetchUtils.h"

#include <cctype>
#include <cstring>

namespace cardputer_os {
namespace rss_reader {

namespace {

constexpr size_t kMaxFetchUrl = 768;

bool prefixIgnoreCase(const char* text, const char* prefix) {
    if (!text || !prefix) return false;
    while (*prefix) {
        if (*text == '\0' ||
            std::tolower(static_cast<unsigned char>(*text)) !=
                std::tolower(static_cast<unsigned char>(*prefix))) {
            return false;
        }
        ++text;
        ++prefix;
    }
    return true;
}

bool copyBounded(char* out, size_t capacity, const char* source, size_t length) {
    if (!out || capacity == 0 || length + 1 > capacity) return false;
    if (length) std::memcpy(out, source, length);
    out[length] = '\0';
    return true;
}

bool append(char* out,
            size_t capacity,
            size_t& length,
            const char* source,
            size_t sourceLength) {
    if (!out || !source || length + sourceLength + 1 > capacity) return false;
    if (sourceLength) std::memcpy(out + length, source, sourceLength);
    length += sourceLength;
    out[length] = '\0';
    return true;
}

bool validHttpUrl(const char* url) {
    if (!url || !(prefixIgnoreCase(url, "http://") || prefixIgnoreCase(url, "https://"))) {
        return false;
    }
    const char* authority = url + (prefixIgnoreCase(url, "https://") ? 8 : 7);
    return *authority != '\0' && *authority != '/' && *authority != '?' &&
           *authority != '#';
}

}  // namespace

bool isHttpsFeedUrl(const char* url) {
    return validHttpUrl(url) && prefixIgnoreCase(url, "https://");
}

bool isHttpFeedUrl(const char* url) {
    return validHttpUrl(url) && prefixIgnoreCase(url, "http://");
}

FetchPolicyError classifyFeedHttpStatus(int status) {
    if (status <= 0) return FetchPolicyError::Http;
    return status == 200 ? FetchPolicyError::None : FetchPolicyError::Http;
}

FetchPolicyError validateFeedDownloadSize(int declaredLength,
                                           size_t received,
                                           size_t maxBytes) {
    if (maxBytes == 0 || received > maxBytes) return FetchPolicyError::TooLarge;
    if (declaredLength > static_cast<int>(maxBytes)) return FetchPolicyError::TooLarge;
    if (declaredLength < 0 && received >= maxBytes) return FetchPolicyError::TooLarge;
    if (declaredLength >= 0 && received != static_cast<size_t>(declaredLength)) {
        return received >= maxBytes ? FetchPolicyError::TooLarge
                                    : FetchPolicyError::Incomplete;
    }
    return received == 0 ? FetchPolicyError::Incomplete : FetchPolicyError::None;
}

FetchPolicyError validateFeedRedirect(uint8_t redirectCount, uint8_t maxRedirects) {
    return redirectCount >= maxRedirects ? FetchPolicyError::Redirect
                                         : FetchPolicyError::None;
}

bool resolveFeedRedirect(const char* currentUrl,
                         const char* location,
                         char* out,
                         size_t capacity) {
    if (!out || capacity < 2) return false;
    out[0] = '\0';
    if (!validHttpUrl(currentUrl) || !location) return false;
    while (*location == ' ' || *location == '\t') ++location;
    size_t locationLength = std::strlen(location);
    while (locationLength > 0 &&
           (location[locationLength - 1] == ' ' || location[locationLength - 1] == '\t')) {
        --locationLength;
    }
    if (locationLength == 0 || locationLength > kMaxFetchUrl) return false;

    if (prefixIgnoreCase(location, "http://") || prefixIgnoreCase(location, "https://")) {
        if (!validHttpUrl(location) || locationLength + 1 > capacity) return false;
        if (prefixIgnoreCase(currentUrl, "https://") && prefixIgnoreCase(location, "http://")) {
            return false;
        }
        return copyBounded(out, capacity, location, locationLength);
    }

    const bool https = prefixIgnoreCase(currentUrl, "https://");
    const size_t schemeLength = https ? 8 : 7;
    if (location[0] == '/' && locationLength > 1 && location[1] == '/') {
        size_t length = 0;
        return append(out, capacity, length, https ? "https:" : "http:", https ? 6 : 5) &&
               append(out, capacity, length, location, locationLength);
    }

    const char* authorityStart = currentUrl + schemeLength;
    const char* authorityEnd = authorityStart;
    while (*authorityEnd && *authorityEnd != '/' && *authorityEnd != '?' &&
           *authorityEnd != '#') {
        ++authorityEnd;
    }
    const size_t authorityLength = static_cast<size_t>(authorityEnd - authorityStart);
    if (authorityLength == 0) return false;

    if (location[0] == '/') {
        size_t length = 0;
        if (!append(out, capacity, length, currentUrl, schemeLength + authorityLength)) {
            return false;
        }
        return append(out, capacity, length, location, locationLength);
    }

    const char* pathStart = authorityEnd;
    const char* query = std::strchr(pathStart, '?');
    const char* fragment = std::strchr(pathStart, '#');
    const char* end = query ? query : (fragment ? fragment : pathStart + std::strlen(pathStart));
    const char* lastSlash = nullptr;
    for (const char* p = pathStart; p < end; ++p) {
        if (*p == '/') lastSlash = p;
    }
    size_t prefixLength = static_cast<size_t>(pathStart - currentUrl);
    bool addSlash = false;
    if (lastSlash) {
        prefixLength = static_cast<size_t>(lastSlash - currentUrl) + 1;
    } else {
        prefixLength = schemeLength + authorityLength;
        addSlash = true;
    }

    size_t length = 0;
    if (!append(out, capacity, length, currentUrl, prefixLength)) return false;
    if (addSlash && !append(out, capacity, length, "/", 1)) return false;
    return append(out, capacity, length, location, locationLength);
}

}  // namespace rss_reader
}  // namespace cardputer_os
