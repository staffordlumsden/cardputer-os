#include "ArticleCache.h"

#include <ArduinoJson.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace cardputer_os {
namespace rss_reader {

constexpr uint32_t FeedCacheStore::kSchemaVersion;
constexpr const char* FeedCacheStore::kIndexPath;

namespace {

struct FeedCacheOwner {
    FeedCache* value = nullptr;
    ~FeedCacheOwner() { std::free(value); }
};

bool jsonString(JsonVariantConst value, const char*& out, bool required = false) {
    if (value.isNull()) return !required;
    if (!value.is<const char*>()) return false;
    out = value.as<const char*>();
    return out != nullptr;
}

void copyText(char* destination, size_t capacity, const char* source) {
    if (!destination || capacity == 0) return;
    if (!source) {
        destination[0] = '\0';
        return;
    }
    std::strncpy(destination, source, capacity - 1);
    destination[capacity - 1] = '\0';
}

bool parseSummary(JsonObjectConst object, ArticleSummary& out, bool requireFeed) {
    JsonVariantConst idValue = object["id"];
    if (!idValue.is<uint64_t>()) return false;
    const uint64_t id = idValue.as<uint64_t>();
    if (id == 0) return false;
    out.id = id;
    if (requireFeed) {
        JsonVariantConst feedValue = object["feed_id"];
        if (!feedValue.is<uint32_t>()) return false;
        out.feedId = feedValue.as<uint32_t>();
        if (out.feedId == 0) return false;
    }
    JsonVariantConst readValue = object["read"];
    out.read = readValue.is<bool>() ? readValue.as<bool>() : false;
    const char* text = nullptr;
    if (!jsonString(object["title"], text, true)) return false;
    copyText(out.title, sizeof(out.title), text);
    if (!jsonString(object["link"], text, true)) return false;
    copyText(out.link, sizeof(out.link), text);
    if (!jsonString(object["published"], text)) return false;
    copyText(out.published, sizeof(out.published), text ? text : "");
    return true;
}

bool duplicateSummary(const ArticleSummary* summaries, size_t count, uint64_t id) {
    for (size_t i = 0; i < count; ++i) {
        if (summaries[i].id == id) return true;
    }
    return false;
}

}  // namespace

StoreError FeedCacheStore::ensureReady() {
    if (filesystem_.isUsbOwned()) return StoreError::UsbOwned;
    if (!filesystem_.isMounted() && (!filesystem_.tryMount() || !filesystem_.isMounted())) {
        return filesystem_.isUsbOwned() ? StoreError::UsbOwned : StoreError::NoSdCard;
    }
    return filesystem_.ensureAppDataDir() ? StoreError::Ok : StoreError::WriteFailed;
}

void FeedCacheStore::feedPaths(uint32_t feedId,
                               char* target,
                               size_t targetCapacity,
                               char* temp,
                               size_t tempCapacity,
                               char* backup,
                               size_t backupCapacity) const {
    if (target && targetCapacity) {
        std::snprintf(target, targetCapacity, "/data/rss-reader/feed-%lu.json",
                      static_cast<unsigned long>(feedId));
    }
    if (temp && tempCapacity) {
        std::snprintf(temp, tempCapacity, "/data/rss-reader/feed-%lu.json.tmp",
                      static_cast<unsigned long>(feedId));
    }
    if (backup && backupCapacity) {
        std::snprintf(backup, backupCapacity, "/data/rss-reader/feed-%lu.json.bak",
                      static_cast<unsigned long>(feedId));
    }
}

StoreError FeedCacheStore::replaceFile(const char* targetPath,
                                        const char* tempPath,
                                        const char* backupPath,
                                        const char* data,
                                        size_t length) {
    if (length > kRssMaxFeedCacheBytes) return StoreError::TooLarge;
    char* verify = static_cast<char*>(std::malloc(length + 1));
    if (!verify) return StoreError::Memory;

    StoreError result = StoreError::Ok;
    if (filesystem_.exists(tempPath) && !filesystem_.remove(tempPath)) {
        result = StoreError::WriteFailed;
    } else if (!filesystem_.writeFile(tempPath, data, length)) {
        filesystem_.remove(tempPath);
        result = StoreError::WriteFailed;
    } else {
        size_t verified = 0;
        bool tooLarge = false;
        if (!filesystem_.readFile(tempPath, verify, length,
                                  verified, tooLarge) ||
            tooLarge || verified != length ||
            (length > 0 && std::memcmp(verify, data, length) != 0)) {
            filesystem_.remove(tempPath);
            result = StoreError::VerifyFailed;
        } else {
            const bool existed = filesystem_.exists(targetPath);
            if (existed) {
                if (filesystem_.exists(backupPath) && !filesystem_.remove(backupPath)) {
                    filesystem_.remove(tempPath);
                    result = StoreError::ReplaceFailed;
                } else if (!filesystem_.rename(targetPath, backupPath)) {
                    filesystem_.remove(tempPath);
                    result = StoreError::ReplaceFailed;
                } else if (!filesystem_.rename(tempPath, targetPath)) {
                    filesystem_.rename(backupPath, targetPath);
                    filesystem_.remove(tempPath);
                    result = StoreError::ReplaceFailed;
                } else {
                    filesystem_.remove(backupPath);
                }
            } else if (!filesystem_.rename(tempPath, targetPath)) {
                filesystem_.remove(tempPath);
                result = StoreError::ReplaceFailed;
            }
        }
    }
    std::free(verify);
    return result;
}

StoreError FeedCacheStore::loadFeed(uint32_t feedId, FeedCache& out) {
    const StoreError ready = ensureReady();
    if (ready != StoreError::Ok) return ready;
    char path[80] = {0};
    char temp[80] = {0};
    char backup[80] = {0};
    feedPaths(feedId, path, sizeof(path), temp, sizeof(temp), backup, sizeof(backup));
    if (!filesystem_.exists(path)) {
        if (filesystem_.exists(backup)) {
            if (!filesystem_.rename(backup, path)) return StoreError::ReadFailed;
        } else if (filesystem_.exists(temp)) {
            if (!filesystem_.rename(temp, path)) return StoreError::ReadFailed;
        }
    }
    if (!filesystem_.exists(path)) return StoreError::NotFound;

    size_t capacity = kRssMaxFeedCacheBytes;
    size_t fileSize = 0;
    if (filesystem_.fileSize(path, fileSize)) capacity = fileSize;
    if (capacity > kRssMaxFeedCacheBytes) return StoreError::TooLarge;
    char* buffer = static_cast<char*>(std::malloc(capacity + 1));
    if (!buffer) return StoreError::Memory;
    size_t bytesRead = 0;
    bool tooLarge = false;
    const bool readOk = filesystem_.readFile(path, buffer, capacity,
                                             bytesRead, tooLarge);
    if (!readOk) {
        std::free(buffer);
        return tooLarge ? StoreError::TooLarge : StoreError::ReadFailed;
    }
    JsonDocument document;
    const DeserializationError parseError = deserializeJson(document, buffer, bytesRead);
    std::free(buffer);
    if (parseError) return parseError == DeserializationError::NoMemory
                               ? StoreError::Memory : StoreError::InvalidData;

    JsonObjectConst root = document.as<JsonObjectConst>();
    JsonVariantConst schema = root["schema_version"];
    JsonVariantConst feedValue = root["feed_id"];
    JsonArrayConst articles = root["articles"].as<JsonArrayConst>();
    if (root.isNull() || !schema.is<uint32_t>() ||
        schema.as<uint32_t>() != kSchemaVersion || !feedValue.is<uint32_t>() ||
        feedValue.as<uint32_t>() != feedId || articles.isNull() ||
        articles.size() > kRssArticlesPerFeed) {
        return StoreError::InvalidData;
    }

    FeedCacheOwner parsedOwner;
    parsedOwner.value = static_cast<FeedCache*>(std::malloc(sizeof(FeedCache)));
    if (!parsedOwner.value) return StoreError::Memory;
    FeedCache& parsed = *parsedOwner.value;
    std::memset(&parsed, 0, sizeof(parsed));
    parsed.feedId = feedId;
    const char* text = nullptr;
    if (!jsonString(root["feed_title"], text)) return StoreError::InvalidData;
    copyText(parsed.feedTitle, sizeof(parsed.feedTitle), text ? text : "");
    if (!jsonString(root["feed_description"], text)) return StoreError::InvalidData;
    copyText(parsed.feedDescription, sizeof(parsed.feedDescription), text ? text : "");

    for (JsonVariantConst item : articles) {
        JsonObjectConst object = item.as<JsonObjectConst>();
        if (object.isNull()) return StoreError::InvalidData;
        CachedArticle article;
        if (!parseSummary(object, article.summary, false)) return StoreError::InvalidData;
        article.summary.feedId = feedId;
        if (!jsonString(object["guid"], text)) return StoreError::InvalidData;
        copyText(article.guid, sizeof(article.guid), text ? text : "");
        if (!jsonString(object["text"], text, true)) return StoreError::InvalidData;
        copyText(article.text, sizeof(article.text), text);
        bool duplicate = false;
        for (size_t i = 0; i < parsed.articleCount; ++i) {
            if (parsed.articles[i].summary.id == article.summary.id) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) continue;
        if (parsed.articleCount >= kRssArticlesPerFeed) break;
        parsed.articles[parsed.articleCount++] = article;
    }
    out = parsed;
    return StoreError::Ok;
}

StoreError FeedCacheStore::saveFeed(const FeedCache& cache) {
    const StoreError ready = ensureReady();
    if (ready != StoreError::Ok) return ready;
    JsonDocument document;
    document["schema_version"] = kSchemaVersion;
    document["feed_id"] = cache.feedId;
    document["feed_title"] = cache.feedTitle;
    document["feed_description"] = cache.feedDescription;
    JsonArray articles = document["articles"].to<JsonArray>();
    for (size_t i = 0; i < cache.articleCount && i < kRssArticlesPerFeed; ++i) {
        const CachedArticle& article = cache.articles[i];
        JsonObject item = articles.add<JsonObject>();
        item["id"] = article.summary.id;
        item["guid"] = article.guid;
        item["title"] = article.summary.title;
        item["link"] = article.summary.link;
        item["published"] = article.summary.published;
        item["text"] = article.text;
        item["read"] = article.summary.read;
    }
    if (document.overflowed()) return StoreError::Memory;
    const size_t required = measureJson(document);
    if (required > kRssMaxFeedCacheBytes) return StoreError::TooLarge;
    char* buffer = static_cast<char*>(std::malloc(required + 1));
    if (!buffer) return StoreError::Memory;
    const size_t written = serializeJson(document, buffer, required + 1);
    if (written != required) {
        std::free(buffer);
        return StoreError::TooLarge;
    }
    document.clear();  // Output bytes are complete; release JSON before readback.
    char path[80] = {0};
    char temp[80] = {0};
    char backup[80] = {0};
    feedPaths(cache.feedId, path, sizeof(path), temp, sizeof(temp), backup, sizeof(backup));
    const StoreError result = replaceFile(path, temp, backup, buffer, written);
    std::free(buffer);
    return result;
}

StoreError FeedCacheStore::mergeAndSave(uint32_t feedId,
                                        const ParsedFeed& parsed,
                                        FeedCache& merged,
                                        StoreError& writeError) {
    writeError = mergeFeed(feedId, parsed, merged);
    if (writeError == StoreError::Ok) writeError = saveFeed(merged);
    return writeError;
}

StoreError FeedCacheStore::mergeFeed(uint32_t feedId,
                                    const ParsedFeed& parsed,
                                    FeedCache& merged) {
    const StoreError oldResult = loadFeed(feedId, merged);
    // A failed old-cache read must not silently discard cached articles or
    // read state. Only an absent cache starts a new one.
    if (oldResult != StoreError::Ok && oldResult != StoreError::NotFound) return oldResult;
    if (oldResult == StoreError::NotFound) std::memset(&merged, 0, sizeof(merged));
    merged.feedId = feedId;
    if (parsed.title[0]) {
        copyText(merged.feedTitle, sizeof(merged.feedTitle), parsed.title);
    }
    if (parsed.description[0]) {
        copyText(merged.feedDescription, sizeof(merged.feedDescription), parsed.description);
    }

    // Insert newest entries at the front in reverse order. This retains the
    // old cache in place instead of holding a third full-size FeedCache.
    const size_t count = parsed.articleCount < kRssArticlesPerFeed
                             ? parsed.articleCount : kRssArticlesPerFeed;
    bool readStates[kRssArticlesPerFeed] = {};
    for (size_t i = 0; i < count; ++i) {
        for (size_t j = 0; j < merged.articleCount; ++j) {
            if (merged.articles[j].summary.id == parsed.articles[i].id) {
                readStates[i] = merged.articles[j].summary.read;
                break;
            }
        }
    }
    for (size_t i = count; i > 0; --i) {
        const ParsedArticle& fresh = parsed.articles[i - 1];
        for (size_t j = 0; j < merged.articleCount; ++j) {
            if (merged.articles[j].summary.id != fresh.id) continue;
            for (size_t k = j + 1; k < merged.articleCount; ++k) {
                merged.articles[k - 1] = merged.articles[k];
            }
            --merged.articleCount;
            break;
        }
        if (merged.articleCount < kRssArticlesPerFeed) ++merged.articleCount;
        for (size_t j = merged.articleCount - 1; j > 0; --j) {
            merged.articles[j] = merged.articles[j - 1];
        }
        CachedArticle& article = merged.articles[0];
        article.summary.id = fresh.id;
        article.summary.feedId = feedId;
        article.summary.read = readStates[i - 1];
        copyText(article.summary.title, sizeof(article.summary.title), fresh.title);
        copyText(article.summary.link, sizeof(article.summary.link), fresh.link);
        copyText(article.summary.published, sizeof(article.summary.published), fresh.published);
        copyText(article.guid, sizeof(article.guid), fresh.guid);
        copyText(article.text, sizeof(article.text), fresh.text);
    }
    return StoreError::Ok;
}

StoreError FeedCacheStore::loadIndex(ArticleSummary* out,
                                     size_t maxEntries,
                                     size_t& outCount) {
    outCount = 0;
    if (!out || maxEntries == 0) return StoreError::InvalidData;
    const StoreError ready = ensureReady();
    if (ready != StoreError::Ok) return ready;
    if (!filesystem_.exists(kIndexPath)) {
        const char* backup = "/data/rss-reader/articles.json.bak";
        const char* temp = "/data/rss-reader/articles.json.tmp";
        if (filesystem_.exists(backup)) {
            if (!filesystem_.rename(backup, kIndexPath)) return StoreError::ReadFailed;
        } else if (filesystem_.exists(temp)) {
            if (!filesystem_.rename(temp, kIndexPath)) return StoreError::ReadFailed;
        } else {
            return StoreError::NotFound;
        }
    }

    size_t capacity = kRssMaxFeedCacheBytes;
    size_t fileSize = 0;
    if (filesystem_.fileSize(kIndexPath, fileSize)) capacity = fileSize;
    if (capacity > kRssMaxFeedCacheBytes) return StoreError::TooLarge;
    char* buffer = static_cast<char*>(std::malloc(capacity + 1));
    if (!buffer) return StoreError::Memory;
    size_t bytesRead = 0;
    bool tooLarge = false;
    const bool readOk = filesystem_.readFile(kIndexPath, buffer, capacity,
                                             bytesRead, tooLarge);
    if (!readOk) {
        std::free(buffer);
        return tooLarge ? StoreError::TooLarge : StoreError::ReadFailed;
    }
    JsonDocument document;
    const DeserializationError parseError = deserializeJson(document, buffer, bytesRead);
    std::free(buffer);
    if (parseError) return parseError == DeserializationError::NoMemory
                               ? StoreError::Memory : StoreError::InvalidData;
    JsonObjectConst root = document.as<JsonObjectConst>();
    JsonVariantConst schema = root["schema_version"];
    JsonArrayConst articles = root["articles"].as<JsonArrayConst>();
    if (root.isNull() || !schema.is<uint32_t>() ||
        schema.as<uint32_t>() != kSchemaVersion || articles.isNull() ||
        articles.size() > kRssMaxIndexArticles) {
        return StoreError::InvalidData;
    }
    size_t count = 0;
    for (JsonVariantConst item : articles) {
        JsonObjectConst object = item.as<JsonObjectConst>();
        if (object.isNull()) return StoreError::InvalidData;
        ArticleSummary summary;
        if (!parseSummary(object, summary, true)) return StoreError::InvalidData;
        if (duplicateSummary(out, count, summary.id)) continue;
        if (count < maxEntries) out[count++] = summary;
    }
    outCount = count;
    return StoreError::Ok;
}

StoreError FeedCacheStore::saveIndex(const ArticleSummary* summaries, size_t count) {
    const StoreError ready = ensureReady();
    if (ready != StoreError::Ok) return ready;
    if (!summaries && count > 0) return StoreError::InvalidData;
    if (count > kRssMaxIndexArticles) return StoreError::TooLarge;
    JsonDocument document;
    document["schema_version"] = kSchemaVersion;
    JsonArray articles = document["articles"].to<JsonArray>();
    for (size_t i = 0; i < count; ++i) {
        const ArticleSummary& summary = summaries[i];
        JsonObject item = articles.add<JsonObject>();
        item["id"] = summary.id;
        item["feed_id"] = summary.feedId;
        item["title"] = summary.title;
        item["link"] = summary.link;
        item["published"] = summary.published;
        item["read"] = summary.read;
    }
    if (document.overflowed()) return StoreError::Memory;
    const size_t required = measureJson(document);
    if (required > kRssMaxFeedCacheBytes) return StoreError::TooLarge;
    char* buffer = static_cast<char*>(std::malloc(required + 1));
    if (!buffer) return StoreError::Memory;
    const size_t written = serializeJson(document, buffer, required + 1);
    if (written != required) {
        std::free(buffer);
        return StoreError::TooLarge;
    }
    document.clear();
    const StoreError result = replaceFile(kIndexPath,
                                          "/data/rss-reader/articles.json.tmp",
                                          "/data/rss-reader/articles.json.bak",
                                          buffer, written);
    std::free(buffer);
    return result;
}

StoreError FeedCacheStore::loadArticle(uint32_t feedId,
                                       uint64_t articleId,
                                       CachedArticle& out) {
    FeedCacheOwner cacheOwner;
    cacheOwner.value = static_cast<FeedCache*>(std::malloc(sizeof(FeedCache)));
    if (!cacheOwner.value) return StoreError::Memory;
    FeedCache& cache = *cacheOwner.value;
    std::memset(&cache, 0, sizeof(cache));
    const StoreError result = loadFeed(feedId, cache);
    if (result != StoreError::Ok) return result;
    for (size_t i = 0; i < cache.articleCount; ++i) {
        if (cache.articles[i].summary.id == articleId) {
            out = cache.articles[i];
            return StoreError::Ok;
        }
    }
    return StoreError::NotFound;
}

StoreError FeedCacheStore::markRead(uint32_t feedId,
                                    uint64_t articleId,
                                    bool read) {
    FeedCacheOwner cacheOwner;
    cacheOwner.value = static_cast<FeedCache*>(std::malloc(sizeof(FeedCache)));
    if (!cacheOwner.value) return StoreError::Memory;
    FeedCache& cache = *cacheOwner.value;
    std::memset(&cache, 0, sizeof(cache));
    const StoreError loadResult = loadFeed(feedId, cache);
    if (loadResult != StoreError::Ok) return loadResult;
    for (size_t i = 0; i < cache.articleCount; ++i) {
        if (cache.articles[i].summary.id == articleId) {
            cache.articles[i].summary.read = read;
            return saveFeed(cache);
        }
    }
    return StoreError::NotFound;
}

}  // namespace rss_reader
}  // namespace cardputer_os
