#include "RemoteCastServer.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "RemoteCastHtml.h"

namespace cardputer_os {

namespace {
constexpr uint32_t kMinFrameIntervalMs = 40;  // ~25 FPS cap
}  // namespace

void RemoteCastServer::begin(DisplayManager& display, KeyboardManager& keyboard) {
    display_ = &display;
    keyboard_ = &keyboard;
}

bool RemoteCastServer::start(uint16_t port) {
    if (running_) return true;
    if (!display_ || !keyboard_) return false;
    port_ = port;

    if (!rleBuf_) {
        static constexpr size_t kCaps[] = {kRleBufferCap, 16384, 8192};
        for (size_t cap : kCaps) {
            rleBuf_ = static_cast<uint8_t*>(std::malloc(cap));
            if (rleBuf_) {
                rleBufCap_ = cap;
                break;
            }
        }
        if (!rleBuf_) {
            rleBufCap_ = 0;
            return false;
        }
    }

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = port_;
    config.stack_size = 8192;
    config.max_open_sockets = 4;
    config.lru_purge_enable = true;

    if (httpd_start(&server_, &config) != ESP_OK) {
        server_ = nullptr;
        std::free(rleBuf_);
        rleBuf_ = nullptr;
        rleBufCap_ = 0;
        return false;
    }

    httpd_uri_t rootUri = {};
    rootUri.uri = "/";
    rootUri.method = HTTP_GET;
    rootUri.handler = rootHandlerThunk;
    rootUri.user_ctx = this;
    if (httpd_register_uri_handler(server_, &rootUri) != ESP_OK) {
        stop();
        return false;
    }

    httpd_uri_t wsUri = {};
    wsUri.uri = "/ws";
    wsUri.method = HTTP_GET;
    wsUri.handler = wsHandlerThunk;
    wsUri.user_ctx = this;
    wsUri.is_websocket = true;
    wsUri.handle_ws_control_frames = true;
    if (httpd_register_uri_handler(server_, &wsUri) != ESP_OK) {
        stop();
        return false;
    }

    running_ = true;
    lastSentRevision_ = 0;
    lastSendMs_ = 0;
    clientCount_ = 0;
    return true;
}

void RemoteCastServer::stop() {
    running_ = false;
    if (server_) {
        httpd_stop(server_);
        server_ = nullptr;
    }
    if (rleBuf_) {
        std::free(rleBuf_);
        rleBuf_ = nullptr;
    }
    rleBufCap_ = 0;
    clientCount_ = 0;
}

esp_err_t RemoteCastServer::rootHandlerThunk(httpd_req_t* req) {
    auto* self = static_cast<RemoteCastServer*>(req->user_ctx);
    return self ? self->handleRoot(req) : ESP_FAIL;
}

esp_err_t RemoteCastServer::wsHandlerThunk(httpd_req_t* req) {
    auto* self = static_cast<RemoteCastServer*>(req->user_ctx);
    return self ? self->handleWs(req) : ESP_FAIL;
}

esp_err_t RemoteCastServer::handleRoot(httpd_req_t* req) {
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, kRemoteCastHtml, strlen_P(kRemoteCastHtml));
}

esp_err_t RemoteCastServer::handleWs(httpd_req_t* req) {
    if (req->method == HTTP_GET) {
        // Force immediate frame push to the newly connected browser tab.
        lastSentRevision_ = 0;
        return ESP_OK;
    }

    httpd_ws_frame_t pkt = {};
    pkt.type = HTTPD_WS_TYPE_TEXT;
    if (httpd_ws_recv_frame(req, &pkt, 0) != ESP_OK) {
        return ESP_FAIL;
    }
    if (pkt.type == HTTPD_WS_TYPE_CLOSE) {
        return ESP_OK;
    }
    if (pkt.len == 0 || pkt.len >= 64) {
        return ESP_OK;
    }

    char buf[64] = {0};
    pkt.payload = reinterpret_cast<uint8_t*>(buf);
    if (httpd_ws_recv_frame(req, &pkt, pkt.len) != ESP_OK) {
        return ESP_FAIL;
    }
    buf[pkt.len] = '\0';

    if (pkt.type == HTTPD_WS_TYPE_PING) {
        pkt.type = HTTPD_WS_TYPE_PONG;
        return httpd_ws_send_frame(req, &pkt);
    }

    int action = 0;
    int ch = 0;
    int mods = 0;
    if (std::sscanf(buf, "K:%d:%d:%d", &action, &ch, &mods) == 3 &&
        action >= 1 && action <= 9 && keyboard_) {
        KeyEvent ev;
        ev.action = static_cast<KeyAction>(action);
        ev.ch = static_cast<char>(ch & 0x7F);
        ev.ctrl = (mods & 1) != 0;
        ev.shift = (mods & 2) != 0;
        keyboard_->injectEvent(ev);
    }
    return ESP_OK;
}

void RemoteCastServer::update() {
    if (!running_ || !server_ || !display_ || !rleBuf_) return;

    int clientFds[4] = {-1, -1, -1, -1};
    size_t fds = 4;
    if (httpd_get_client_list(server_, &fds, clientFds) != ESP_OK) {
        clientCount_ = 0;
        return;
    }

    uint32_t wsCount = 0;
    for (size_t i = 0; i < fds; ++i) {
        if (httpd_ws_get_fd_info(server_, clientFds[i]) == HTTPD_WS_CLIENT_WEBSOCKET) {
            ++wsCount;
        }
    }
    clientCount_ = wsCount;
    if (wsCount == 0) return;

    const uint32_t now = millis();
    if (now - lastSendMs_ < kMinFrameIntervalMs) return;

    const uint32_t rev = display_->mirrorRevision();
    if (rev == lastSentRevision_) return;

    size_t rleLen = 0;
    uint32_t encodedRev = 0;
    if (!display_->encodeMirrorRle(rleBuf_, rleBufCap_, rleLen, encodedRev) ||
        rleLen == 0) {
        return;
    }

    httpd_ws_frame_t frame = {};
    frame.final = true;
    frame.fragmented = false;
    frame.type = HTTPD_WS_TYPE_BINARY;
    frame.payload = rleBuf_;
    frame.len = rleLen;

    for (size_t i = 0; i < fds; ++i) {
        if (httpd_ws_get_fd_info(server_, clientFds[i]) == HTTPD_WS_CLIENT_WEBSOCKET) {
            httpd_ws_send_data(server_, clientFds[i], &frame);
        }
    }
    lastSentRevision_ = encodedRev;
    lastSendMs_ = now;
}

}  // namespace cardputer_os
