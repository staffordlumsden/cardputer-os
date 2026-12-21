// Exercise the real downloader, incremental parser and defensive cache writer.
#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sstream>

#include "../apps/rss-reader/src/FeedRefreshClient.cpp"

FakeSerial Serial;
FakeEsp ESP;
FakeRssHttp fakeRssHttp;
uint32_t fakeNow = 0;
time_t fakeEpoch = 1800000000;
extern "C" time_t time(time_t* output) {
    if (output) *output = fakeEpoch;
    return fakeEpoch;
}
const uint8_t rootca_crt_bundle_start[] asm("_binary_data_cert_x509_crt_bundle_bin_start") = {0};

using namespace cardputer_os::rss_reader;

class TestFileSystem : public IRssFileSystem {
public:
    bool usb = false;
    bool mounted = true;
    bool failWrite = false;
    std::map<std::string, std::string> files;
    bool isMounted() override { return mounted; }
    bool isUsbOwned() override { return usb; }
    bool tryMount() override { return mounted; }
    bool ensureAppDataDir() override { return mounted && !usb; }
    bool exists(const char* path) override { return files.count(path); }
    bool remove(const char* path) override { files.erase(path); return true; }
    bool rename(const char* from, const char* to) override {
        const auto found = files.find(from);
        if (found == files.end()) return false;
        files[to] = found->second;
        files.erase(found);
        return true;
    }
    bool readFile(const char* path, char* output, size_t limit,
                  size_t& size, bool& tooLarge) override {
        size = 0;
        tooLarge = false;
        const auto found = files.find(path);
        if (found == files.end()) return false;
        if (found->second.size() > limit) { tooLarge = true; return false; }
        size = found->second.size();
        std::memcpy(output, found->second.data(), size);
        output[size] = '\0';
        return true;
    }
    bool writeFile(const char* path, const char* data, size_t length) override {
        if (failWrite || usb || !mounted) return false;
        files[path].assign(data, length);
        return true;
    }
    bool fileSize(const char* path, size_t& size) override {
        const auto found = files.find(path);
        if (found == files.end()) return false;
        size = found->second.size();
        return true;
    }
};

static const char* xml = "<rss><channel><title>Feed</title><item><guid>one</guid>"
                         "<title>Article</title><description>Offline text</description>"
                         "</item></channel></rss>";

static std::string chunked(const std::string& body) {
    std::ostringstream wire;
    for (size_t i = 0; i < body.size(); i += 97) {
        const size_t count = std::min<size_t>(97, body.size() - i);
        wire << std::hex << count << ";ext=1\r\n";
        wire.write(body.data() + i, count);
        wire << "\r\n";
    }
    return wire.str() + "0\r\nX-Test: yes\r\n\r\n";
}

static FeedRefreshResult run(TestFileSystem& fs, FakeRssResponse response,
                              bool expectSuccess = false) {
    FeedCacheStore store(fs);
    sCacheStore = &store;
    fakeRssHttp = FakeRssHttp{};
    fakeRssHttp.responses.push_back(response);
    fakeNow = 0;
    FeedRefreshJob job;
    job.feedId = 3;
    std::strcpy(job.url, "https://example.test/rss");
    FeedRefreshResult result;
    assert(refreshOneFeed(job, result) == expectSuccess);
    return result;
}

static void testSuccessAndOfflineCache() {
    TestFileSystem fs;
    FakeRssResponse response;
    response.body = xml;
    FeedRefreshResult result = run(fs, response, true);
    assert(result.cachedOk && result.summaryCount == 1);
    assert(fakeRssHttp.caBundleCalls == 1);
    assert(fakeRssHttp.requestHeaders["Accept-Encoding"] == "identity");
    response.body = chunked(xml);
    response.headers["Transfer-Encoding"] = "Chunked";
    response.declaredLength = -1;
    result = run(fs, response, true);
    assert(result.cachedOk && result.receivedBytes == std::strlen(xml));
    FeedCacheStore store(fs);
    CachedArticle cached;
    assert(store.loadArticle(3, result.summaries[0].id, cached) == StoreError::Ok);
    assert(std::strcmp(cached.text, "Offline text") == 0);
}

