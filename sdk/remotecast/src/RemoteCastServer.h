#pragma once

#include <Arduino.h>
#include <esp_http_server.h>
#include <cstdint>

#include "DisplayManager.h"
#include "KeyboardManager.h"

namespace cardputer_os {

class RemoteCastServer {
public:
    static constexpr uint16_t kDefaultPort = 80;
    static constexpr size_t kRleBufferCap = 32768;

    void begin(DisplayManager& display, KeyboardManager& keyboard);
    bool start(uint16_t port = kDefaultPort);
    void stop();
    void update();

    bool running() const { return running_; }
    uint16_t port() const { return port_; }
    uint32_t clientCount() const { return clientCount_; }

private:
    static esp_err_t rootHandlerThunk(httpd_req_t* req);
    static esp_err_t wsHandlerThunk(httpd_req_t* req);

    esp_err_t handleRoot(httpd_req_t* req);
    esp_err_t handleWs(httpd_req_t* req);

    DisplayManager* display_ = nullptr;
    KeyboardManager* keyboard_ = nullptr;
    httpd_handle_t server_ = nullptr;
    bool running_ = false;
    uint16_t port_ = kDefaultPort;
    uint32_t lastSentRevision_ = 0;
    uint32_t lastSendMs_ = 0;
    uint32_t clientCount_ = 0;
    uint8_t* rleBuf_ = nullptr;
    size_t rleBufCap_ = 0;
};

}  // namespace cardputer_os
