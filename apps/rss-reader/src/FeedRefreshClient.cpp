#include "FeedRefreshClient.h"

#include <Arduino.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <WiFiClient.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>
#include <new>

#include "FeedFetchUtils.h"
#include "FeedParser.h"
#include "FeedResponseDecoder.h"
#include "FeedStreamParser.h"

extern const uint8_t rootca_crt_bundle_start[] asm(
    "_binary_data_cert_x509_crt_bundle_bin_start");

namespace cardputer_os {
namespace rss_reader {

namespace {

QueueHandle_t sJobs = nullptr;
QueueHandle_t sResults = nullptr;
FeedCacheStore* sCacheStore = nullptr;
FeedRefreshResult sWorkerResult;

constexpr uint8_t kMaxRedirects = 3;
constexpr int32_t kConnectTimeoutMs = 12000;
constexpr uint16_t kReadTimeoutMs = 20000;
constexpr uint32_t kRequestBudgetMs = 30000;
constexpr uint32_t kClockBudgetMs = 15000;

void copyText(char* destination, size_t capacity, const char* source) {
    if (!destination || capacity == 0) return;
    if (!source) {
        destination[0] = '\0';
        return;
    }
    std::strncpy(destination, source, capacity - 1);
    destination[capacity - 1] = '\0';
}

bool isRedirectStatus(int status) {
    return status == 301 || status == 302 || status == 303 || status == 307 ||
           status == 308;
}

bool fetchFeed(const FeedRefreshJob& job, ParsedFeed*& parsed, FeedRefreshResult& result) {
    char currentUrl[kRssMaxUrl + 1] = {0};
    copyText(currentUrl, sizeof(currentUrl), job.url);
    for (;;) {
        const bool https = isHttpsFeedUrl(currentUrl);
        if (!https && !isHttpFeedUrl(currentUrl)) {
            result.error = FeedRefreshError::Transport;
            return false;
        }

        // ClockManager starts NTP in the foreground. Give it a bounded chance
        // to establish certificate time rather than falsely blaming the CA.
        if (https) {
            const uint32_t started = millis();
            while (std::time(nullptr) < 1704067200) {
                if (millis() - started >= kClockBudgetMs) {
                    result.error = FeedRefreshError::Clock;
                    return false;
                }
                vTaskDelay(pdMS_TO_TICKS(50));
            }
        }

        WiFiClient plainClient;
        WiFiClientSecure secureClient;
        WiFiClient* transport = nullptr;
        if (https) {
            secureClient.setCACertBundle(rootca_crt_bundle_start);
            secureClient.setHandshakeTimeout(kConnectTimeoutMs / 1000);
            transport = &secureClient;
        } else {
            transport = &plainClient;
        }

        HTTPClient http;
        http.setConnectTimeout(kConnectTimeoutMs);
        http.setTimeout(kReadTimeoutMs);
        http.setReuse(false);
        http.useHTTP10(false);
        http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
        http.setRedirectLimit(0);
        if (!http.begin(*transport, currentUrl)) {
            result.error = FeedRefreshError::Memory;
            return false;
        }
        const char* headers[] = {"Location", "Content-Type", "Content-Length",
                                 "Transfer-Encoding", "Content-Encoding"};
        http.collectHeaders(headers, 5);
        http.addHeader("Accept",
                       "application/rss+xml, application/atom+xml, application/xml, text/xml, */*;q=0.5");
        http.addHeader("Accept-Encoding", "identity");
        http.addHeader("User-Agent", "ADV-Console-RSS/0.5.5");
        const int status = http.GET();
        result.httpStatus = status;
        if (status <= 0) {
            result.transportError = status;
            char tlsMessage[96] = {};
            if (https) result.tlsError = secureClient.lastError(tlsMessage, sizeof(tlsMessage));
            Serial.printf("[rss] transport http=%d tls=%d detail=%s\n",
                          status, result.tlsError, tlsMessage);
            http.end();
            result.error = result.tlsError ? FeedRefreshError::Tls : FeedRefreshError::Transport;
            return false;
        }

        if (isRedirectStatus(status)) {
            const String location = http.header("Location");
            http.end();
            if (location.isEmpty() ||
                validateFeedRedirect(result.redirectCount, kMaxRedirects) != FetchPolicyError::None) {
                result.error = FeedRefreshError::Redirect;
                return false;
            }
            char resolved[kRssMaxUrl + 1] = {0};
            if (!resolveFeedRedirect(currentUrl, location.c_str(), resolved,
                                     sizeof(resolved))) {
                result.error = FeedRefreshError::Redirect;
                return false;
            }
            const bool oldHttps = isHttpsFeedUrl(currentUrl);
            const bool newHttps = isHttpsFeedUrl(resolved);
            if (oldHttps && !newHttps) {
                result.error = FeedRefreshError::Tls;
                return false;
            }
            copyText(currentUrl, sizeof(currentUrl), resolved);
            ++result.redirectCount;
            continue;
        }

        if (classifyFeedHttpStatus(status) != FetchPolicyError::None) {
            http.end();
            result.error = FeedRefreshError::Http;
            return false;
        }

        const int declaredLength = http.getSize();
        const String transferEncoding = http.header("Transfer-Encoding");
        const String contentEncoding = http.header("Content-Encoding");
        const bool chunked = transferEncoding.equalsIgnoreCase("chunked");
        if ((!transferEncoding.isEmpty() && !chunked &&
             !transferEncoding.equalsIgnoreCase("identity")) ||
            (!contentEncoding.isEmpty() && !contentEncoding.equalsIgnoreCase("identity"))) {
            http.end();
            result.error = FeedRefreshError::Encoding;
            return false;
        }
        if (!chunked && declaredLength > static_cast<int>(kRssMaxDownloadBytes)) {
            http.end();
            result.error = FeedRefreshError::TooLarge;
            return false;
        }
        // TLS certificate verification needs its peak heap before any article
        // model or XML state is allocated (about 33 KiB on this target).
        parsed = static_cast<ParsedFeed*>(std::malloc(sizeof(ParsedFeed)));
        std::unique_ptr<FeedStreamParser> parser(
            parsed ? new (std::nothrow) FeedStreamParser(job.feedId, *parsed) : nullptr);
        if (!parser) {
            http.end();
            result.error = FeedRefreshError::Memory;
            return false;
        }
        FeedResponseDecoder decoder(*parser, declaredLength, chunked);
        if (decoder.error() != FeedResponseError::None) {
            http.end();
            result.error = FeedRefreshError::TooLarge;
            return false;
        }

        WiFiClient* stream = http.getStreamPtr();
        const uint32_t started = millis();
        uint32_t lastData = started;
        char block[1024];
        while (stream && !decoder.complete()) {
            // Check on data iterations too: a continuously sending peer must
            // not bypass the request budget, and a stalled socket must return.
            const uint32_t now = millis();
            if (now - started >= kRequestBudgetMs || now - lastData >= kReadTimeoutMs) {
                result.error = FeedRefreshError::Timeout;
                break;
            }
            const int available = stream->available();
            if (available > 0) {
                const size_t wanted = std::min<size_t>(
                    static_cast<size_t>(available), sizeof(block));
                const int count = stream->readBytes(block, wanted);
                if (count <= 0) break;
                lastData = millis();
                if (!decoder.consume(block, static_cast<size_t>(count))) break;
                vTaskDelay(1);
                continue;
            }
            if (!http.connected()) break;
            vTaskDelay(1);
        }
        http.end();
        result.receivedBytes = decoder.payloadBytes();
        if (result.error != FeedRefreshError::None) return false;
        if (!decoder.finish()) {
            result.parseError = parser->error();
            switch (decoder.error()) {
                case FeedResponseError::TooLarge: result.error = FeedRefreshError::TooLarge; break;
                case FeedResponseError::Encoding: result.error = FeedRefreshError::Encoding; break;
                case FeedResponseError::Parse:
                    result.error = parser->error() == FeedParseError::Unsupported
                                       ? FeedRefreshError::Unsupported : FeedRefreshError::Parse;
                    break;
                default: result.error = FeedRefreshError::Incomplete; break;
            }
            return false;
        }
        result.networkOk = true;
        return true;
    }
}

bool refreshOneFeed(const FeedRefreshJob& job, FeedRefreshResult& result) {
    result.feedId = job.feedId;
    ParsedFeed* parsed = nullptr;
    if (!fetchFeed(job, parsed, result)) {
        std::free(parsed);
        return false;
    }

    FeedCache* merged = static_cast<FeedCache*>(std::malloc(sizeof(FeedCache)));
    if (!merged) {
        std::free(parsed);
        result.error = FeedRefreshError::Memory;
        return false;
    }
    StoreError cacheResult = sCacheStore
                                ? sCacheStore->mergeFeed(job.feedId, *parsed, *merged)
                                : StoreError::Memory;
    copyText(result.feedTitle, sizeof(result.feedTitle), parsed->title);
    copyText(result.feedDescription, sizeof(result.feedDescription), parsed->description);
    // Only the merged cache is needed during JSON serialisation/readback.
    std::free(parsed);
    if (cacheResult == StoreError::Ok) cacheResult = sCacheStore->saveFeed(*merged);
    result.cacheError = cacheResult;
    if (cacheResult != StoreError::Ok) {
        std::free(merged);
        result.error = FeedRefreshError::Cache;
        return false;
    }

    result.cachedOk = true;
    result.summaryCount = std::min(merged->articleCount, kRssArticlesPerFeed);
    for (size_t i = 0; i < result.summaryCount; ++i) {
        result.summaries[i] = merged->articles[i].summary;
    }
    std::free(merged);
    return true;
}

void worker(void*) {
    FeedRefreshJob job;
    for (;;) {
        if (xQueueReceive(sJobs, &job, portMAX_DELAY) != pdTRUE) continue;
        std::memset(&sWorkerResult, 0, sizeof(sWorkerResult));
        refreshOneFeed(job, sWorkerResult);
        char detail[64] = {};
        formatFeedRefreshFailure(sWorkerResult, detail, sizeof(detail));
        Serial.printf("[rss] refresh feed=%lu ok=%u cached=%u status=%d error=%u summary=%u bytes=%u reason=%s heap=%u stack=%u\n",
                      static_cast<unsigned long>(job.feedId),
                      sWorkerResult.networkOk ? 1U : 0U,
                      sWorkerResult.cachedOk ? 1U : 0U, sWorkerResult.httpStatus,
                      static_cast<unsigned>(sWorkerResult.error),
                      static_cast<unsigned>(sWorkerResult.summaryCount),
                      static_cast<unsigned>(sWorkerResult.receivedBytes), detail,
                      static_cast<unsigned>(ESP.getFreeHeap()),
                      static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
        xQueueSend(sResults, &sWorkerResult, portMAX_DELAY);
    }
}

}  // namespace

bool feedRefreshInit(FeedCacheStore& cacheStore) {
    sCacheStore = &cacheStore;
    sJobs = xQueueCreate(1, sizeof(FeedRefreshJob));
    sResults = xQueueCreate(1, sizeof(FeedRefreshResult));
    if (!sJobs || !sResults) return false;
    return xTaskCreate(worker, "rss_fetch", 16384, nullptr, 3, nullptr) == pdPASS;
}

bool feedRefreshStart(const FeedRefreshJob& job) {
    return sJobs && xQueueSend(sJobs, &job, 0) == pdTRUE;
}

bool feedRefreshPoll(FeedRefreshResult& result) {
    return sResults && xQueueReceive(sResults, &result, 0) == pdTRUE;
}

const char* feedRefreshErrorText(FeedRefreshError error) {
    switch (error) {
        case FeedRefreshError::None: return "OK";
        case FeedRefreshError::QueueFull: return "REFRESH ALREADY RUNNING";
        case FeedRefreshError::Memory: return "LOW MEMORY";
        case FeedRefreshError::Transport: return "NETWORK CONNECTION FAILED";
        case FeedRefreshError::Tls: return "TLS CERTIFICATE FAILED";
        case FeedRefreshError::Http: return "FEED SERVER ERROR";
        case FeedRefreshError::Redirect: return "REDIRECT FAILED";
        case FeedRefreshError::TooLarge: return "FEED RESPONSE TOO LARGE";
        case FeedRefreshError::Incomplete: return "FEED DOWNLOAD INCOMPLETE";
        case FeedRefreshError::Parse: return "INVALID RSS/ATOM FEED";
        case FeedRefreshError::Unsupported: return "UNSUPPORTED FEED FORMAT";
        case FeedRefreshError::Cache: return "CACHE WRITE FAILED";
        case FeedRefreshError::Clock: return "CLOCK NOT SYNCED - RETRY";
        case FeedRefreshError::Timeout: return "FEED DOWNLOAD TIMED OUT";
        case FeedRefreshError::Encoding: return "HTTP ENCODING ERROR";
    }
    return "REFRESH FAILED";
}

}  // namespace rss_reader
}  // namespace cardputer_os
