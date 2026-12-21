#include "ConnectionState.h"

namespace terminal_app {

const char* connectionStateLabel(ConnectionState state) {
    switch (state) {
        case ConnectionState::NoWifi: return "NO WI-FI";
        case ConnectionState::Resolving: return "RESOLVING";
        case ConnectionState::Connecting: return "CONNECTING";
        case ConnectionState::SshHandshake: return "SSH HANDSHAKE";
        case ConnectionState::HostVerification: return "HOST VERIFY";
        case ConnectionState::Authenticating: return "AUTHENTICATING";
        case ConnectionState::OpeningPty: return "OPENING PTY";
        case ConnectionState::Connected: return "CONNECTED";
        case ConnectionState::Disconnecting: return "DISCONNECTING";
        case ConnectionState::Disconnected: return "DISCONNECTED";
        case ConnectionState::Failed: return "FAILED";
        case ConnectionState::Cancelled: return "CANCELLED";
        default: return "UNKNOWN";
    }
}

const char* connectionStateTag(ConnectionState state) {
    switch (state) {
        case ConnectionState::Connected: return "[OK]";
        case ConnectionState::NoWifi:
        case ConnectionState::HostVerification:
        case ConnectionState::Cancelled: return "[!]";
        case ConnectionState::Failed: return "[ERR]";
        default: return "[--]";
    }
}

bool isConnectionInProgress(ConnectionState state) {
    switch (state) {
        case ConnectionState::Resolving:
        case ConnectionState::Connecting:
        case ConnectionState::SshHandshake:
        case ConnectionState::HostVerification:
        case ConnectionState::Authenticating:
        case ConnectionState::OpeningPty:
        case ConnectionState::Disconnecting:
            return true;
        default:
            return false;
    }
}

bool isConnectionTerminalState(ConnectionState state) {
    return state == ConnectionState::Disconnected ||
           state == ConnectionState::Failed ||
           state == ConnectionState::Cancelled ||
           state == ConnectionState::NoWifi;
}

void ConnectionStateMachine::setWifiAvailable(bool available) {
    if (!available) {
        if (state_ == ConnectionState::Disconnected ||
            state_ == ConnectionState::Failed ||
            state_ == ConnectionState::Cancelled) {
            state_ = ConnectionState::NoWifi;
        }
    } else {
        if (state_ == ConnectionState::NoWifi) {
            state_ = ConnectionState::Disconnected;
            lastError_[0] = '\0';
        }
    }
}

bool ConnectionStateMachine::canStartConnect() const {
    return state_ == ConnectionState::Disconnected ||
           state_ == ConnectionState::Failed ||
           state_ == ConnectionState::Cancelled;
}

bool ConnectionStateMachine::isValidTransition(ConnectionState from, ConnectionState to) {
    if (from == to) return true;

    switch (from) {
        case ConnectionState::NoWifi:
            return to == ConnectionState::Disconnected;
        case ConnectionState::Disconnected:
        case ConnectionState::Failed:
        case ConnectionState::Cancelled:
            return to == ConnectionState::Resolving ||
                   to == ConnectionState::NoWifi ||
                   to == ConnectionState::Disconnected;
        case ConnectionState::Resolving:
            return to == ConnectionState::Connecting ||
                   to == ConnectionState::Failed ||
                   to == ConnectionState::Cancelled ||
                   to == ConnectionState::Disconnecting;
        case ConnectionState::Connecting:
            return to == ConnectionState::SshHandshake ||
                   to == ConnectionState::Failed ||
                   to == ConnectionState::Cancelled ||
                   to == ConnectionState::Disconnecting;
        case ConnectionState::SshHandshake:
            return to == ConnectionState::HostVerification ||
                   to == ConnectionState::Failed ||
                   to == ConnectionState::Cancelled ||
                   to == ConnectionState::Disconnecting;
        case ConnectionState::HostVerification:
            return to == ConnectionState::Authenticating ||
                   to == ConnectionState::Failed ||
                   to == ConnectionState::Cancelled ||
                   to == ConnectionState::Disconnecting;
        case ConnectionState::Authenticating:
            return to == ConnectionState::OpeningPty ||
                   to == ConnectionState::Failed ||
                   to == ConnectionState::Cancelled ||
                   to == ConnectionState::Disconnecting;
        case ConnectionState::OpeningPty:
            return to == ConnectionState::Connected ||
                   to == ConnectionState::Failed ||
                   to == ConnectionState::Cancelled ||
                   to == ConnectionState::Disconnecting;
        case ConnectionState::Connected:
            return to == ConnectionState::Disconnecting ||
                   to == ConnectionState::Disconnected ||
                   to == ConnectionState::Failed;
        case ConnectionState::Disconnecting:
            return to == ConnectionState::Disconnected ||
                   to == ConnectionState::Cancelled ||
                   to == ConnectionState::Failed;
        default:
            return false;
    }
}

bool ConnectionStateMachine::transitionTo(ConnectionState next, const char* errorMsg) {
    if (!isValidTransition(state_, next)) {
        return false;
    }
    state_ = next;
    if (errorMsg && errorMsg[0] != '\0') {
        copyBounded(lastError_, sizeof(lastError_), errorMsg);
    } else if (next == ConnectionState::Resolving || next == ConnectionState::Connected) {
        lastError_[0] = '\0';
    }
    return true;
}

void ConnectionStateMachine::resetToDisconnected() {
    state_ = ConnectionState::Disconnected;
    lastError_[0] = '\0';
}

}  // namespace terminal_app
