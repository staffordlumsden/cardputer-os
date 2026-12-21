#include "MockSshTransport.h"

#include <cstring>
#include "HostProfile.h"

namespace terminal_app {

void MockSshTransport::setSimulatedServerKey(const char* fingerprintHex, const char* keyType) {
    normalizeSha256Hex(fingerprintHex, serverKey_.fingerprintHex);
    copyBounded(serverKey_.keyType, sizeof(serverKey_.keyType), keyType ? keyType : "ssh-ed25519");
    serverKey_.present = (serverKey_.fingerprintHex[0] != '\0');
}

void MockSshTransport::setExpectedPassword(const char* password) {
    copyBounded(expectedPassword_, sizeof(expectedPassword_), password ? password : "");
    checkExpectedPassword_ = true;
}

void MockSshTransport::setFailAtStage(ConnectionState failStage, const char* errorMsg) {
    hasFailStage_ = true;
    failStage_ = failStage;
    copyBounded(failMsg_, sizeof(failMsg_), errorMsg ? errorMsg : "Simulated failure");
}

void MockSshTransport::clearFailStage() {
    hasFailStage_ = false;
    failMsg_[0] = '\0';
}

bool MockSshTransport::startConnect(const SshConnectParams& params) {
    fsm_.resetToDisconnected();
    rxRing_.clear();
    txRing_.clear();
    rxBytes_ = 0;
    txBytes_ = 0;
    presentedKey_ = SshHostKeyInfo{};
    hostKeyReply_ = HostKeyReply::Pending;
    cancelRequested_ = false;
    pendingPassword_.setFrom(params.password);
    lastResizeCols_ = params.cols;
    lastResizeRows_ = params.rows;
    ++connectCount_;
    ++generation_;
    return fsm_.transitionTo(ConnectionState::Resolving);
}

void MockSshTransport::respondHostKey(HostKeyReply reply) {
    if (fsm_.state() != ConnectionState::HostVerification) return;
    hostKeyReply_ = reply;
    if (reply == HostKeyReply::Reject) {
        clearSecrets();
        fsm_.transitionTo(ConnectionState::Failed, "Host key rejected");
        ++generation_;
    } else if (reply == HostKeyReply::Accept) {
        fsm_.transitionTo(ConnectionState::Authenticating);
        ++generation_;
    }
}

void MockSshTransport::requestCancel() {
    cancelRequested_ = true;
    clearSecrets();
    if (isConnectionInProgress(fsm_.state()) || fsm_.state() == ConnectionState::Connected) {
        fsm_.transitionTo(ConnectionState::Cancelled, "Cancelled by user");
        ++generation_;
    }
}

void MockSshTransport::requestDisconnect() {
    clearSecrets();
    if (fsm_.state() == ConnectionState::Connected || isConnectionInProgress(fsm_.state())) {
        fsm_.transitionTo(ConnectionState::Disconnecting);
        fsm_.transitionTo(ConnectionState::Disconnected, "Disconnected");
        ++generation_;
    }
}

void MockSshTransport::stepHandshake() {
    const ConnectionState s = fsm_.state();
    if (cancelRequested_) {
        clearSecrets();
        fsm_.transitionTo(ConnectionState::Cancelled, "Cancelled by user");
        ++generation_;
        return;
    }

    if (hasFailStage_ && s == failStage_) {
        clearSecrets();
        fsm_.transitionTo(ConnectionState::Failed, failMsg_);
        ++generation_;
        return;
    }

    switch (s) {
        case ConnectionState::Resolving:
            fsm_.transitionTo(ConnectionState::Connecting);
            ++generation_;
            break;
        case ConnectionState::Connecting:
            fsm_.transitionTo(ConnectionState::SshHandshake);
            ++generation_;
            break;
        case ConnectionState::SshHandshake:
            presentedKey_ = serverKey_;
            fsm_.transitionTo(ConnectionState::HostVerification);
            ++generation_;
            break;
        case ConnectionState::HostVerification:
            if (hostKeyReply_ == HostKeyReply::Accept) {
                fsm_.transitionTo(ConnectionState::Authenticating);
                ++generation_;
            } else if (hostKeyReply_ == HostKeyReply::Reject) {
                clearSecrets();
                fsm_.transitionTo(ConnectionState::Failed, "Host key rejected");
                ++generation_;
            }
            break;
        case ConnectionState::Authenticating: {
            bool authOk = true;
            if (checkExpectedPassword_) {
                authOk = (std::strcmp(pendingPassword_.c_str(), expectedPassword_) == 0);
            }
            // Clear password immediately after authentication attempt.
            clearSecrets();
            if (!authOk) {
                fsm_.transitionTo(ConnectionState::Failed, "Authentication failed");
            } else {
                fsm_.transitionTo(ConnectionState::OpeningPty);
            }
            ++generation_;
            break;
        }
        case ConnectionState::OpeningPty:
            fsm_.transitionTo(ConnectionState::Connected);
            ++generation_;
            break;
        default:
            break;
    }
}

void MockSshTransport::advanceUntilBlocked() {
    for (int i = 0; i < 16; ++i) {
        const ConnectionState before = fsm_.state();
        if (before == ConnectionState::HostVerification && hostKeyReply_ == HostKeyReply::Pending) {
            break;
        }
        if (before == ConnectionState::Connected || isConnectionTerminalState(before)) {
            break;
        }
        stepHandshake();
        if (fsm_.state() == before) break;
    }
}

size_t MockSshTransport::injectRemoteOutput(const uint8_t* data, size_t len) {
    const size_t n = rxRing_.write(data, len);
    rxBytes_ += static_cast<uint32_t>(n);
    return n;
}

size_t MockSshTransport::injectRemoteText(const char* text) {
    if (!text) return 0;
    return injectRemoteOutput(reinterpret_cast<const uint8_t*>(text), std::strlen(text));
}

size_t MockSshTransport::drainCapturedInput(uint8_t* out, size_t maxLen) {
    return txRing_.read(out, maxLen);
}

void MockSshTransport::simulateRemoteClose(bool error, const char* errorMsg) {
    clearSecrets();
    if (error) {
        fsm_.transitionTo(ConnectionState::Failed, errorMsg ? errorMsg : "Connection lost");
    } else {
        fsm_.transitionTo(ConnectionState::Disconnected, errorMsg ? errorMsg : "Remote host closed session");
    }
    ++generation_;
}

size_t MockSshTransport::writeInput(const uint8_t* data, size_t len) {
    if (fsm_.state() != ConnectionState::Connected) return 0;
    const size_t n = txRing_.write(data, len);
    txBytes_ += static_cast<uint32_t>(n);
    return n;
}

size_t MockSshTransport::readOutput(uint8_t* out, size_t maxLen) {
    return rxRing_.read(out, maxLen);
}

bool MockSshTransport::requestResize(uint16_t cols, uint16_t rows) {
    if (fsm_.state() != ConnectionState::Connected) return false;
    lastResizeCols_ = cols;
    lastResizeRows_ = rows;
    return true;
}

SshTransportSnapshot MockSshTransport::snapshot() const {
    SshTransportSnapshot snap{};
    snap.state = fsm_.state();
    snap.hostKey = presentedKey_;
    copyBounded(snap.errorMsg, sizeof(snap.errorMsg), fsm_.lastError());
    snap.rxBytes = rxBytes_;
    snap.txBytes = txBytes_;
    snap.rxDropped = rxRing_.droppedBytes();
    snap.txDropped = txRing_.droppedBytes();
    snap.generation = generation_;
    return snap;
}

void MockSshTransport::clearSecrets() {
    pendingPassword_.clear();
}

bool MockSshTransport::passwordBufferIsAllZero() const {
    const char* raw = pendingPassword_.rawStorage();
    const size_t sz = pendingPassword_.rawStorageSize();
    for (size_t i = 0; i < sz; ++i) {
        if (raw[i] != '\0') return false;
    }
    return true;
}

}  // namespace terminal_app
