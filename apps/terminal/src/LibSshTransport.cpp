#include "LibSshTransport.h"

#include <Arduino.h>
#include <errno.h>
#include <fcntl.h>
#include <lwip/netdb.h>
#include <lwip/sockets.h>
#include <sys/select.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "HostProfile.h"
#include "libssh_esp32.h"
#include <libssh/libssh.h>

namespace terminal_app {

namespace {

void sanitizeErrorMessage(const char* raw, char* out, size_t cap) {
    if (!out || cap == 0) return;
    if (!raw || raw[0] == '\0') {
        out[0] = '\0';
        return;
    }
    size_t j = 0;
    for (size_t i = 0; raw[i] != '\0' && j + 1 < cap; ++i) {
        const uint8_t ch = static_cast<uint8_t>(raw[i]);
        if (ch >= 0x20u && ch <= 0x7Eu) {
            out[j++] = static_cast<char>(ch);
        } else if (ch == '\n' || ch == '\r' || ch == '\t') {
            out[j++] = ' ';
        }
    }
    out[j] = '\0';
}

}  // namespace

LibSshTransport::LibSshTransport() {
    lock_ = xSemaphoreCreateMutex();
}

LibSshTransport::~LibSshTransport() {
    clearSecrets();
    if (lock_) {
        vSemaphoreDelete(lock_);
        lock_ = nullptr;
    }
}

bool LibSshTransport::begin() {
    if (initialized_) return true;
    if (!lock_) return false;

    libssh_begin();

    const BaseType_t created = xTaskCreatePinnedToCore(
        &LibSshTransport::workerEntry,
        "ssh_worker",
        kWorkerStackBytes,
        this,
        kWorkerPriority,
        &workerTask_,
        kWorkerCore);
    if (created != pdPASS || workerTask_ == nullptr) {
        Serial.println("[ssh] failed to create FreeRTOS worker task");
        return false;
    }

    initialized_ = true;
    return true;
}

bool LibSshTransport::startConnect(const SshConnectParams& params) {
    if (!initialized_ || !lock_ || !workerTask_) return false;

    if (xSemaphoreTake(lock_, pdMS_TO_TICKS(200)) != pdTRUE) {
        return false;
    }
    if (workerBusy_) {
        xSemaphoreGive(lock_);
        return false;
    }

    activeParams_ = params;
    activeParams_.wipeSecrets();  // Keep password solely in PasswordBuffer
    pendingPassword_.setFrom(params.password);

    rxRing_.clear();
    txRing_.clear();
    rxBytes_ = 0;
    txBytes_ = 0;
    hostKey_ = SshHostKeyInfo{};
    errorMsg_[0] = '\0';
    hostKeyReply_ = HostKeyReply::Pending;
    cancelRequested_ = false;
    disconnectRequested_ = false;
    resizePending_ = false;
    resizeCols_ = params.cols;
    resizeRows_ = params.rows;
    workerBusy_ = true;
    state_ = ConnectionState::Resolving;
    ++generation_;

    xSemaphoreGive(lock_);
    xTaskNotifyGive(workerTask_);
    return true;
}

void LibSshTransport::respondHostKey(HostKeyReply reply) {
    if (!lock_) return;
    if (xSemaphoreTake(lock_, pdMS_TO_TICKS(100)) == pdTRUE) {
        hostKeyReply_ = reply;
        if (reply == HostKeyReply::Reject) {
            pendingPassword_.clear();
        }
        xSemaphoreGive(lock_);
    }
}

void LibSshTransport::requestCancel() {
    if (!lock_) return;
    if (xSemaphoreTake(lock_, pdMS_TO_TICKS(100)) == pdTRUE) {
        cancelRequested_ = true;
        pendingPassword_.clear();
        xSemaphoreGive(lock_);
    }
}

void LibSshTransport::requestDisconnect() {
    if (!lock_) return;
    if (xSemaphoreTake(lock_, pdMS_TO_TICKS(100)) == pdTRUE) {
        disconnectRequested_ = true;
        pendingPassword_.clear();
        xSemaphoreGive(lock_);
    }
}

size_t LibSshTransport::writeInput(const uint8_t* data, size_t len) {
    if (!lock_ || !data || len == 0) return 0;
    size_t written = 0;
    if (xSemaphoreTake(lock_, pdMS_TO_TICKS(20)) == pdTRUE) {
        if (state_ == ConnectionState::Connected) {
            written = txRing_.write(data, len);
            txBytes_ += static_cast<uint32_t>(written);
        }
        xSemaphoreGive(lock_);
    }
    return written;
}

size_t LibSshTransport::readOutput(uint8_t* out, size_t maxLen) {
    if (!lock_ || !out || maxLen == 0) return 0;
    size_t n = 0;
    if (xSemaphoreTake(lock_, pdMS_TO_TICKS(20)) == pdTRUE) {
        n = rxRing_.read(out, maxLen);
        xSemaphoreGive(lock_);
    }
    return n;
}

bool LibSshTransport::requestResize(uint16_t cols, uint16_t rows) {
    if (!lock_) return false;
    bool ok = false;
    if (xSemaphoreTake(lock_, pdMS_TO_TICKS(50)) == pdTRUE) {
        if (state_ == ConnectionState::Connected) {
            resizeCols_ = cols;
            resizeRows_ = rows;
            resizePending_ = true;
            ok = true;
        }
        xSemaphoreGive(lock_);
    }
    return ok;
}

SshTransportSnapshot LibSshTransport::snapshot() const {
    SshTransportSnapshot snap{};
    if (!lock_) return snap;
    if (xSemaphoreTake(lock_, pdMS_TO_TICKS(50)) == pdTRUE) {
        snap.state = state_;
        snap.hostKey = hostKey_;
        copyBounded(snap.errorMsg, sizeof(snap.errorMsg), errorMsg_);
        snap.rxBytes = rxBytes_;
        snap.txBytes = txBytes_;
        snap.rxDropped = rxRing_.droppedBytes();
        snap.txDropped = txRing_.droppedBytes();
        snap.generation = generation_;
        xSemaphoreGive(lock_);
    }
    return snap;
}

void LibSshTransport::clearSecrets() {
    if (!lock_) {
        pendingPassword_.clear();
        activeParams_.wipeSecrets();
        return;
    }
    if (xSemaphoreTake(lock_, pdMS_TO_TICKS(100)) == pdTRUE) {
        pendingPassword_.clear();
        activeParams_.wipeSecrets();
        xSemaphoreGive(lock_);
    }
}

void LibSshTransport::publishState(ConnectionState next, const char* errorMsg) {
    if (!lock_) return;
    if (xSemaphoreTake(lock_, pdMS_TO_TICKS(200)) == pdTRUE) {
        state_ = next;
        if (errorMsg && errorMsg[0] != '\0') {
            sanitizeErrorMessage(errorMsg, errorMsg_, sizeof(errorMsg_));
        } else if (next == ConnectionState::Resolving || next == ConnectionState::Connected) {
            errorMsg_[0] = '\0';
        }
        ++generation_;
        xSemaphoreGive(lock_);
    }
}

void LibSshTransport::publishHostKeyAndWait(const SshHostKeyInfo& keyInfo) {
    if (!lock_) return;
    if (xSemaphoreTake(lock_, pdMS_TO_TICKS(200)) == pdTRUE) {
        hostKey_ = keyInfo;
        hostKeyReply_ = HostKeyReply::Pending;
        state_ = ConnectionState::HostVerification;
        ++generation_;
        xSemaphoreGive(lock_);
    }
}

bool LibSshTransport::isCancelOrDisconnectRequested() const {
    if (!lock_) return true;
    bool stop = false;
    if (xSemaphoreTake(lock_, pdMS_TO_TICKS(50)) == pdTRUE) {
        stop = cancelRequested_ || disconnectRequested_;
        xSemaphoreGive(lock_);
    }
    return stop;
}

bool LibSshTransport::waitHostKeyDecision(uint32_t timeoutMs, HostKeyReply& outReply) {
    const uint32_t startMs = millis();
    outReply = HostKeyReply::Pending;
    while (millis() - startMs < timeoutMs) {
        if (xSemaphoreTake(lock_, pdMS_TO_TICKS(50)) == pdTRUE) {
            const bool stop = cancelRequested_ || disconnectRequested_;
            const HostKeyReply r = hostKeyReply_;
            xSemaphoreGive(lock_);
            if (stop) return false;
            if (r != HostKeyReply::Pending) {
                outReply = r;
                return true;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(25));
    }
    return false;
}

int LibSshTransport::connectTcpWithCancel(const char* host,
                                          uint16_t port,
                                          uint32_t timeoutMs,
                                          char* errOut,
                                          size_t errCap) {
    char portStr[8] = {};
    std::snprintf(portStr, sizeof(portStr), "%u", static_cast<unsigned>(port));

    struct addrinfo hints {};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;

    struct addrinfo* res = nullptr;
    const int gai = lwip_getaddrinfo(host, portStr, &hints, &res);
    if (gai != 0 || res == nullptr) {
        copyBounded(errOut, errCap, "DNS resolution failed");
        return -1;
    }

    if (isCancelOrDisconnectRequested()) {
        lwip_freeaddrinfo(res);
        copyBounded(errOut, errCap, "Cancelled by user");
        return -1;
    }

    publishState(ConnectionState::Connecting);

    int sock = lwip_socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (sock < 0) {
        lwip_freeaddrinfo(res);
        copyBounded(errOut, errCap, "TCP socket creation failed");
        return -1;
    }

    const int flags = lwip_fcntl(sock, F_GETFL, 0);
    lwip_fcntl(sock, F_SETFL, flags | O_NONBLOCK);

    int rc = lwip_connect(sock, res->ai_addr, res->ai_addrlen);
    lwip_freeaddrinfo(res);

    if (rc < 0 && errno != EINPROGRESS) {
        lwip_close(sock);
        copyBounded(errOut, errCap, "TCP connect refused");
        return -1;
    }

    if (rc < 0) {
        const uint32_t startMs = millis();
        bool connected = false;
        while (millis() - startMs < timeoutMs) {
            if (isCancelOrDisconnectRequested()) {
                lwip_close(sock);
                copyBounded(errOut, errCap, "Cancelled by user");
                return -1;
            }
            fd_set wfds;
            FD_ZERO(&wfds);
            FD_SET(sock, &wfds);
            struct timeval tv {};
            tv.tv_sec = 0;
            tv.tv_usec = 150000;  // 150 ms slice for responsive cancel
            const int sel = lwip_select(sock + 1, nullptr, &wfds, nullptr, &tv);
            if (sel > 0) {
                int soErr = 0;
                socklen_t len = sizeof(soErr);
                if (lwip_getsockopt(sock, SOL_SOCKET, SO_ERROR, &soErr, &len) == 0 && soErr == 0) {
                    connected = true;
                    break;
                }
                lwip_close(sock);
                copyBounded(errOut, errCap, "TCP connection refused");
                return -1;
            } else if (sel < 0) {
                lwip_close(sock);
                copyBounded(errOut, errCap, "TCP select error");
                return -1;
            }
        }
        if (!connected) {
            lwip_close(sock);
            copyBounded(errOut, errCap, "TCP connect timed out");
            return -1;
        }
    }

    // Restore blocking mode for libssh socket ownership and enable TCP_NODELAY.
    lwip_fcntl(sock, F_SETFL, flags);
    int nodelay = 1;
    lwip_setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, &nodelay, sizeof(nodelay));
    return sock;
}

void LibSshTransport::workerEntry(void* arg) {
    if (arg) {
        static_cast<LibSshTransport*>(arg)->workerLoop();
    }
    vTaskDelete(nullptr);
}

void LibSshTransport::workerLoop() {
    while (true) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        runSession();
    }
}

