#pragma once

#include <cstddef>
#include <cstdint>
#include "PasswordBuffer.h"
#include "RingBuffer.h"
#include "SshTransport.h"

namespace terminal_app {

// Deterministic host-testable SSH transport implementing ISshTransport.
class MockSshTransport : public ISshTransport {
public:
    void setSimulatedServerKey(const char* fingerprintHex, const char* keyType);
    void setExpectedPassword(const char* password);
    void setFailAtStage(ConnectionState failStage, const char* errorMsg);
    void clearFailStage();

    // Advance simulated connection handshake one stage per call.
    void stepHandshake();
    // Advance until either HostVerification, Connected, Failed, or Cancelled.
    void advanceUntilBlocked();

    // Inject remote SSH stdout/stderr bytes into RX ring buffer.
    size_t injectRemoteOutput(const uint8_t* data, size_t len);
    size_t injectRemoteText(const char* text);

    // Drain bytes sent from UI -> mock remote server.
    size_t drainCapturedInput(uint8_t* out, size_t maxLen);

    // Simulate remote peer closing connection cleanly or with error.
    void simulateRemoteClose(bool error, const char* errorMsg = nullptr);

    // Inspection helpers for unit tests.
    bool passwordBufferIsAllZero() const;
    uint16_t lastResizeCols() const { return lastResizeCols_; }
    uint16_t lastResizeRows() const { return lastResizeRows_; }
    uint32_t connectCount() const { return connectCount_; }

    // ISshTransport implementation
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
    ConnectionStateMachine fsm_{};
    SshHostKeyInfo serverKey_{};
    SshHostKeyInfo presentedKey_{};
    char expectedPassword_[kMaxPasswordLen + 1] = {};
    bool checkExpectedPassword_ = false;

    bool hasFailStage_ = false;
    ConnectionState failStage_ = ConnectionState::Failed;
    char failMsg_[kErrorTextLen] = {};

    PasswordBuffer<kMaxPasswordLen> pendingPassword_{};
    HostKeyReply hostKeyReply_ = HostKeyReply::Pending;
    bool cancelRequested_ = false;

    FixedByteRing<kRxRingCapacity> rxRing_{};
    FixedByteRing<kTxRingCapacity> txRing_{};
    uint32_t rxBytes_ = 0;
    uint32_t txBytes_ = 0;
    uint32_t generation_ = 0;
    uint16_t lastResizeCols_ = 0;
    uint16_t lastResizeRows_ = 0;
    uint32_t connectCount_ = 0;
};

}  // namespace terminal_app
