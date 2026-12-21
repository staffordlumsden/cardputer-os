#pragma once

#include <algorithm>
#include <string>
#include <vector>

#include "Arduino.h"
#include "WiFiClientSecure.h"

constexpr int HTTPC_DISABLE_FOLLOW_REDIRECTS = 0;

// The Arduino-ESP32 client only retains response headers registered before GET.
class HTTPClient {
public:
    void setConnectTimeout(int) {}
    void setTimeout(int) {}
    void setReuse(bool) {}
    void useHTTP10(bool) {}
    void setFollowRedirects(int) {}
    bool begin(WiFiClientSecure& client, const char*) {
        client_ = &client;
        return true;
    }
    void addHeader(const char*, const char*) {}
    void collectHeaders(const char* keys[], size_t count) {
        for (size_t i = 0; i < count; ++i) requested_.push_back(keys[i]);
    }
    int GET() {
        collected_ = requested_;
        return fakeWeatherResponse.status;
    }
    String header(const char* name) {
        if (std::find(collected_.begin(), collected_.end(), name) == collected_.end()) {
            return String();
        }
        if (std::string(name) == "Content-Type") return String(fakeWeatherResponse.contentType);
        if (std::string(name) == "Retry-After") return String(fakeWeatherResponse.retryAfter);
        return String();
    }
    int getSize() const {
        return fakeWeatherResponse.declaredLength == -2
                   ? static_cast<int>(fakeWeatherResponse.body.size())
                   : fakeWeatherResponse.declaredLength;
    }
    WiFiClient* getStreamPtr() { return client_; }
    bool connected() const { return client_ && client_->connected(); }
    void end() {}

private:
    WiFiClientSecure* client_ = nullptr;
    std::vector<std::string> requested_;
    std::vector<std::string> collected_;
};
