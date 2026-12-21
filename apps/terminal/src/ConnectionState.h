#pragma once

#include <cstddef>
#include <cstdint>
#include "TerminalTypes.h"

namespace terminal_app {

enum class ConnectionState : uint8_t {
    NoWifi = 0,
    Resolving,
    Connecting,
    SshHandshake,
    HostVerification,
    Authenticating,
    OpeningPty,
    Connected,
    Disconnecting,
    Disconnected,
    Failed,
    Cancelled,
};

const char* connectionStateLabel(ConnectionState state);
const char* connectionStateTag(ConnectionState state);
bool isConnectionInProgress(ConnectionState state);
bool isConnectionTerminalState(ConnectionState state);

class ConnectionStateMachine {
public:
    ConnectionState state() const { return state_; }
    const char* lastError() const { return lastError_; }

    // Synchronizes Wi-Fi readiness without triggering automatic reconnects.
    void setWifiAvailable(bool available);

    bool canStartConnect() const;
    bool transitionTo(ConnectionState next, const char* errorMsg = nullptr);
    void resetToDisconnected();

private:
    static bool isValidTransition(ConnectionState from, ConnectionState to);

    ConnectionState state_ = ConnectionState::NoWifi;
    char lastError_[kErrorTextLen] = {};
};

}  // namespace terminal_app
