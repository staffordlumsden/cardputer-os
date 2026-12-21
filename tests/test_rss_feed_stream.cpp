#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>

#include "FeedResponseDecoder.h"

using namespace cardputer_os::rss_reader;

static std::string fixture(const char* name) {
    std::ifstream file(std::string("tests/fixtures/rss_reader/") + name);
    assert(file.good());
    return std::string(std::istreambuf_iterator<char>(file), {});
}

static bool parse(const std::string& xml, ParsedFeed& feed, size_t block = 17) {
    FeedStreamParser parser(7, feed);
    for (size_t offset = 0; offset < xml.size(); offset += block) {
        if (!parser.consume(xml.data() + offset, std::min(block, xml.size() - offset))) return false;
    }
    return parser.finish();
}

static std::string largeFeed() {
    std::string xml = "<?xml version='1.0'?><rss version='2.0'><channel>"
                      "<title>Large &amp; chunked</title><description>Many stories</description>";
    for (size_t i = 0; i < 40; ++i) {
        xml += "<item><guid>id-" + std::to_string(i) + "</guid><title>Story " +
               std::to_string(i) + "</title><description><![CDATA[<p>Paragraph &amp; text.</p>";
        xml.append(12000, 'A');
        xml += "]]></description></item>";
    }
    return xml + "</channel></rss>";
}

static std::string chunkEncode(const std::string& body) {
    std::ostringstream wire;
    for (size_t offset = 0; offset < body.size(); offset += 257) {
        const size_t size = std::min<size_t>(257, body.size() - offset);
        wire << std::hex << size << ";test=1\r\n";
        wire.write(body.data() + offset, size);
        wire << "\r\n";
    }
    wire << "0\r\nX-Test: trailer\r\n\r\n";
    return wire.str();
}

static void testFixtureCompatibilityAndFragmentation() {
    for (const char* name : {"rss20.xml", "atom10.xml", "entities.xml"}) {
        const std::string xml = fixture(name);
        ParsedFeed expected;
        FeedParseError error;
        assert(parseRssAtomFeed(xml.data(), xml.size(), 7, expected, error));
        for (size_t block : {size_t(1), size_t(17), size_t(1024)}) {
            ParsedFeed streamed;
            assert(parse(xml, streamed, block));
            assert(streamed.format == expected.format);
            assert(std::strcmp(streamed.title, expected.title) == 0);
            assert(std::strcmp(streamed.description, expected.description) == 0);
            assert(streamed.articleCount == expected.articleCount);
            for (size_t i = 0; i < streamed.articleCount; ++i) {
                assert(streamed.articles[i].id == expected.articles[i].id);
                assert(std::strcmp(streamed.articles[i].title, expected.articles[i].title) == 0);
                assert(std::strcmp(streamed.articles[i].link, expected.articles[i].link) == 0);
                assert(std::strcmp(streamed.articles[i].published, expected.articles[i].published) == 0);
                assert(std::strcmp(streamed.articles[i].text, expected.articles[i].text) == 0);
            }
        }
    }
}

static void testLargeFeedBoundedMemoryAndFraming() {
    const std::string xml = largeFeed();
    assert(xml.size() > 400000);
    static_assert(sizeof(FeedStreamParser) < 10000, "XML state must stay bounded");
    static_assert(sizeof(FeedResponseDecoder) < 256, "HTTP state must stay bounded");
    ParsedFeed feed;
    assert(parse(xml, feed));
    assert(feed.articleCount == kRssArticlesPerFeed);
    assert(std::strcmp(feed.articles[19].guid, "id-19") == 0);
    assert(std::strstr(feed.articles[0].text, "Paragraph & text.") != nullptr);
    assert(std::strlen(feed.articles[0].text) <= kRssMaxArticleText);
    const std::string wire = chunkEncode(xml);
    for (size_t block : {size_t(1), size_t(257), size_t(1024)}) {
        FeedStreamParser parser(7, feed);
        FeedResponseDecoder decoder(parser, -1, true);
        for (size_t offset = 0; offset < wire.size(); offset += block) {
            assert(decoder.consume(wire.data() + offset, std::min(block, wire.size() - offset)));
        }
        assert(decoder.complete() && decoder.finish());
        assert(decoder.payloadBytes() == xml.size());
        assert(feed.articleCount == 20);
    }
}