static void testErrorsAndCacheRetention() {
    TestFileSystem fs;
    FakeRssResponse response;
    response.body = xml;
    run(fs, response, true);
    const auto before = fs.files;
    for (int status : {403, 429, 503}) {
        response.status = status;
        const FeedRefreshResult result = run(fs, response);
        assert(result.error == FeedRefreshError::Http && result.httpStatus == status);
        char reason[64];
        formatFeedRefreshFailure(result, reason, sizeof(reason));
        assert(std::strstr(reason, std::to_string(status).c_str()));
        assert(fs.files == before);
    }
    response.status = -1;
    FeedRefreshResult result = run(fs, response);
    assert(result.error == FeedRefreshError::Transport && result.transportError == -1);
    response.tlsError = -9984;
    result = run(fs, response);
    assert(result.error == FeedRefreshError::Tls && result.tlsError == -9984);
    response = FakeRssResponse{};
    response.body = "<rss><channel><item></channel>";
    result = run(fs, response);
    assert(result.error == FeedRefreshError::Parse);
    char reason[64];
    formatFeedRefreshFailure(result, reason, sizeof(reason));
    assert(std::strstr(reason, "MALFORMED") && !std::strstr(reason, "CACHE: OK"));
    response.body = xml;
    response.declaredLength = static_cast<int>(response.body.size()) + 1;
    assert(run(fs, response).error == FeedRefreshError::Incomplete);
    response.declaredLength = static_cast<int>(kRssMaxDownloadBytes) + 1;
    assert(run(fs, response).error == FeedRefreshError::TooLarge);
    response = FakeRssResponse{};
    response.headers["Content-Encoding"] = "gzip";
    assert(run(fs, response).error == FeedRefreshError::Encoding);
    response = FakeRssResponse{};
    response.headers["Transfer-Encoding"] = "chunked";
    response.body = "ZZ\r\n";
    response.declaredLength = -1;
    assert(run(fs, response).error == FeedRefreshError::Encoding);
    response = FakeRssResponse{};
    response.stall = true;
    response.declaredLength = -1;
    assert(run(fs, response).error == FeedRefreshError::Timeout);
    response.body = "<feed><title>" + std::string(50000, 'x');
    response.readDelayMs = 2000;
    assert(run(fs, response).error == FeedRefreshError::Timeout);
    fakeEpoch = 0;
    assert(run(fs, response).error == FeedRefreshError::Clock);
    fakeEpoch = 1800000000;
    assert(fs.files == before);
    response = FakeRssResponse{};
    response.body = xml;
    fs.failWrite = true;
    result = run(fs, response);
    assert(result.error == FeedRefreshError::Cache && result.cacheError == StoreError::WriteFailed);
    assert(fs.files == before);
    fs.failWrite = false;
    fs.usb = true;
    result = run(fs, response);
    assert(result.error == FeedRefreshError::Cache && result.cacheError == StoreError::UsbOwned);
    assert(fs.files == before);
    fs.usb = false;
    fs.mounted = false;
    result = run(fs, response);
    assert(result.error == FeedRefreshError::Cache && result.cacheError == StoreError::NoSdCard);
    assert(fs.files == before);
}

static void testRedirects() {
    TestFileSystem fs;
    FeedCacheStore store(fs);
    sCacheStore = &store;
    fakeRssHttp = FakeRssHttp{};
    FakeRssResponse redirect;
    redirect.status = 302;
    redirect.headers["Location"] = "/new-feed";
    fakeRssHttp.responses.push_back(redirect);
    FakeRssResponse ok;
    ok.body = xml;
    fakeRssHttp.responses.push_back(ok);
    FeedRefreshJob job;
    job.feedId = 3;
    std::strcpy(job.url, "https://example.test/old-feed");
    FeedRefreshResult result;
    assert(refreshOneFeed(job, result));
    assert(result.redirectCount == 1 && fakeRssHttp.urls[1] == "https://example.test/new-feed");
    fakeRssHttp = FakeRssHttp{};
    redirect.headers["Location"] = "http://example.test/insecure";
    fakeRssHttp.responses.push_back(redirect);
    result = FeedRefreshResult{};
    assert(!refreshOneFeed(job, result) && fakeRssHttp.next == 1);
    fakeRssHttp = FakeRssHttp{};
    redirect.headers["Location"] = "/loop";
    fakeRssHttp.responses.assign(4, redirect);
    result = FeedRefreshResult{};
    assert(!refreshOneFeed(job, result) && result.error == FeedRefreshError::Redirect);
    assert(result.redirectCount == 3);
}

