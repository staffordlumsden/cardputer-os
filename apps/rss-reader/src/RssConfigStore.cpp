#include "RssConfigStore.h"

#include <ArduinoJson.h>
#include <cstdlib>
#include <cstring>

namespace cardputer_os {
namespace rss_reader {

constexpr const char* RssConfigStore::kConfigPath;
constexpr const char* RssConfigStore::kTempPath;
constexpr const char* RssConfigStore::kBackupPath;
constexpr uint32_t RssConfigStore::kSchemaVersion;
constexpr size_t RssConfigStore::kMaxConfigBytes;

namespace {

RssCatalog sLoadedCatalog;

bool jsonString(JsonVariantConst value, const char*& out) {
    if (!value.is<const char*>()) return false;
    out = value.as<const char*>();
    return out != nullptr;
}

}  // namespace

const char* storeErrorMessage(StoreError error) {
    switch (error) {
        case StoreError::Ok: return "OK";
        case StoreError::NoSdCard: return "SD CARD NOT MOUNTED";
        case StoreError::UsbOwned: return "SD IN USE BY USB";
        case StoreError::Memory: return "LOW MEMORY";
        case StoreError::NotFound: return "CONFIGURATION NOT FOUND";
        case StoreError::InvalidData: return "CONFIGURATION INVALID";
        case StoreError::TooLarge: return "CONFIGURATION TOO LARGE";
        case StoreError::ReadFailed: return "CONFIGURATION READ FAILED";
        case StoreError::WriteFailed: return "CONFIGURATION WRITE FAILED";
        case StoreError::VerifyFailed: return "CONFIGURATION VERIFY FAILED";
        case StoreError::ReplaceFailed: return "CONFIGURATION REPLACE FAILED";
    }
    return "CONFIGURATION STORAGE ERROR";
}

StoreError RssConfigStore::ensureReady() {
    if (filesystem_.isUsbOwned()) return StoreError::UsbOwned;
    if (!filesystem_.isMounted()) {
        if (!filesystem_.tryMount() || !filesystem_.isMounted()) {
            return filesystem_.isUsbOwned() ? StoreError::UsbOwned : StoreError::NoSdCard;
        }
    }
    if (!filesystem_.ensureAppDataDir()) return StoreError::WriteFailed;
    return StoreError::Ok;
}

StoreError RssConfigStore::load(RssCatalog& outCatalog) {
    const StoreError ready = ensureReady();
    if (ready != StoreError::Ok) return ready;

    // Recover the small non-atomic FAT32 replacement window if power was lost
    // between directory renames. The candidate is still parsed and validated
    // below before it can reach the in-memory catalogue.
    if (!filesystem_.exists(kConfigPath)) {
        if (filesystem_.exists(kBackupPath)) {
            if (!filesystem_.rename(kBackupPath, kConfigPath)) {
                return StoreError::ReadFailed;
            }
        } else if (filesystem_.exists(kTempPath)) {
            if (!filesystem_.rename(kTempPath, kConfigPath)) {
                return StoreError::ReadFailed;
            }
        } else {
            return StoreError::NotFound;
        }
    }

    char* input = static_cast<char*>(std::malloc(kMaxConfigBytes + 1));
    if (!input) return StoreError::Memory;
    size_t bytesRead = 0;
    bool tooLarge = false;
    if (!filesystem_.readFile(kConfigPath, input, kMaxConfigBytes,
                              bytesRead, tooLarge)) {
        std::free(input);
        return tooLarge ? StoreError::TooLarge : StoreError::ReadFailed;
    }
    if (tooLarge || bytesRead > kMaxConfigBytes) {
        std::free(input);
        return StoreError::TooLarge;
    }

    JsonDocument document;
    const DeserializationError parseError =
        deserializeJson(document, input, bytesRead);
    std::free(input);
    if (parseError) return StoreError::InvalidData;

    JsonObjectConst root = document.as<JsonObjectConst>();
    if (root.isNull()) return StoreError::InvalidData;

    JsonVariantConst schema = root["schema_version"];
    if (!schema.is<uint32_t>() ||
        (schema.as<uint32_t>() != 1 && schema.as<uint32_t>() != kSchemaVersion)) {
        return StoreError::InvalidData;
    }
    const uint32_t schemaVersion = schema.as<uint32_t>();

    JsonVariantConst nextIdValue = root["next_feed_id"];
    if (!nextIdValue.is<uint32_t>() || nextIdValue.as<uint32_t>() == 0) {
        return StoreError::InvalidData;
    }

    JsonArrayConst categories = root["categories"].as<JsonArrayConst>();
    JsonArrayConst feeds = root["feeds"].as<JsonArrayConst>();
    if (categories.isNull() || feeds.isNull()) return StoreError::InvalidData;
    if (categories.size() > RssCatalog::kMaxCategories ||
        feeds.size() > RssCatalog::kMaxFeeds) {
        return StoreError::InvalidData;
    }

    sLoadedCatalog.clear();
    ConfigError configError = ConfigError::None;
    for (JsonVariantConst item : categories) {
        const char* name = nullptr;
        if (!jsonString(item, name) ||
            !sLoadedCatalog.createCategory(name, configError)) {
            return StoreError::InvalidData;
        }
    }

    for (JsonVariantConst item : feeds) {
        JsonObjectConst feed = item.as<JsonObjectConst>();
        if (feed.isNull()) return StoreError::InvalidData;

        JsonVariantConst idValue = feed["id"];
        JsonVariantConst urlValue = feed["url"];
        JsonVariantConst nameValue = feed["name"];
        JsonVariantConst categoryValue = feed["category"];
        if (!idValue.is<uint32_t>() || !categoryValue.is<int>()) {
            return StoreError::InvalidData;
        }
        const char* url = nullptr;
        const char* name = nullptr;
        if (!jsonString(urlValue, url) || !jsonString(nameValue, name)) {
            return StoreError::InvalidData;
        }
        const uint32_t id = idValue.as<uint32_t>();
        const int category = categoryValue.as<int>();
        if (id == 0 || category < static_cast<int>(RssCatalog::kUncategorised) ||
            category >= static_cast<int>(sLoadedCatalog.categoryCount())) {
            return StoreError::InvalidData;
        }
        bool autoName = false;
        if (schemaVersion >= 2 && !feed["auto_name"].isNull()) {
            if (!feed["auto_name"].is<bool>()) return StoreError::InvalidData;
            autoName = feed["auto_name"].as<bool>();
        }
        if (!sLoadedCatalog.restoreFeed(id, url, name,
                                        static_cast<int16_t>(category),
                                        configError, autoName)) {
            return StoreError::InvalidData;
        }
        if (schemaVersion == 1) {
            const Feed* restored = sLoadedCatalog.findFeed(id);
            char generatedName[kRssMaxFeedName + 1] = {0};
            if (restored) {
                defaultFeedName(restored->normalizedUrl, generatedName,
                                sizeof(generatedName));
                if (std::strcmp(restored->name, generatedName) == 0) {
                    sLoadedCatalog.restoreFeedName(id, name, true);
                }
            }
        }
    }

    if (!sLoadedCatalog.setNextFeedId(nextIdValue.as<uint32_t>())) {
        return StoreError::InvalidData;
    }

    outCatalog = sLoadedCatalog;
    return StoreError::Ok;
}

StoreError RssConfigStore::replaceFile(const char* data, size_t length) {
    if (filesystem_.exists(kTempPath) && !filesystem_.remove(kTempPath)) {
        return StoreError::WriteFailed;
    }
    if (!filesystem_.writeFile(kTempPath, data, length)) {
        filesystem_.remove(kTempPath);
        return StoreError::WriteFailed;
    }

    char* verify = static_cast<char*>(std::malloc(kMaxConfigBytes + 1));
    if (!verify) {
        filesystem_.remove(kTempPath);
        return StoreError::Memory;
    }
    size_t verifiedLength = 0;
    bool tooLarge = false;
    const bool verifyOk = filesystem_.readFile(kTempPath, verify, kMaxConfigBytes,
                                               verifiedLength, tooLarge);
    const bool contentMatches = verifyOk && !tooLarge && verifiedLength == length &&
                                (length == 0 || std::memcmp(verify, data, length) == 0);
    std::free(verify);
    if (!contentMatches) {
        filesystem_.remove(kTempPath);
        return StoreError::VerifyFailed;
    }

    const bool existed = filesystem_.exists(kConfigPath);
    if (existed) {
        if (filesystem_.exists(kBackupPath) && !filesystem_.remove(kBackupPath)) {
            filesystem_.remove(kTempPath);
            return StoreError::ReplaceFailed;
        }
        if (!filesystem_.rename(kConfigPath, kBackupPath)) {
            filesystem_.remove(kTempPath);
            return StoreError::ReplaceFailed;
        }
        if (!filesystem_.rename(kTempPath, kConfigPath)) {
            filesystem_.rename(kBackupPath, kConfigPath);
            filesystem_.remove(kTempPath);
            return StoreError::ReplaceFailed;
        }
        filesystem_.remove(kBackupPath);
    } else if (!filesystem_.rename(kTempPath, kConfigPath)) {
        filesystem_.remove(kTempPath);
        return StoreError::ReplaceFailed;
    }

    return StoreError::Ok;
}

StoreError RssConfigStore::save(const RssCatalog& catalog) {
    const StoreError ready = ensureReady();
    if (ready != StoreError::Ok) return ready;

    JsonDocument document;
    document["schema_version"] = kSchemaVersion;
    document["next_feed_id"] = catalog.nextFeedId();
    JsonArray categories = document["categories"].to<JsonArray>();
    for (size_t i = 0; i < catalog.categoryCount(); ++i) {
        categories.add(catalog.category(i).name);
    }
    JsonArray feeds = document["feeds"].to<JsonArray>();
    for (size_t i = 0; i < catalog.feedCount(); ++i) {
        const Feed& feed = catalog.feed(i);
        JsonObject item = feeds.add<JsonObject>();
        item["id"] = feed.id;
        item["url"] = feed.url;
        item["name"] = feed.name;
        item["category"] = feed.categoryIndex;
        item["auto_name"] = feed.autoName;
    }

    const size_t required = measureJson(document);
    if (required > kMaxConfigBytes) return StoreError::TooLarge;
    char* output = static_cast<char*>(std::malloc(kMaxConfigBytes + 1));
    if (!output) return StoreError::Memory;
    const size_t written = serializeJson(document, output, kMaxConfigBytes + 1);
    if (written != required) {
        std::free(output);
        return StoreError::TooLarge;
    }
    const StoreError result = replaceFile(output, written);
    std::free(output);
    return result;
}

}  // namespace rss_reader
}  // namespace cardputer_os
