#include "RssCatalog.h"

#include <cctype>
#include <cstdio>
#include <cstring>

namespace cardputer_os {
namespace rss_reader {

namespace {

constexpr const char* kUncategorisedLabel = "UNCATEGORISED";

bool copyBounded(char* destination, size_t capacity, const char* source) {
    if (!destination || capacity == 0) return false;
    if (!source) {
        destination[0] = '\0';
        return false;
    }
    std::strncpy(destination, source, capacity - 1);
    destination[capacity - 1] = '\0';
    return true;
}

char lowerAscii(char value) {
    const unsigned char byte = static_cast<unsigned char>(value);
    if (byte >= 'A' && byte <= 'Z') {
        return static_cast<char>(byte - 'A' + 'a');
    }
    return value;
}

bool equalsIgnoreCase(const char* a, const char* b) {
    if (!a || !b) return a == b;
    while (*a && *b) {
        if (lowerAscii(*a) != lowerAscii(*b)) return false;
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

bool startsWithIgnoreCase(const char* text, const char* prefix) {
    if (!text || !prefix) return false;
    while (*prefix) {
        if (*text == '\0' || lowerAscii(*text) != lowerAscii(*prefix)) return false;
        ++text;
        ++prefix;
    }
    return true;
}

void trimCopy(const char* input, char* output, size_t capacity) {
    if (!output || capacity == 0) return;
    output[0] = '\0';
    if (!input) return;
    while (*input == ' ' || *input == '\t') ++input;
    size_t length = std::strlen(input);
    while (length > 0 && (input[length - 1] == ' ' || input[length - 1] == '\t')) {
        --length;
    }
    const size_t copied = length < capacity - 1 ? length : capacity - 1;
    std::memcpy(output, input, copied);
    output[copied] = '\0';
}

bool isValidHost(const char* host, size_t length) {
    if (!host || length == 0) return false;
    if (host[0] == '[') {
        if (length < 4 || host[length - 1] != ']') return false;
        bool hasColon = false;
        for (size_t i = 1; i + 1 < length; ++i) {
            const unsigned char byte = static_cast<unsigned char>(host[i]);
            if (byte == ':') hasColon = true;
            else if (!(std::isxdigit(byte) || byte == '.')) return false;
        }
        return hasColon;
    }

    size_t labelStart = 0;
    for (size_t i = 0; i <= length; ++i) {
        if (i != length && host[i] != '.') {
            const unsigned char byte = static_cast<unsigned char>(host[i]);
            if (!(std::isalnum(byte) || byte == '-')) return false;
            continue;
        }
        const size_t labelLength = i - labelStart;
        if (labelLength == 0 || labelLength > 63 || host[labelStart] == '-' ||
            host[i - 1] == '-') {
            return false;
        }
        labelStart = i + 1;
    }
    return true;
}

bool parseDecimalPort(const char* text, size_t length, uint16_t& port) {
    if (!text || length == 0 || length > 5) return false;
    uint32_t value = 0;
    for (size_t i = 0; i < length; ++i) {
        if (text[i] < '0' || text[i] > '9') return false;
        value = value * 10U + static_cast<uint32_t>(text[i] - '0');
    }
    if (value == 0 || value > 65535U) return false;
    port = static_cast<uint16_t>(value);
    return true;
}

bool appendText(char* output,
                size_t capacity,
                size_t& length,
                const char* text,
                size_t textLength) {
    if (!output || !text || length + textLength >= capacity) return false;
    std::memcpy(output + length, text, textLength);
    length += textLength;
    output[length] = '\0';
    return true;
}

}  // namespace

const char* configErrorMessage(ConfigError error) {
    switch (error) {
        case ConfigError::None: return "OK";
        case ConfigError::EmptyCategoryName: return "CATEGORY NAME REQUIRED";
        case ConfigError::CategoryNameTooLong: return "CATEGORY NAME TOO LONG";
        case ConfigError::DuplicateCategoryName: return "CATEGORY ALREADY EXISTS";
        case ConfigError::CategoryLimit: return "LIMIT 5 USER CATEGORIES";
        case ConfigError::InvalidCategory: return "CATEGORY NOT AVAILABLE";
        case ConfigError::EmptyUrl: return "FEED URL REQUIRED";
        case ConfigError::UrlTooLong: return "FEED URL TOO LONG";
        case ConfigError::InvalidUrl: return "USE A VALID HTTP/HTTPS URL";
        case ConfigError::DuplicateUrl: return "FEED URL ALREADY SUBSCRIBED";
        case ConfigError::FeedNameTooLong: return "DISPLAY NAME TOO LONG";
        case ConfigError::FeedLimit: return "LIMIT 32 FEED SUBSCRIPTIONS";
        case ConfigError::FeedNotFound: return "FEED NOT FOUND";
        case ConfigError::InvalidFeedId: return "INVALID FEED ID";
    }
    return "CONFIGURATION ERROR";
}

bool normalizeFeedUrl(const char* input,
                      char* output,
                      size_t outputCapacity,
                      ConfigError& error) {
    error = ConfigError::None;
    if (!output || outputCapacity < 2) {
        error = ConfigError::InvalidUrl;
        return false;
    }
    output[0] = '\0';
    if (!input) {
        error = ConfigError::EmptyUrl;
        return false;
    }

    char trimmed[kRssMaxUrl + 1] = {0};
    trimCopy(input, trimmed, sizeof(trimmed));
    if (trimmed[0] == '\0') {
        error = ConfigError::EmptyUrl;
        return false;
    }
    if (std::strlen(input) > kRssMaxUrl) {
        error = ConfigError::UrlTooLong;
        return false;
    }

    const bool http = startsWithIgnoreCase(trimmed, "http://");
    const bool https = startsWithIgnoreCase(trimmed, "https://");
    if (!http && !https) {
        error = ConfigError::InvalidUrl;
        return false;
    }

    const char* authority = trimmed + (https ? 8 : 7);
    if (*authority == '\0') {
        error = ConfigError::InvalidUrl;
        return false;
    }

    const char* authorityEnd = authority;
    while (*authorityEnd && *authorityEnd != '/' && *authorityEnd != '?' &&
           *authorityEnd != '#') {
        if (*authorityEnd == '@' || static_cast<unsigned char>(*authorityEnd) <= 0x20) {
            error = ConfigError::InvalidUrl;
            return false;
        }
        ++authorityEnd;
    }

    const size_t authorityLength = static_cast<size_t>(authorityEnd - authority);
    if (authorityLength == 0 || authorityLength >= kRssMaxUrl) {
        error = ConfigError::InvalidUrl;
        return false;
    }

    char authorityBuf[kRssMaxUrl + 1] = {0};
    std::memcpy(authorityBuf, authority, authorityLength);
    authorityBuf[authorityLength] = '\0';

    size_t hostLength = authorityLength;
    size_t portOffset = authorityLength;
    size_t portLength = 0;
    if (authorityBuf[0] == '[') {
        const char* close = std::strchr(authorityBuf, ']');
        if (!close) {
            error = ConfigError::InvalidUrl;
            return false;
        }
        hostLength = static_cast<size_t>(close - authorityBuf) + 1;
        if (authorityBuf[hostLength] == ':') {
            portOffset = hostLength + 1;
            portLength = authorityLength - portOffset;
            if (portLength == 0) {
                error = ConfigError::InvalidUrl;
                return false;
            }
        } else if (authorityBuf[hostLength] != '\0') {
            error = ConfigError::InvalidUrl;
            return false;
        }
    } else {
        const char* colon = std::strrchr(authorityBuf, ':');
        if (colon) {
            if (std::strchr(authorityBuf, ':') != colon) {
                error = ConfigError::InvalidUrl;
                return false;
            }
            hostLength = static_cast<size_t>(colon - authorityBuf);
            portOffset = hostLength + 1;
            portLength = authorityLength - portOffset;
            if (portLength == 0) {
                error = ConfigError::InvalidUrl;
                return false;
            }
        }
    }

    if (hostLength == 0 || (hostLength == 1 && authorityBuf[0] == '[')) {
        error = ConfigError::InvalidUrl;
        return false;
    }
    if (authorityBuf[0] == '[' &&
        authorityBuf[hostLength - 1] != ']') {
        error = ConfigError::InvalidUrl;
        return false;
    }
    if (authorityBuf[0] != '[') {
        if (authorityBuf[0] == '.' || authorityBuf[hostLength - 1] == '.' ||
            std::strstr(authorityBuf, "..") != nullptr) {
            error = ConfigError::InvalidUrl;
            return false;
        }
    }
    if (!isValidHost(authorityBuf, hostLength)) {
        error = ConfigError::InvalidUrl;
        return false;
    }

    uint16_t port = 0;
    if (portLength > 0) {
        if (!parseDecimalPort(authorityBuf + portOffset, portLength, port)) {
            error = ConfigError::InvalidUrl;
            return false;
        }
    }

    const bool defaultPort = (http && port == 80) || (https && port == 443);
    const char* path = (*authorityEnd == '#') ? "" : authorityEnd;

    char pathBuf[kRssMaxUrl + 1] = {0};
    size_t pathLength = 0;
    bool hasQuery = false;
    if (*path != '\0') {
        const char* fragment = std::strchr(path, '#');
        const size_t fullLength = fragment ? static_cast<size_t>(fragment - path)
                                           : std::strlen(path);
        if (fullLength >= sizeof(pathBuf)) {
            error = ConfigError::UrlTooLong;
            return false;
        }
        std::memcpy(pathBuf, path, fullLength);
        pathBuf[fullLength] = '\0';
        pathLength = fullLength;
        hasQuery = std::strchr(pathBuf, '?') != nullptr;
    }

    if (!hasQuery && pathLength == 1 && pathBuf[0] == '/') {
        pathBuf[0] = '\0';
        pathLength = 0;
    }

    size_t outputLength = 0;
    output[0] = '\0';
    if (!appendText(output, outputCapacity, outputLength, https ? "https://" : "http://",
                    https ? 8 : 7)) {
        error = ConfigError::UrlTooLong;
        return false;
    }
    for (size_t i = 0; i < hostLength; ++i) {
        const char value = lowerAscii(authorityBuf[i]);
        if (!appendText(output, outputCapacity, outputLength, &value, 1)) {
            error = ConfigError::UrlTooLong;
            return false;
        }
    }
    if (portLength > 0 && !defaultPort) {
        char portText[8] = {0};
        std::snprintf(portText, sizeof(portText), ":%u", static_cast<unsigned>(port));
        if (!appendText(output, outputCapacity, outputLength, portText,
                        std::strlen(portText))) {
            error = ConfigError::UrlTooLong;
            return false;
        }
    }
    if (!appendText(output, outputCapacity, outputLength, pathBuf, pathLength)) {
        error = ConfigError::UrlTooLong;
        return false;
    }

    if (outputLength == 0 || outputLength > kRssMaxUrl) {
        error = ConfigError::UrlTooLong;
        return false;
    }
    return true;
}

void defaultFeedName(const char* normalizedUrl, char* output, size_t outputCapacity) {
    if (!output || outputCapacity == 0) return;
    output[0] = '\0';
    if (!normalizedUrl) return;

    const char* authority = nullptr;
    if (startsWithIgnoreCase(normalizedUrl, "https://")) {
        authority = normalizedUrl + 8;
    } else if (startsWithIgnoreCase(normalizedUrl, "http://")) {
        authority = normalizedUrl + 7;
    }
    if (!authority) return;

    const char* end = authority;
    while (*end && *end != '/' && *end != '?' && *end != '#') ++end;
    size_t fullLength = static_cast<size_t>(end - authority);
    if (fullLength == 0) return;
    if (authority[0] != '[') {
        const char* colon = static_cast<const char*>(std::memchr(authority, ':', fullLength));
        if (colon) fullLength = static_cast<size_t>(colon - authority);
    }
    if (fullLength == 0) return;

    const char* start = authority;
    size_t length = fullLength;
    if (length > 4 && startsWithIgnoreCase(authority, "www.")) {
        start += 4;
        length -= 4;
    }
    if (length > outputCapacity - 1) length = outputCapacity - 1;
    std::memcpy(output, start, length);
    output[length] = '\0';
}

void RssCatalog::clear() {
    categoryCount_ = 0;
    feedCount_ = 0;
    nextFeedId_ = 1;
}

bool RssCatalog::validateCategoryName(const char* name,
                                      size_t ignoreIndex,
                                      char* normalized,
                                      ConfigError& error) const {
    error = ConfigError::None;
    if (!name || !normalized) {
        error = ConfigError::EmptyCategoryName;
        return false;
    }
    trimCopy(name, normalized, kRssMaxCategoryName + 1);
    if (normalized[0] == '\0') {
        error = ConfigError::EmptyCategoryName;
        return false;
    }
    if (std::strlen(name) > kRssMaxCategoryName) {
        error = ConfigError::CategoryNameTooLong;
        return false;
    }
    for (size_t i = 0; i < categoryCount_; ++i) {
        if (i != ignoreIndex && equalsIgnoreCase(categories_[i].name, normalized)) {
            error = ConfigError::DuplicateCategoryName;
            return false;
        }
    }
    return true;
}

bool RssCatalog::createCategory(const char* name, ConfigError& error) {
    if (categoryCount_ >= kMaxCategories) {
        error = ConfigError::CategoryLimit;
        return false;
    }
    char normalized[kRssMaxCategoryName + 1] = {0};
    if (!validateCategoryName(name, kMaxCategories, normalized, error)) return false;
    Category& category = categories_[categoryCount_];
    category = Category{};
    copyBounded(category.name, sizeof(category.name), normalized);
    ++categoryCount_;
    return true;
}

bool RssCatalog::renameCategory(size_t index, const char* name, ConfigError& error) {
    if (index >= categoryCount_) {
        error = ConfigError::InvalidCategory;
        return false;
    }
    char normalized[kRssMaxCategoryName + 1] = {0};
    if (!validateCategoryName(name, index, normalized, error)) return false;
    copyBounded(categories_[index].name, sizeof(categories_[index].name), normalized);
    return true;
}

bool RssCatalog::deleteCategory(size_t index, size_t& movedFeeds, ConfigError& error) {
    movedFeeds = 0;
    if (index >= categoryCount_) {
        error = ConfigError::InvalidCategory;
        return false;
    }
    for (size_t i = 0; i < feedCount_; ++i) {
        if (feeds_[i].categoryIndex == static_cast<int16_t>(index)) {
            feeds_[i].categoryIndex = kUncategorised;
            ++movedFeeds;
        } else if (feeds_[i].categoryIndex > static_cast<int16_t>(index)) {
            --feeds_[i].categoryIndex;
        }
    }
    for (size_t i = index + 1; i < categoryCount_; ++i) {
        categories_[i - 1] = categories_[i];
    }
    categories_[categoryCount_ - 1] = Category{};
    --categoryCount_;
    error = ConfigError::None;
    return true;
}

bool RssCatalog::appendFeed(uint32_t id,
                            const char* url,
                            const char* name,
                            int16_t categoryIndex,
                            bool autoName,
                            ConfigError& error) {
    if (feedCount_ >= kMaxFeeds) {
        error = ConfigError::FeedLimit;
        return false;
    }
    if (id == 0) {
        error = ConfigError::InvalidFeedId;
        return false;
    }
    if (categoryIndex < kUncategorised ||
        categoryIndex >= static_cast<int16_t>(categoryCount_)) {
        error = ConfigError::InvalidCategory;
        return false;
    }
    for (size_t i = 0; i < feedCount_; ++i) {
        if (feeds_[i].id == id) {
            error = ConfigError::InvalidFeedId;
            return false;
        }
    }

    char trimmedUrl[kRssMaxUrl + 1] = {0};
    trimCopy(url, trimmedUrl, sizeof(trimmedUrl));
    char normalized[kRssMaxUrl + 1] = {0};
    if (!normalizeFeedUrl(trimmedUrl, normalized, sizeof(normalized), error)) return false;
    for (size_t i = 0; i < feedCount_; ++i) {
        if (equalsIgnoreCase(feeds_[i].normalizedUrl, normalized)) {
            error = ConfigError::DuplicateUrl;
            return false;
        }
    }

    char trimmedName[kRssMaxFeedName + 1] = {0};
    trimCopy(name, trimmedName, sizeof(trimmedName));
    const bool autoNameRequested = trimmedName[0] == '\0';
    if (autoNameRequested) {
        defaultFeedName(normalized, trimmedName, sizeof(trimmedName));
    }
    if (trimmedName[0] == '\0') {
        error = ConfigError::InvalidUrl;
        return false;
    }
    if (name && std::strlen(name) > kRssMaxFeedName) {
        error = ConfigError::FeedNameTooLong;
        return false;
    }

    Feed& feed = feeds_[feedCount_];
    feed = Feed{};
    feed.id = id;
    copyBounded(feed.name, sizeof(feed.name), trimmedName);
    copyBounded(feed.url, sizeof(feed.url), trimmedUrl);
    copyBounded(feed.normalizedUrl, sizeof(feed.normalizedUrl), normalized);
    feed.categoryIndex = categoryIndex;
    feed.autoName = autoName;
    ++feedCount_;
    error = ConfigError::None;
    return true;
}

bool RssCatalog::addFeed(const char* url,
                         const char* name,
                         int16_t categoryIndex,
                         ConfigError& error,
                         uint32_t* outId) {
    uint32_t id = nextFeedId_;
    while (id == 0 || findFeedIndex(id) >= 0) {
        ++id;
        if (id == 0) id = 1;
    }
    char nameCheck[kRssMaxFeedName + 1] = {0};
    trimCopy(name, nameCheck, sizeof(nameCheck));
    if (!appendFeed(id, url, name, categoryIndex, nameCheck[0] == '\0', error)) {
        return false;
    }
    nextFeedId_ = id + 1;
    if (nextFeedId_ == 0) nextFeedId_ = 1;
    if (outId) *outId = id;
    return true;
}

bool RssCatalog::updateFeed(uint32_t id,
                            const char* url,
                            const char* name,
                            int16_t categoryIndex,
                            ConfigError& error) {
    const int16_t index = findFeedIndex(id);
    if (index < 0) {
        error = ConfigError::FeedNotFound;
        return false;
    }
    if (categoryIndex < kUncategorised ||
        categoryIndex >= static_cast<int16_t>(categoryCount_)) {
        error = ConfigError::InvalidCategory;
        return false;
    }

    char trimmedUrl[kRssMaxUrl + 1] = {0};
    trimCopy(url, trimmedUrl, sizeof(trimmedUrl));
    char normalized[kRssMaxUrl + 1] = {0};
    if (!normalizeFeedUrl(trimmedUrl, normalized, sizeof(normalized), error)) return false;
    for (size_t i = 0; i < feedCount_; ++i) {
        if (feeds_[i].id != id && equalsIgnoreCase(feeds_[i].normalizedUrl, normalized)) {
            error = ConfigError::DuplicateUrl;
            return false;
        }
    }

    char trimmedName[kRssMaxFeedName + 1] = {0};
    trimCopy(name, trimmedName, sizeof(trimmedName));
    const bool autoNameRequested = trimmedName[0] == '\0';
    if (autoNameRequested) {
        defaultFeedName(normalized, trimmedName, sizeof(trimmedName));
    }
    if (trimmedName[0] == '\0') {
        error = ConfigError::InvalidUrl;
        return false;
    }
    if (name && std::strlen(name) > kRssMaxFeedName) {
        error = ConfigError::FeedNameTooLong;
        return false;
    }

    Feed& feed = feeds_[index];
    copyBounded(feed.name, sizeof(feed.name), trimmedName);
    copyBounded(feed.url, sizeof(feed.url), trimmedUrl);
    copyBounded(feed.normalizedUrl, sizeof(feed.normalizedUrl), normalized);
    feed.categoryIndex = categoryIndex;
    feed.autoName = autoNameRequested;
    error = ConfigError::None;
    return true;
}

bool RssCatalog::removeFeed(uint32_t id) {
    const int16_t index = findFeedIndex(id);
    if (index < 0) return false;
    for (size_t i = static_cast<size_t>(index) + 1; i < feedCount_; ++i) {
        feeds_[i - 1] = feeds_[i];
    }
    feeds_[feedCount_ - 1] = Feed{};
    --feedCount_;
    return true;
}

bool RssCatalog::restoreFeed(uint32_t id,
                             const char* url,
                             const char* name,
                             int16_t categoryIndex,
                             ConfigError& error,
                             bool autoName) {
    if (!appendFeed(id, url, name, categoryIndex, autoName, error)) return false;
    if (id >= nextFeedId_) {
        nextFeedId_ = id + 1;
        if (nextFeedId_ == 0) nextFeedId_ = 1;
    }
    return true;
}

bool RssCatalog::setRetrievedTitle(uint32_t id, const char* title) {
    const int16_t index = findFeedIndex(id);
    if (index < 0 || !title || title[0] == '\0') return false;
    Feed& feed = feeds_[index];
    if (!feed.autoName) return false;
    char trimmed[kRssMaxFeedName + 1] = {0};
    trimCopy(title, trimmed, sizeof(trimmed));
    if (trimmed[0] == '\0') return false;
    copyBounded(feed.name, sizeof(feed.name), trimmed);
    return true;
}

bool RssCatalog::restoreFeedName(uint32_t id, const char* name, bool autoName) {
    const int16_t index = findFeedIndex(id);
    if (index < 0) return false;
    Feed& feed = feeds_[index];
    copyBounded(feed.name, sizeof(feed.name), name ? name : "");
    feed.autoName = autoName;
    return true;
}

int16_t RssCatalog::findFeedIndex(uint32_t id) const {
    for (size_t i = 0; i < feedCount_; ++i) {
        if (feeds_[i].id == id) return static_cast<int16_t>(i);
    }
    return -1;
}

const Feed* RssCatalog::findFeed(uint32_t id) const {
    const int16_t index = findFeedIndex(id);
    return index >= 0 ? &feeds_[index] : nullptr;
}

size_t RssCatalog::feedCountForCategory(int16_t categoryIndex) const {
    size_t count = 0;
    for (size_t i = 0; i < feedCount_; ++i) {
        if (feeds_[i].categoryIndex == categoryIndex) ++count;
    }
    return count;
}

const char* RssCatalog::categoryLabel(int16_t categoryIndex) const {
    if (categoryIndex == kUncategorised) return kUncategorisedLabel;
    if (categoryIndex >= 0 && static_cast<size_t>(categoryIndex) < categoryCount_) {
        return categories_[categoryIndex].name;
    }
    return kUncategorisedLabel;
}

bool RssCatalog::setNextFeedId(uint32_t nextId) {
    if (nextId == 0) return false;
    for (size_t i = 0; i < feedCount_; ++i) {
        if (feeds_[i].id >= nextId) return false;
    }
    nextFeedId_ = nextId;
    return true;
}

}  // namespace rss_reader
}  // namespace cardputer_os
