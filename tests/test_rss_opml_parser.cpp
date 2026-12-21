#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "OpmlParser.h"

using namespace cardputer_os::rss_reader;

namespace {

void testNestedOpmlAndHtmlUrl() {
    const char* xml =
        "<?xml version=\"1.0\"?><opml version=\"2.0\"><head><title>Feeds</title></head>"
        "<body>"
        "<outline text=\"News\">"
        "<outline title=\"World\">"
        "<outline type=\"rss\" text=\"Feed &amp; Stuff\" "
        "xmlUrl=\"https://example.com/rss?x=1&amp;y=2\" "
        "htmlUrl=\"https://example.com/story\"/>"
        "<outline text=\"Website only\" htmlUrl=\"https://example.com\"/>"
        "</outline></outline>"
        "<outline text=\"Technology\"><outline type=\"rss\" title=\"Tech Feed\" "
        "xmlUrl=\"https://tech.example/atom.xml\"/></outline>"
        "</body></opml>";

    RssCatalog catalog;
    OpmlImportData data;
    OpmlParseError error = OpmlParseError::None;
    assert(parseOpml(xml, std::strlen(xml), catalog, data, error));
    assert(error == OpmlParseError::None);
    assert(data.feedOutlineCount == 2);
    assert(data.subscriptionCount == 2);
    assert(data.groupCount == 2);
    assert(data.invalidCount == 0);
    assert(std::strcmp(data.groups[0], "World") == 0);
    assert(std::strcmp(data.groups[1], "Technology") == 0);
    assert(std::strcmp(data.subscriptions[0].title, "Feed & Stuff") == 0);
    assert(std::strcmp(data.subscriptions[0].url,
                       "https://example.com/rss?x=1&y=2") == 0);
    assert(std::strcmp(data.subscriptions[0].groupName, "World") == 0);
}

void testDuplicatesInvalidAndExisting() {
    RssCatalog catalog;
    ConfigError configError = ConfigError::None;
    assert(catalog.addFeed("https://existing.example/feed", "EXISTING",
                           RssCatalog::kUncategorised, configError, nullptr));

    const char* xml =
        "<opml version=\"1.0\"><body>"
        "<outline text=\"Imported\">"
        "<outline text=\"Existing\" xmlUrl=\"HTTPS://EXISTING.EXAMPLE:443/feed#x\"/>"
        "<outline text=\"One\" xmlUrl=\"https://new.example/feed\"/>"
        "<outline text=\"One again\" xmlUrl=\"https://new.example/feed\"/>"
        "<outline text=\"Bad\" xmlUrl=\"ftp://bad.example/feed\"/>"
        "</outline></body></opml>";
    OpmlImportData data;
    OpmlParseError error = OpmlParseError::None;
    assert(parseOpml(xml, std::strlen(xml), catalog, data, error));
    assert(data.feedOutlineCount == 4);
    assert(data.subscriptionCount == 1);
    assert(data.duplicateCount == 2);
    assert(data.invalidCount == 1);
    assert(std::strcmp(data.subscriptions[0].url,
                       "https://new.example/feed") == 0);
    assert(std::strcmp(data.subscriptions[0].groupName, "Imported") == 0);
}

void testTextFallbackTruncationAndCapacity() {
    RssCatalog catalog;
    ConfigError configError = ConfigError::None;
    for (size_t i = 0; i < RssCatalog::kMaxFeeds - 1; ++i) {
        char url[96] = {0};
        std::snprintf(url, sizeof(url), "https://existing%u.example/feed",
                      static_cast<unsigned>(i));
        assert(catalog.addFeed(url, "", RssCatalog::kUncategorised,
                               configError, nullptr));
    }

    const char* xml =
        "<opml version=\"2.0\"><body><outline text=\"Capacity\">"
        "<outline text=\"First\" xmlUrl=\"https://first.example/feed\"/>"
        "<outline text=\"Second\" xmlUrl=\"https://second.example/feed\"/>"
        "</outline></body></opml>";
    OpmlImportData data;
    OpmlParseError error = OpmlParseError::None;
    assert(parseOpml(xml, std::strlen(xml), catalog, data, error));
    assert(data.subscriptionCount == 1);
    assert(data.capacitySkippedCount == 1);
    assert(std::strcmp(data.subscriptions[0].title, "First") == 0);
}

void testBundledCuratedFeedsSample() {
    std::FILE* file = std::fopen("apps/rss-reader/curated_feeds.opml", "rb");
    assert(file != nullptr);
    assert(std::fseek(file, 0, SEEK_END) == 0);
    const long size = std::ftell(file);
    assert(size > 0 && static_cast<size_t>(size) <= kOpmlMaxFileBytes);
    assert(std::fseek(file, 0, SEEK_SET) == 0);
    char* text = static_cast<char*>(std::malloc(static_cast<size_t>(size) + 1));
    assert(text != nullptr);
    const size_t read = std::fread(text, 1, static_cast<size_t>(size), file);
    std::fclose(file);
    assert(read == static_cast<size_t>(size));
    text[read] = '\0';

    RssCatalog catalog;
    OpmlImportData data;
    OpmlParseError error = OpmlParseError::None;
    const bool parsed = parseOpml(text, read, catalog, data, error);
    std::free(text);
    assert(parsed);
    assert(error == OpmlParseError::None);
    assert(data.feedOutlineCount == 34);
    assert(data.subscriptionCount == 32);
    assert(data.groupCount == 7);
    assert(data.duplicateCount == 0);
    assert(data.invalidCount == 0);
    assert(data.capacitySkippedCount == 2);
}

void testMissingTitleUsesAutomaticHostName() {
    const char* xml =
        "<opml version=\"2.0\"><body><outline text=\"Group\">"
        "<outline xmlUrl=\"https://www.example.com/feed.xml\"/>"
        "</outline></body></opml>";
    RssCatalog catalog;
    OpmlImportData data;
    OpmlParseError error = OpmlParseError::None;
    assert(parseOpml(xml, std::strlen(xml), catalog, data, error));
    assert(data.subscriptionCount == 1);
    assert(data.subscriptions[0].autoTitle);
    assert(std::strcmp(data.subscriptions[0].title, "example.com") == 0);
}

void testMalformedAndUnsupportedFiles() {
    RssCatalog catalog;
    OpmlImportData data;
    OpmlParseError error = OpmlParseError::None;

    const char* malformed =
        "<opml version=\"2.0\"><body><outline text=\"Open\"></body></opml>";
    assert(!parseOpml(malformed, std::strlen(malformed), catalog, data, error));
    assert(error == OpmlParseError::Malformed);

    const char* mismatched =
        "<opml version=\"2.0\"><body><group></body></group></opml>";
    assert(!parseOpml(mismatched, std::strlen(mismatched), catalog, data, error));
    assert(error == OpmlParseError::Malformed);

    const char* unsupported = "<opml version=\"3.0\"><body/></opml>";
    assert(!parseOpml(unsupported, std::strlen(unsupported), catalog, data, error));
    assert(error == OpmlParseError::Unsupported);

    const char* noFeeds =
        "<opml version=\"2.0\"><body><outline text=\"No feeds\"/></body></opml>";
    assert(!parseOpml(noFeeds, std::strlen(noFeeds), catalog, data, error));
    assert(error == OpmlParseError::NoFeedOutlines);

    const char* empty = "";
    assert(!parseOpml(empty, 0, catalog, data, error));
    assert(error == OpmlParseError::Empty);

    assert(!parseOpml(noFeeds, kOpmlMaxFileBytes + 1, catalog, data, error));
    assert(error == OpmlParseError::TooLarge);
}

}  // namespace

int main() {
    testNestedOpmlAndHtmlUrl();
    testDuplicatesInvalidAndExisting();
    testTextFallbackTruncationAndCapacity();
    testBundledCuratedFeedsSample();
    testMissingTitleUsesAutomaticHostName();
    testMalformedAndUnsupportedFiles();
    std::printf("RSS Reader OPML parser C++ host tests passed!\n");
    return 0;
}
