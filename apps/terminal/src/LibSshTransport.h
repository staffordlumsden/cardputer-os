#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "PasswordBuffer.h"
#include "RingBuffer.h"
#include "SshTransport.h"

namespace terminal_app {

// Bounded FreeRTOS-backed libssh client transport for ESP32-S3.
// Keeps DNS, TCP, SSH handshake, authentication, and stream I/O off the UI loop.
class LibSshTransport : public ISshTransport {
public:
    static constexpr uint32_t kWorkerStackBytes = 28672;
    static constexpr UBaseType_t kWorkerPriority = 1;
    static constexpr BaseType_t kWorkerCore = 0;

    LibSshTransport();
    ~LibSshTransport() override;

    bool begin();

    // ISshTransport
    bool startConnect(const SshConnectParams& params) override;
    void respondHostKey(HostKeyReply reply) override;
    void requestCancel() override;
    void requestDisconnect() override;
    size_t writeInput(const uint8_t* data, size_t len) override;
    size_t readOutput(uint8_t* out, size_t maxLen) override;
    bool requestResize(uint16_t cols, uint16_t rows) override;
    SshTransportSnapshot snapshot() const override;
    void clearSecrets() override;

private:
    static void workerEntry(void* arg);
    void workerLoop();
    void runSession();

    void publishState(ConnectionState next, const char* errorMsg = nullptr);
    void publishHostKeyAndWait(const SshHostKeyInfo& keyInfo);
    bool isCancelOrDisconnectRequested() const;
    bool waitHostKeyDecision(uint32_t timeoutMs, HostKeyReply& outReply);
    int connectTcpWithCancel(const char* host, uint16_t port, uint32_t timeoutMs,
                             char* errOut, size_t errCap);

    mutable SemaphoreHandle_t lock_ = nullptr;
    TaskHandle_t workerTask_ = nullptr;
    bool initialized_ = false;
    bool workerBusy_ = false;

    ConnectionState state_ = ConnectionState::Disconnected;
    SshHostKeyInfo hostKey_{};
    char errorMsg_[kErrorTextLen] = {};
    uint32_t rxBytes_ = 0;
    uint32_t txBytes_ = 0;
    uint32_t generation_ = 0;

    SshConnectParams activeParams_{};
    PasswordBuffer<kMaxPasswordLen> pendingPassword_{};

    HostKeyReply hostKeyReply_ = HostKeyReply::Pending;
    bool cancelRequested_ = false;
    bool disconnectRequested_ = false;
    bool resizePending_ = false;
    uint16_t resizeCols_ = static_cast<uint16_t>(kTermCols);
    uint16_t resizeRows_ = static_cast<uint16_t>(kTermRows);

    FixedByteRing<kRxRingCapacity> rxRing_{};
    FixedByteRing<kTxRingCapacity> txRing_{};
};

}  // namespace terminal_app