static void testMissingDuplicatesAndMarkup() {
    const std::string xml = "\xEF\xBB\xBF<rss><channel><title>Test</title>"
        "<!-- <item><guid>fake</guid></item> -->"
        "<item><description>No identity</description></item>"
        "<item><guid>one</guid><description><![CDATA[<p>First</p><p>Second<br/>line.</p>]]>"
        "</description></item><item><guid>one</guid></item>"
        "<item><guid>two</guid><description>fallback</description>"
        "<content:encoded>Preferred &amp; text</content:encoded></item></channel></rss>";
    ParsedFeed feed;
    assert(parse(xml, feed, 1));
    assert(feed.articleCount == 2);
    assert(std::strcmp(feed.articles[0].title, "UNTITLED") == 0);
    assert(std::strcmp(feed.articles[0].text, "First\n\nSecond\nline.") == 0);
    assert(std::strcmp(feed.articles[1].text, "Preferred & text") == 0);
    assert(parse("<feed><entry><id>x</id><updated>fallback</updated><published>preferred</published>"
                 "<summary>fallback</summary><content>preferred</content></entry></feed>", feed));
    assert(std::strcmp(feed.articles[0].published, "preferred") == 0);
    assert(std::strcmp(feed.articles[0].text, "preferred") == 0);
}

static void testMalformedTruncatedAndOversized() {
    ParsedFeed feed;
    for (const char* bad : {"", "<rss><channel>", "<feed><entry></feed>",
                           "<feed><![CDATA[unclosed</feed>", "<feed><!-- unclosed</feed>",
                           "<rss><channel/></rss>junk", "<feed/><feed/>",
                           "<!DOCTYPE feed [<!ENTITY a 'x'>]><feed/>", "<html/>",
                           "<rss></rss>"}) {
        assert(!parse(bad, feed));
    }
    FeedStreamParser parser(7, feed);
    const std::string tooLarge = "<feed><title>" + std::string(kRssMaxDownloadBytes, 'x');
    assert(!parser.consume(tooLarge.data(), tooLarge.size()));
    assert(parser.error() == FeedParseError::TooLarge);
    FeedStreamParser tagParser(7, feed);
    assert(!tagParser.consume(("<feed title='" + std::string(4096, 'x')).c_str(), 4096));
    std::string nested;
    for (size_t i = 0; i < 30; ++i) nested += "<feed>";
    assert(!parse(nested, feed));
    for (const char* wire : {"Z\r\n", "10000000000000\r\n", "4\r\n<fee!\n", "0\r\nX: y\r\n"}) {
        FeedStreamParser p(7, feed);
        FeedResponseDecoder decoder(p, -1, true);
        assert(!decoder.consume(wire, std::strlen(wire)) || !decoder.finish());
    }
    const std::string xml = "<feed/>";
    FeedStreamParser p(7, feed);
    FeedResponseDecoder incomplete(p, static_cast<int>(xml.size() + 1), false);
    assert(incomplete.consume(xml.data(), xml.size()));
    assert(!incomplete.finish() && incomplete.error() == FeedResponseError::Incomplete);
    FeedStreamParser closeParser(7, feed);
    FeedResponseDecoder closeDelimited(closeParser, -1, false);
    assert(closeDelimited.consume(xml.data(), xml.size()) && closeDelimited.finish());
}

int main(int argc, char** argv) {
    testFixtureCompatibilityAndFragmentation();
    testLargeFeedBoundedMemoryAndFraming();
    testMissingDuplicatesAndMarkup();
    testMalformedTruncatedAndOversized();
    for (int i = 1; i < argc; ++i) {
        std::ifstream file(argv[i]);
        assert(file.good());
        const std::string xml(std::istreambuf_iterator<char>(file), {});
        ParsedFeed feed;
        assert(parse(xml, feed, 1024));
        assert(feed.articleCount > 0);
        std::printf("LIVE_FILE %s bytes=%zu articles=%zu\n", argv[i], xml.size(), feed.articleCount);
    }
    std::puts("RSS streaming parser and HTTP framing tests passed!");
}
