#pragma once

#include "WiFiClient.h"
#include <cassert>

constexpr int HTTPC_DISABLE_FOLLOW_REDIRECTS = 0;

// Match Arduino-ESP32: getStreamPtr() exposes raw HTTP chunk framing, and
// response headers are retained only when registered before GET().
class HTTPClient {
public:
    void setConnectTimeout(int) {}
    void setTimeout(int) {}
    void setReuse(bool) {}
    void useHTTP10(bool) {}
    void setFollowRedirects(int) {}
    void setRedirectLimit(int) {}
    bool begin(WiFiClient& client, const char* url) {
        client_ = &client;
        fakeRssHttp.urls.push_back(url);
        return true;
    }
    void addHeader(const char* key, const char* value) {
        fakeRssHttp.requestHeaders[key] = value;
    }
    void collectHeaders(const char* keys[], size_t count) {
        requested_.assign(keys, keys + count);
    }
    int GET() {
        if (fakeRssHttp.beforeGet) fakeRssHttp.beforeGet();
        assert(fakeRssHttp.next < fakeRssHttp.responses.size());
        client_->response = &fakeRssHttp.responses[fakeRssHttp.next++];
        collected_ = requested_;
        return client_->response->status;
    }
    String header(const char* key) const {
        if (std::find(collected_.begin(), collected_.end(), key) == collected_.end()) return String();
        const auto found = client_->response->headers.find(key);
        return found == client_->response->headers.end() ? String() : String(found->second);
    }
    int getSize() const {
        return client_->response->declaredLength == -2
                   ? static_cast<int>(client_->response->body.size())
                   : client_->response->declaredLength;
    }
    WiFiClient* getStreamPtr() { return client_; }
    bool connected() const { return client_ && client_->connected(); }
    void end() { if (client_) client_->closed = true; }
private:
    WiFiClient* client_ = nullptr;
    std::vector<std::string> requested_;
    std::vector<std::string> collected_;
};
