#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "FeedParser.h"

using namespace cardputer_os::rss_reader;

namespace {

std::string readFixture(const char* name) {
    const std::string path = std::string("tests/fixtures/rss_reader/") + name;
    std::ifstream input(path, std::ios::binary);
    assert(input.good());
    return std::string(std::istreambuf_iterator<char>(input),
                       std::istreambuf_iterator<char>());
}

void parseFixture(const char* name,
                  uint32_t feedId,
                  ParsedFeed& feed,
                  FeedParseError& error) {
    const std::string data = readFixture(name);
    assert(parseRssAtomFeed(data.data(), data.size(), feedId, feed, error));
    assert(error == FeedParseError::None);
}

void testRss20AndCdata() {
    ParsedFeed feed;
    FeedParseError error = FeedParseError::None;
    parseFixture("rss20.xml", 10, feed, error);
    assert(feed.format == FeedFormat::Rss20);
    assert(std::strcmp(feed.title, "Example & News") == 0);
    assert(std::strcmp(feed.description, "Fresh technology and law news.") == 0);
    assert(feed.articleCount == 2);

    assert(std::strcmp(feed.articles[0].guid, "urn:example:first") == 0);
    assert(std::strcmp(feed.articles[0].title, "First & Article") == 0);
    assert(std::strcmp(feed.articles[0].link, "https://example.com/first") == 0);
    assert(std::strstr(feed.articles[0].published, "27 Nov 2026") != nullptr);
    assert(std::strcmp(feed.articles[0].text,
                       "First paragraph.\n\nSecond paragraph with & entities.") == 0);
    assert(feed.articles[0].id != 0);

    assert(std::strcmp(feed.articles[1].title, "Second Article") == 0);
    assert(std::strstr(feed.articles[1].text, "Embedded content.") != nullptr);
    assert(std::strstr(feed.articles[1].text, "One") != nullptr);
    assert(std::strstr(feed.articles[1].text, "Two") != nullptr);
    assert(std::strcmp(feed.articles[1].published, "2026-11-26T09:00:00Z") == 0);
}

void testAtom10AndXhtml() {
    ParsedFeed feed;
    FeedParseError error = FeedParseError::None;
    parseFixture("atom10.xml", 22, feed, error);
    assert(feed.format == FeedFormat::Atom10);
    assert(std::strcmp(feed.title, "Atom Example") == 0);
    assert(std::strcmp(feed.description, "An <Atom> feed") == 0);
    assert(feed.articleCount == 2);

    assert(std::strcmp(feed.articles[0].title, "Atom First") == 0);
    assert(std::strcmp(feed.articles[0].link,
                       "https://example.org/first?a=1&b=2") == 0);
    assert(std::strcmp(feed.articles[0].guid, "tag:example.org,2026:first") == 0);
    assert(std::strstr(feed.articles[0].text, "Summary with 'entity'.") != nullptr);

    assert(std::strcmp(feed.articles[1].title, "Atom Second") == 0);
    assert(std::strstr(feed.articles[1].text, "Nested XHTML content.") != nullptr);
    assert(std::strstr(feed.articles[1].text, "Second paragraph.") != nullptr);
    assert(std::strcmp(feed.articles[1].link, "https://example.org/second") == 0);
}

void testEntitiesAndMalformedFields() {
    ParsedFeed feed;
    FeedParseError error = FeedParseError::None;
    parseFixture("entities.xml", 3, feed, error);
    assert(feed.articleCount == 1);
    assert(std::strcmp(feed.articles[0].title, "A & B - C") == 0);
    assert(std::strcmp(feed.articles[0].text, "A B\n\nC&D") == 0);

    parseFixture("malformed.xml", 4, feed, error);
    assert(feed.articleCount == 1);
    assert(std::strcmp(feed.articles[0].title, "Recovered item") == 0);
    assert(std::strcmp(feed.articles[0].link, "https://example.net/recovered") == 0);
}

void testDuplicateArticleAndStableIds() {
    const char* xml =
        "<rss version='2.0'><channel><title>D</title>"
        "<item><title>One</title><link>https://example.com/one</link>"
        "<guid>same-guid</guid><description>1</description></item>"
        "<item><title>One duplicate</title><link>https://example.com/one-copy</link>"
        "<guid>same-guid</guid><description>2</description></item>"
        "</channel></rss>";
    ParsedFeed feed;
    FeedParseError error = FeedParseError::None;
    assert(parseRssAtomFeed(xml, std::strlen(xml), 7, feed, error));
    assert(feed.articleCount == 1);

    const uint64_t first = stableArticleId(7, "same-guid", nullptr, "One", nullptr);
    const uint64_t again = stableArticleId(7, "same-guid", "different", "Two", "date");
    const uint64_t otherFeed = stableArticleId(8, "same-guid", nullptr, "One", nullptr);
    assert(first == again);
    assert(first != otherFeed);

    const uint64_t linkId = stableArticleId(7, "", "https://example.com/one", "One", "");
    const uint64_t fallbackId = stableArticleId(7, "", "", "One", "Today");
    assert(linkId != 0 && fallbackId != 0 && linkId != fallbackId);
}

void testErrorsOversizeAndUnsupported() {
    ParsedFeed feed;
    FeedParseError error = FeedParseError::None;
    assert(!parseRssAtomFeed(nullptr, 0, 1, feed, error));
    assert(error == FeedParseError::Empty);

    const char* html = "<html><body>not a feed</body></html>";
    assert(!parseRssAtomFeed(html, std::strlen(html), 1, feed, error));
    assert(error == FeedParseError::Unsupported);

    std::vector<char> oversized(kRssMaxResponseBytes + 1, 'x');
    assert(!parseRssAtomFeed(oversized.data(), oversized.size(), 1, feed, error));
    assert(error == FeedParseError::TooLarge);

    const char* malformed = "<rss version='2.0'><channel><title>No close</title>";
    assert(!parseRssAtomFeed(malformed, std::strlen(malformed), 1, feed, error));
    assert(error == FeedParseError::Malformed);
}

void testHtmlConversionBoundsAndParagraphs() {
    const char* html =
        "<h1>Heading</h1><p>First   paragraph &amp; text.</p>"
        "<p>Second<br>line.</p><script>ignored()</script>";
    char text[256] = {0};
    assert(htmlToPlainText(html, std::strlen(html), text, sizeof(text)));
    assert(std::strcmp(text, "Heading\n\nFirst paragraph & text.\n\nSecond\nline.") == 0);

    char tiny[12] = {0};
    assert(htmlToPlainText("<p>This is a long paragraph.</p>", 32,
                           tiny, sizeof(tiny)));
    assert(std::strlen(tiny) < sizeof(tiny));
    assert(std::strcmp(tiny + std::strlen(tiny) - 3, "...") == 0);
}

}  // namespace

int main() {
    testRss20AndCdata();
    testAtom10AndXhtml();
    testEntitiesAndMalformedFields();
    testDuplicateArticleAndStableIds();
    testErrorsOversizeAndUnsupported();
    testHtmlConversionBoundsAndParagraphs();
    std::printf("RSS/Atom feed parser C++ host tests passed!\n");
    return 0;
}