void LibSshTransport::runSession() {
    SshConnectParams localParams{};
    if (xSemaphoreTake(lock_, pdMS_TO_TICKS(200)) == pdTRUE) {
        localParams = activeParams_;
        xSemaphoreGive(lock_);
    }

    const uint32_t timeoutMs =
        (localParams.timeoutMs >= 3000u && localParams.timeoutMs <= 60000u)
            ? localParams.timeoutMs
            : 15000u;

    int sock = -1;
    ssh_session session = nullptr;
    ssh_channel channel = nullptr;
    bool finishedCleanly = false;
    ConnectionState finalState = ConnectionState::Failed;
    char finalErr[kErrorTextLen] = {};

    auto abortWith = [&](ConnectionState st, const char* msg) {
        finalState = st;
        copyBounded(finalErr, sizeof(finalErr), msg);
    };

    Serial.printf("[ssh] connecting host=%s port=%u user=%s\n",
                  localParams.host, static_cast<unsigned>(localParams.port), localParams.username);

    // 1 & 2. DNS resolve + cancellable TCP connect
    sock = connectTcpWithCancel(localParams.host, localParams.port, timeoutMs,
                                finalErr, sizeof(finalErr));
    if (sock < 0) {
        finalState = isCancelOrDisconnectRequested() ? ConnectionState::Cancelled
                                                     : ConnectionState::Failed;
        goto cleanup;
    }

    // 3. SSH session setup & handshake
    publishState(ConnectionState::SshHandshake);
    session = ssh_new();
    if (!session) {
        abortWith(ConnectionState::Failed, "Out of memory for SSH session");
        goto cleanup;
    }

    {
        int processConfig = 0;
        long timeoutSec = static_cast<long>((timeoutMs + 999u) / 1000u);
        unsigned int portOpt = localParams.port;
        if (ssh_options_set(session, SSH_OPTIONS_PROCESS_CONFIG, &processConfig) != SSH_OK ||
            ssh_options_set(session, SSH_OPTIONS_HOST, localParams.host) != SSH_OK ||
            ssh_options_set(session, SSH_OPTIONS_PORT, &portOpt) != SSH_OK ||
            ssh_options_set(session, SSH_OPTIONS_USER, localParams.username) != SSH_OK ||
            ssh_options_set(session, SSH_OPTIONS_TIMEOUT, &timeoutSec) != SSH_OK ||
            ssh_options_set(session, SSH_OPTIONS_FD, &sock) != SSH_OK) {
            abortWith(ConnectionState::Failed, "Failed to configure SSH session");
            goto cleanup;
        }
        // SSH_OPTIONS_FD does not transfer ownership. libssh 0.10+ leaves a
        // caller-supplied socket open, so keep sock valid for cleanup below.
    }

    ssh_set_blocking(session, 0);
    {
        const uint32_t startMs = millis();
        int rc = SSH_AGAIN;
        while (rc == SSH_AGAIN) {
            if (isCancelOrDisconnectRequested()) {
                abortWith(ConnectionState::Cancelled, "Cancelled by user");
                goto cleanup;
            }
            if (millis() - startMs >= timeoutMs) {
                abortWith(ConnectionState::Failed, "SSH handshake timed out");
                goto cleanup;
            }
            rc = ssh_connect(session);
            if (rc == SSH_AGAIN) {
                vTaskDelay(pdMS_TO_TICKS(15));
            }
        }
        if (rc != SSH_OK) {
            char errBuf[kErrorTextLen] = {};
            sanitizeErrorMessage(ssh_get_error(session), errBuf, sizeof(errBuf));
            abortWith(ConnectionState::Failed,
                      errBuf[0] ? errBuf : "SSH handshake failed");
            goto cleanup;
        }
    }

    // 4. Extract server public key SHA-256 fingerprint & verify via UI policy
    {
        ssh_key srvPubKey = nullptr;
        if (ssh_get_server_publickey(session, &srvPubKey) != SSH_OK || !srvPubKey) {
            abortWith(ConnectionState::Failed, "Could not read server host key");
            goto cleanup;
        }

        const char* kt = ssh_key_type_to_char(ssh_key_type(srvPubKey));
        unsigned char* hash = nullptr;
        size_t hlen = 0;
        const int hrc = ssh_get_publickey_hash(
            srvPubKey, SSH_PUBLICKEY_HASH_SHA256, &hash, &hlen);
        ssh_key_free(srvPubKey);

        if (hrc < 0 || !hash || hlen != 32) {
            if (hash) ssh_clean_pubkey_hash(&hash);
            abortWith(ConnectionState::Failed, "Failed to hash server host key");
            goto cleanup;
        }

        SshHostKeyInfo keyInfo{};
        formatSha256Hex(hash, keyInfo.fingerprintHex);
        copyBounded(keyInfo.keyType, sizeof(keyInfo.keyType), kt ? kt : "unknown");
        keyInfo.present = true;
        ssh_clean_pubkey_hash(&hash);

        Serial.printf("[ssh] hostkey type=%s sha256=%.16s...\n",
                      keyInfo.keyType, keyInfo.fingerprintHex);

        publishHostKeyAndWait(keyInfo);

        HostKeyReply decision = HostKeyReply::Pending;
        if (!waitHostKeyDecision(120000u, decision)) {
            abortWith(isCancelOrDisconnectRequested() ? ConnectionState::Cancelled
                                                      : ConnectionState::Failed,
                      isCancelOrDisconnectRequested() ? "Cancelled by user"
                                                      : "Host key confirmation timed out");
            goto cleanup;
        }
        if (decision != HostKeyReply::Accept) {
            abortWith(ConnectionState::Failed, "Host key rejected");
            goto cleanup;
        }
    }

    // 5. Password authentication (scrub password immediately after attempt)
    publishState(ConnectionState::Authenticating);
    {
        char localPw[kMaxPasswordLen + 1] = {};
        if (xSemaphoreTake(lock_, pdMS_TO_TICKS(100)) == pdTRUE) {
            copyBounded(localPw, sizeof(localPw), pendingPassword_.c_str());
            pendingPassword_.clear();
            xSemaphoreGive(lock_);
        }

        const uint32_t startMs = millis();
        int authRc = SSH_AUTH_AGAIN;
        while (authRc == SSH_AUTH_AGAIN) {
            if (isCancelOrDisconnectRequested()) {
                secureZeroMemory(localPw, sizeof(localPw));
                abortWith(ConnectionState::Cancelled, "Cancelled by user");
                goto cleanup;
            }
            if (millis() - startMs >= timeoutMs) {
                secureZeroMemory(localPw, sizeof(localPw));
                abortWith(ConnectionState::Failed, "Authentication timed out");
                goto cleanup;
            }
            authRc = ssh_userauth_password(session, nullptr, localPw);
            if (authRc == SSH_AUTH_AGAIN) {
                vTaskDelay(pdMS_TO_TICKS(15));
            }
        }
        // Scrub stack copy immediately regardless of auth result.
        secureZeroMemory(localPw, sizeof(localPw));

        if (authRc != SSH_AUTH_SUCCESS) {
            abortWith(ConnectionState::Failed,
                      authRc == SSH_AUTH_DENIED ? "Authentication denied"
                                                : "Authentication failed");
            goto cleanup;
        }
    }

    // 6. Open channel, allocate PTY with xterm + terminal size, and start shell
    publishState(ConnectionState::OpeningPty);
    ssh_set_blocking(session, 1);

    channel = ssh_channel_new(session);
    if (!channel) {
        abortWith(ConnectionState::Failed, "Failed to allocate SSH channel");
        goto cleanup;
    }
    if (ssh_channel_open_session(channel) != SSH_OK) {
        abortWith(ConnectionState::Failed, "Failed to open SSH session");
        goto cleanup;
    }
    if (ssh_channel_request_pty_size(channel,
                                     localParams.termType[0] ? localParams.termType : "xterm",
                                     static_cast<int>(localParams.cols),
                                     static_cast<int>(localParams.rows)) != SSH_OK) {
        abortWith(ConnectionState::Failed, "PTY allocation failed");
        goto cleanup;
    }
    if (ssh_channel_request_shell(channel) != SSH_OK) {
        abortWith(ConnectionState::Failed, "Shell request failed");
        goto cleanup;
    }

    // 7. Connected streaming loop
    publishState(ConnectionState::Connected);
    Serial.println("[ssh] session connected");

    {
        uint8_t ioBuf[256];
        while (!isCancelOrDisconnectRequested()) {
            bool didWork = false;

            // Check pending resize
            bool doResize = false;
            uint16_t rCols = 0;
            uint16_t rRows = 0;
            size_t txLen = 0;

            if (xSemaphoreTake(lock_, pdMS_TO_TICKS(20)) == pdTRUE) {
                if (resizePending_) {
                    doResize = true;
                    rCols = resizeCols_;
                    rRows = resizeRows_;
                    resizePending_ = false;
                }
                txLen = txRing_.read(ioBuf, sizeof(ioBuf));
                xSemaphoreGive(lock_);
            }

            if (doResize) {
                ssh_channel_change_pty_size(channel, static_cast<int>(rCols), static_cast<int>(rRows));
                didWork = true;
            }

            if (txLen > 0) {
                size_t sent = 0;
                while (sent < txLen) {
                    const int written = ssh_channel_write(
                        channel,
                        ioBuf + sent,
                        static_cast<uint32_t>(txLen - sent));
                    if (written <= 0) {
                        abortWith(ConnectionState::Failed, "Write error on SSH channel");
                        goto cleanup;
                    }
                    sent += static_cast<size_t>(written);
                }
                didWork = true;
            }

            // Read stdout then stderr non-blocking
            for (int isStderr = 0; isStderr <= 1; ++isStderr) {
                const int nread = ssh_channel_read_nonblocking(
                    channel, ioBuf, sizeof(ioBuf), isStderr);
                if (nread > 0) {
                    if (xSemaphoreTake(lock_, pdMS_TO_TICKS(50)) == pdTRUE) {
                        const size_t pushed = rxRing_.write(ioBuf, static_cast<size_t>(nread));
                        rxBytes_ += static_cast<uint32_t>(pushed);
                        xSemaphoreGive(lock_);
                    }
                    didWork = true;
                } else if (nread == SSH_ERROR) {
                    abortWith(ConnectionState::Failed, "Connection lost");
                    goto cleanup;
                }
            }

            if (ssh_channel_is_eof(channel) || ssh_channel_is_closed(channel)) {
                finishedCleanly = true;
                finalState = ConnectionState::Disconnected;
                copyBounded(finalErr, sizeof(finalErr), "Remote host closed session");
                goto cleanup;
            }

            vTaskDelay(pdMS_TO_TICKS(didWork ? 2 : 10));
        }

        // User requested disconnect or cancel
        publishState(ConnectionState::Disconnecting);
        finishedCleanly = true;
        finalState = ConnectionState::Disconnected;
        copyBounded(finalErr, sizeof(finalErr), "Disconnected by user");
    }

cleanup:
    clearSecrets();
    if (channel) {
        if (!ssh_channel_is_closed(channel)) {
            ssh_channel_send_eof(channel);
            ssh_channel_close(channel);
        }
        ssh_channel_free(channel);
        channel = nullptr;
    }
    if (session) {
        if (ssh_is_connected(session)) {
            ssh_disconnect(session);
        }
        ssh_free(session);
        session = nullptr;
    }
    if (sock >= 0) {
        lwip_close(sock);
        sock = -1;
    }

    if (xSemaphoreTake(lock_, pdMS_TO_TICKS(200)) == pdTRUE) {
        workerBusy_ = false;
        state_ = finalState;
        sanitizeErrorMessage(finalErr, errorMsg_, sizeof(errorMsg_));
        ++generation_;
        xSemaphoreGive(lock_);
    }

    Serial.printf("[ssh] ended state=%s clean=%d err=%s\n",
                  connectionStateLabel(finalState),
                  finishedCleanly ? 1 : 0,
                  finalErr);
}

}  // namespace terminal_app
