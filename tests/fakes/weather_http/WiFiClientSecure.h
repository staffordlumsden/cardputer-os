#pragma once

#include <algorithm>
#include <cstring>
#include <string>

struct FakeWeatherResponse {
    std::string body;
    std::string contentType = "application/json";
    std::string retryAfter;
    int status = 200;
    // -2 uses the body size; -1 represents an unknown response size.
    int declaredLength = -2;
};
extern FakeWeatherResponse fakeWeatherResponse;

class WiFiClient {
public:
    int available() {
        return static_cast<int>(std::min<size_t>(1024, fakeWeatherResponse.body.size() - offset_));
    }
    int readBytes(char* destination, size_t length) {
        const size_t count = std::min(length, fakeWeatherResponse.body.size() - offset_);
        std::memcpy(destination, fakeWeatherResponse.body.data() + offset_, count);
        offset_ += count;
        return static_cast<int>(count);
    }
    bool connected() const { return offset_ < fakeWeatherResponse.body.size(); }

private:
    size_t offset_ = 0;
};

class WiFiClientSecure : public WiFiClient {
public:
    void setInsecure() {}
};
