#include <cassert>
#include <cstdio>
#include <cstring>

#include "RssCatalog.h"

using namespace cardputer_os::rss_reader;

namespace {

void testUrlValidationAndNormalisation() {
    char output[kRssMaxUrl + 1] = {0};
    ConfigError error = ConfigError::None;

    assert(normalizeFeedUrl("HTTP://Example.COM:80/feed.xml#fragment",
                            output, sizeof(output), error));
    assert(error == ConfigError::None);
    assert(std::strcmp(output, "http://example.com/feed.xml") == 0);

    assert(normalizeFeedUrl("https://Example.com:443/",
                            output, sizeof(output), error));
    assert(std::strcmp(output, "https://example.com") == 0);

    assert(normalizeFeedUrl(" https://example.com/feed?q=1#top ",
                            output, sizeof(output), error));
    assert(std::strcmp(output, "https://example.com/feed?q=1") == 0);

    assert(!normalizeFeedUrl("ftp://example.com/feed", output, sizeof(output), error));
    assert(error == ConfigError::InvalidUrl);
    assert(!normalizeFeedUrl("https:///missing-host", output, sizeof(output), error));
    assert(error == ConfigError::InvalidUrl);
    assert(!normalizeFeedUrl("https://example.com:99999/feed",
                             output, sizeof(output), error));
    assert(error == ConfigError::InvalidUrl);
    assert(!normalizeFeedUrl("https://bad host/feed", output, sizeof(output), error));
    assert(error == ConfigError::InvalidUrl);
    assert(!normalizeFeedUrl("https://example.com:/feed", output, sizeof(output), error));
    assert(error == ConfigError::InvalidUrl);
    assert(!normalizeFeedUrl("https://-/feed", output, sizeof(output), error));
    assert(error == ConfigError::InvalidUrl);
    assert(!normalizeFeedUrl("", output, sizeof(output), error));
    assert(error == ConfigError::EmptyUrl);

    char name[kRssMaxFeedName + 1] = {0};
    defaultFeedName("https://www.example.com:8443/feed.xml", name, sizeof(name));
    assert(std::strcmp(name, "example.com") == 0);
}

void testCategoryManagementAndLimit() {
    RssCatalog catalog;
    ConfigError error = ConfigError::None;
    assert(catalog.createCategory("TECHNOLOGY", error));
    assert(catalog.createCategory("NEWS", error));
    assert(catalog.createCategory("LONG READS", error));
    assert(catalog.createCategory("SCIENCE", error));
    assert(catalog.createCategory("PODCASTS", error));
    assert(!catalog.createCategory("SIXTH", error));
    assert(error == ConfigError::CategoryLimit);
    assert(!catalog.createCategory("technology", error));
    assert(error == ConfigError::CategoryLimit);

    assert(catalog.renameCategory(0, "SCIENCE / TECH", error));
    assert(!catalog.renameCategory(1, "science / tech", error));
    assert(error == ConfigError::DuplicateCategoryName);
    assert(catalog.renameCategory(1, "GENERAL NEWS", error));
    assert(std::strcmp(catalog.category(1).name, "GENERAL NEWS") == 0);
}

void testFeedLifecycleAndDuplicateNormalisation() {
    RssCatalog catalog;
    ConfigError error = ConfigError::None;
    assert(catalog.createCategory("TECHNOLOGY", error));
    assert(catalog.createCategory("NEWS", error));

    uint32_t firstId = 0;
    assert(catalog.addFeed("HTTP://Example.COM:80/feed.xml", "",
                           0, error, &firstId));
    assert(firstId == 1);
    assert(std::strcmp(catalog.feed(0).name, "example.com") == 0);
    assert(std::strcmp(catalog.feed(0).normalizedUrl, "http://example.com/feed.xml") == 0);

    const uint32_t stableId = catalog.feed(0).id;
    assert(!catalog.addFeed("http://EXAMPLE.com/feed.xml#again", "DUPLICATE",
                            1, error, nullptr));
    assert(error == ConfigError::DuplicateUrl);

    assert(catalog.addFeed("https://news.example.com/rss", "DAILY NEWS",
                           1, error, nullptr));
    assert(catalog.feedCount() == 2);

    assert(catalog.updateFeed(stableId, "https://example.com/new-feed",
                              "CORE UPDATES", 1, error));
    assert(catalog.feed(0).id == stableId);
    assert(std::strcmp(catalog.feed(0).name, "CORE UPDATES") == 0);
    assert(std::strcmp(catalog.feed(0).normalizedUrl,
                       "https://example.com/new-feed") == 0);
    assert(catalog.feed(0).categoryIndex == 1);

    // Keeping the same normalised URL on the same record is allowed.
    assert(catalog.updateFeed(stableId, "HTTPS://EXAMPLE.COM/new-feed#same",
                              "CORE UPDATES", 1, error));
    assert(!catalog.updateFeed(stableId, "https://news.example.com/rss",
                               "CORE UPDATES", 1, error));
    assert(error == ConfigError::DuplicateUrl);

    assert(catalog.removeFeed(stableId));
    assert(catalog.feedCount() == 1);
    assert(!catalog.removeFeed(stableId));
}

void testCategoryDeletionPreservesFeeds() {
    RssCatalog catalog;
    ConfigError error = ConfigError::None;
    assert(catalog.createCategory("TECHNOLOGY", error));
    assert(catalog.createCategory("NEWS", error));
    assert(catalog.createCategory("LONG READS", error));

    assert(catalog.addFeed("https://tech.example/feed", "TECH",
                           0, error, nullptr));
    assert(catalog.addFeed("https://news.example/feed", "NEWS",
                           1, error, nullptr));
    assert(catalog.addFeed("https://long.example/feed", "LONG",
                           1, error, nullptr));
    assert(catalog.addFeed("https://other.example/feed", "OTHER",
                           2, error, nullptr));

    size_t moved = 0;
    assert(catalog.deleteCategory(1, moved, error));
    assert(moved == 2);
    assert(catalog.feedCount() == 4);
    assert(catalog.feed(0).categoryIndex == 0);
    assert(catalog.feed(1).categoryIndex == RssCatalog::kUncategorised);
    assert(catalog.feed(2).categoryIndex == RssCatalog::kUncategorised);
    assert(catalog.feed(3).categoryIndex == 1);
    assert(catalog.categoryCount() == 2);
    assert(std::strcmp(catalog.category(1).name, "LONG READS") == 0);
    assert(catalog.feedCountForCategory(RssCatalog::kUncategorised) == 2);
}

void testAutomaticAndExplicitFeedNames() {
    RssCatalog catalog;
    ConfigError error = ConfigError::None;
    assert(catalog.createCategory("NEWS", error));
    uint32_t automaticId = 0;
    uint32_t explicitId = 0;
    assert(catalog.addFeed("https://automatic.example/feed", "", 0,
                           error, &automaticId));
    assert(catalog.addFeed("https://explicit.example/feed", "MY NAME", 0,
                           error, &explicitId));
    const Feed* automatic = catalog.findFeed(automaticId);
    const Feed* explicitFeed = catalog.findFeed(explicitId);
    assert(automatic && automatic->autoName);
    assert(explicitFeed && !explicitFeed->autoName);
    assert(catalog.setRetrievedTitle(automaticId, "RETRIEVED TITLE"));
    assert(std::strcmp(catalog.findFeed(automaticId)->name, "RETRIEVED TITLE") == 0);
    assert(!catalog.setRetrievedTitle(explicitId, "SHOULD NOT REPLACE"));
    assert(std::strcmp(catalog.findFeed(explicitId)->name, "MY NAME") == 0);
}

void testStableRestoreIds() {
    RssCatalog catalog;
    ConfigError error = ConfigError::None;
    assert(catalog.createCategory("NEWS", error));
    assert(catalog.restoreFeed(41, "https://one.example/feed", "ONE", -1, error));
    assert(catalog.restoreFeed(77, "https://two.example/feed", "TWO", 0, error));
    assert(catalog.nextFeedId() == 78);
    uint32_t id = 0;
    assert(catalog.addFeed("https://three.example/feed", "THREE", 0, error, &id));
    assert(id == 78);
    assert(catalog.findFeed(77) != nullptr);
    assert(catalog.findFeed(77)->categoryIndex == 0);
}

}  // namespace

int main() {
    testUrlValidationAndNormalisation();
    testCategoryManagementAndLimit();
    testFeedLifecycleAndDuplicateNormalisation();
    testCategoryDeletionPreservesFeeds();
    testAutomaticAndExplicitFeedNames();
    testStableRestoreIds();
    std::printf("RSS Reader catalog C++ host tests passed!\n");
    return 0;
}
