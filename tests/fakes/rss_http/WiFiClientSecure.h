#pragma once
#include "WiFiClient.h"

class WiFiClientSecure : public WiFiClient {
public:
    void setCACertBundle(const uint8_t*) { ++fakeRssHttp.caBundleCalls; }
    void setHandshakeTimeout(unsigned) {}
    int lastError(char* text, size_t size) {
        if (size) text[0] = '\0';
        return response ? response->tlsError : 0;
    }
};
