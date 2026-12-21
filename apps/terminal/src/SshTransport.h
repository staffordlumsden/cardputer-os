#pragma once

#include <cstddef>
#include <cstdint>
#include "ConnectionState.h"
#include "TerminalTypes.h"

namespace terminal_app {

struct SshConnectParams {
    char host[kMaxHostLen + 1] = {};
    uint16_t port = 22;
    char username[kMaxUserLen + 1] = {};
    char password[kMaxPasswordLen + 1] = {};
    char termType[16] = "xterm";
    uint16_t cols = static_cast<uint16_t>(kTermCols);
    uint16_t rows = static_cast<uint16_t>(kTermRows);
    uint32_t timeoutMs = 15000;

    void wipeSecrets() {
        secureZeroMemory(password, sizeof(password));
    }
};

struct SshHostKeyInfo {
    char fingerprintHex[kFingerprintHexLen + 1] = {};
    char keyType[kKeyTypeLen + 1] = {};
    bool present = false;
};

enum class HostKeyReply : uint8_t {
    Pending = 0,
    Accept,
    Reject,
};

struct SshTransportSnapshot {
    ConnectionState state = ConnectionState::Disconnected;
    SshHostKeyInfo hostKey{};
    char errorMsg[kErrorTextLen] = {};
    uint32_t rxBytes = 0;
    uint32_t txBytes = 0;
    uint32_t rxDropped = 0;
    uint32_t txDropped = 0;
    uint32_t generation = 0;
};

class ISshTransport {
public:
    virtual ~ISshTransport() = default;

    // Copies connection parameters (including password) into the transport's
    // internal storage; caller should immediately call params.wipeSecrets().
    virtual bool startConnect(const SshConnectParams& params) = 0;

    // Supplies user/policy verdict while in ConnectionState::HostVerification.
    virtual void respondHostKey(HostKeyReply reply) = 0;

    // Requests cancellation of an in-flight connection or clean disconnect.
    virtual void requestCancel() = 0;
    virtual void requestDisconnect() = 0;

    // Non-blocking bounded I/O queues between UI and SSH worker.
    virtual size_t writeInput(const uint8_t* data, size_t len) = 0;
    virtual size_t readOutput(uint8_t* out, size_t maxLen) = 0;

    virtual bool requestResize(uint16_t cols, uint16_t rows) = 0;
    virtual SshTransportSnapshot snapshot() const = 0;
    virtual void clearSecrets() = 0;
};

}  // namespace terminal_app
