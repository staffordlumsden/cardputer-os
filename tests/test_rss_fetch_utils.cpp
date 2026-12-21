#include <cassert>
#include <cstdio>
#include <cstring>

#include "FeedFetchUtils.h"

using namespace cardputer_os::rss_reader;

int main() {
    char out[768] = {0};
    assert(resolveFeedRedirect("https://example.com/a/feed.xml",
                               "https://cdn.example.com/feed.xml", out, sizeof(out)));
    assert(std::strcmp(out, "https://cdn.example.com/feed.xml") == 0);

    assert(resolveFeedRedirect("https://example.com/a/feed.xml",
                               "/new/feed.xml", out, sizeof(out)));
    assert(std::strcmp(out, "https://example.com/new/feed.xml") == 0);

    assert(resolveFeedRedirect("https://example.com/a/feed.xml",
                               "next.xml", out, sizeof(out)));
    assert(std::strcmp(out, "https://example.com/a/next.xml") == 0);
    assert(resolveFeedRedirect("https://example.com",
                               "feed.xml", out, sizeof(out)));
    assert(std::strcmp(out, "https://example.com/feed.xml") == 0);

    assert(resolveFeedRedirect("http://example.com/a/feed.xml",
                               "https://secure.example.com/feed.xml", out, sizeof(out)));
    assert(std::strcmp(out, "https://secure.example.com/feed.xml") == 0);

    assert(resolveFeedRedirect("https://example.com/a/feed.xml",
                               "//cdn.example.com/feed.xml", out, sizeof(out)));
    assert(std::strcmp(out, "https://cdn.example.com/feed.xml") == 0);

    assert(!resolveFeedRedirect("https://example.com/a/feed.xml",
                                "http://insecure.example.com/feed.xml", out, sizeof(out)));
    assert(!resolveFeedRedirect("ftp://example.com/feed", "/feed", out, sizeof(out)));
    assert(isHttpsFeedUrl("https://example.com/feed"));
    assert(!isHttpsFeedUrl("http://example.com/feed"));
    assert(isHttpFeedUrl("http://example.com/feed"));
    assert(classifyFeedHttpStatus(200) == FetchPolicyError::None);
    assert(classifyFeedHttpStatus(500) == FetchPolicyError::Http);
    assert(classifyFeedHttpStatus(-1) == FetchPolicyError::Http);
    assert(validateFeedDownloadSize(1024, 1024, 2048) == FetchPolicyError::None);
    assert(validateFeedDownloadSize(4096, 0, 2048) == FetchPolicyError::TooLarge);
    assert(validateFeedDownloadSize(100, 50, 2048) == FetchPolicyError::Incomplete);
    assert(validateFeedDownloadSize(-1, 2048, 2048) == FetchPolicyError::TooLarge);
    assert(validateFeedDownloadSize(0, 0, 2048) == FetchPolicyError::Incomplete);
    assert(validateFeedRedirect(2, 3) == FetchPolicyError::None);
    assert(validateFeedRedirect(3, 3) == FetchPolicyError::Redirect);

    std::printf("RSS fetch utility C++ host tests passed!\n");
    return 0;
}