static void testVisibleFailureSummary() {
    char status[64];
    FeedRefreshResult tlsFailure;
    tlsFailure.error = FeedRefreshError::Tls;
    tlsFailure.tlsError = -12288;
    formatFeedRefreshFailure(tlsFailure, status, sizeof(status));
    assert(std::strcmp(status, "TLS TRUST CHAIN FAILED (-12288)") == 0);
    formatFeedRefreshSummary("HTTP 403 - FEED SERVER REFUSED", 1, 1, status, sizeof(status));
    assert(std::strcmp(status, "HTTP 403 - FEED SERVER REFUSED") == 0);
    formatFeedRefreshSummary("MALFORMED FEED XML", 2, 4, status, sizeof(status));
    assert(std::strstr(status, "MALFORMED FEED XML") && std::strstr(status, "2/4 FAILED"));
    formatFeedRefreshSummary("old error", 0, 1, status, sizeof(status));
    assert(std::strcmp(status, "REFRESH COMPLETE - CACHE READY") == 0);
}

static ParsedFeed* sObservedPayload = nullptr;
static bool sSawRequestWithoutPayload = false;
static void beforeGetWithoutPayload() {
    assert(sObservedPayload == nullptr);
    sSawRequestWithoutPayload = true;
}

static void testPayloadAllocatedAfterTls() {
    fakeRssHttp = FakeRssHttp{};
    FakeRssResponse response;
    response.body = xml;
    fakeRssHttp.responses.push_back(response);
    fakeRssHttp.beforeGet = beforeGetWithoutPayload;
    FeedRefreshJob job;
    job.feedId = 3;
    std::strcpy(job.url, "https://example.test/feed");
    FeedRefreshResult result;
    assert(fetchFeed(job, sObservedPayload, result));
    assert(sSawRequestWithoutPayload && sObservedPayload != nullptr);
    std::free(sObservedPayload);
    sObservedPayload = nullptr;
    fakeRssHttp = FakeRssHttp{};
    response.status = -1;
    response.tlsError = -12288;
    fakeRssHttp.responses.push_back(response);
    fakeRssHttp.beforeGet = beforeGetWithoutPayload;
    result = FeedRefreshResult{};
    assert(!fetchFeed(job, sObservedPayload, result));
    assert(sObservedPayload == nullptr && result.tlsError == -12288);
}

int main(int argc, char** argv) {
    testSuccessAndOfflineCache();
    testErrorsAndCacheRetention();
    testRedirects();
    testVisibleFailureSummary();
    testPayloadAllocatedAfterTls();
    for (int i = 1; i < argc; ++i) {
        std::ifstream file(argv[i]);
        assert(file.good());
        const std::string body(std::istreambuf_iterator<char>(file), {});
        TestFileSystem fs;
        for (bool chunks : {false, true}) {
            FakeRssResponse response;
            response.body = chunks ? chunked(body) : body;
            if (chunks) {
                response.headers["Transfer-Encoding"] = "chunked";
                response.declaredLength = -1;
            }
            const FeedRefreshResult result = run(fs, response, true);
            assert(result.summaryCount > 0);
            std::printf("REFRESH_FILE %s chunked=%d articles=%zu cache=%zu bytes\n",
                        argv[i], chunks ? 1 : 0, result.summaryCount,
                        fs.files["/data/rss-reader/feed-3.json"].size());
        }
    }
    std::puts("RSS HTTP refresh and failure tests passed!");
}
