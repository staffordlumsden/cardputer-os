#pragma once

#include "Arduino.h"
#include <algorithm>
#include <cstring>
#include <map>
#include <vector>

struct FakeRssResponse {
    std::string body;
    std::map<std::string, std::string> headers;
    int status = 200;
    int declaredLength = -2;
    int tlsError = 0;
    bool stall = false;
    uint32_t readDelayMs = 0;
};

struct FakeRssHttp {
    std::vector<FakeRssResponse> responses;
    size_t next = 0;
    std::vector<std::string> urls;
    std::map<std::string, std::string> requestHeaders;
    size_t caBundleCalls = 0;
    void (*beforeGet)() = nullptr;
};
extern FakeRssHttp fakeRssHttp;

class WiFiClient {
public:
    virtual ~WiFiClient() = default;
    FakeRssResponse* response = nullptr;
    size_t offset = 0;
    bool closed = false;
    int available() const {
        return !response || closed ? 0 : static_cast<int>(
            std::min<size_t>(1024, response->body.size() - offset));
    }
    int readBytes(char* destination, size_t length) {
        const size_t count = std::min(length, response->body.size() - offset);
        std::memcpy(destination, response->body.data() + offset, count);
        offset += count;
        fakeNow += response->readDelayMs;
        return static_cast<int>(count);
    }
    bool connected() const {
        return response && !closed && (response->stall || offset < response->body.size());
    }
};
