#include "TerminalController.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace terminal_app {

namespace {

bool appendCharToField(char* buf, size_t maxLen, char c, bool digitsOnly) {
    const uint8_t u = static_cast<uint8_t>(c);
    if (u < 0x20u || u > 0x7Eu) return false;
    if (digitsOnly && (c < '0' || c > '9')) return false;
    const size_t len = std::strlen(buf);
    if (len >= maxLen) return false;
    buf[len] = c;
    buf[len + 1] = '\0';
    return true;
}

bool backspaceField(char* buf) {
    const size_t len = std::strlen(buf);
    if (len == 0) return false;
    buf[len - 1] = '\0';
    return true;
}

bool isNavUp(const TerminalKeyInput& ev) {
    return ev.action == KeyInputAction::Up ||
           (!ev.ctrl && ev.action == KeyInputAction::Char && ev.ch == ';');
}

bool isNavDown(const TerminalKeyInput& ev) {
    return ev.action == KeyInputAction::Down ||
           (!ev.ctrl && ev.action == KeyInputAction::Char && ev.ch == '.');
}

bool isNavLeft(const TerminalKeyInput& ev) {
    return ev.action == KeyInputAction::Left ||
           (!ev.ctrl && ev.action == KeyInputAction::Char && ev.ch == ',');
}

bool isNavRight(const TerminalKeyInput& ev) {
    return ev.action == KeyInputAction::Right ||
           (!ev.ctrl && ev.action == KeyInputAction::Char && ev.ch == '/');
}

}  // namespace

TerminalController::TerminalController(ISshTransport& transport)
    : transport_(transport), parser_(termBuf_) {
    parser_.setReplyCallback(&TerminalController::onParserReply, this);
}

void TerminalController::onParserReply(const char* data, size_t len, void* ctx) {
    if (!ctx || !data || len == 0) return;
    TerminalController* self = static_cast<TerminalController*>(ctx);
    if (self->connState_ == ConnectionState::Connected) {
        self->transport_.writeInput(reinterpret_cast<const uint8_t*>(data), len);
    }
}

void TerminalController::resetAll() {
    passwordBuf_.clear();
    transport_.clearSecrets();
    termBuf_.reset();
    termBuf_.clearScrollback();
    parser_.reset();
    screen_ = TerminalScreen::ProfileList;
    connState_ = wifiConnected_ ? ConnectionState::Disconnected : ConnectionState::NoWifi;
    selectedProfile_ = 0;
    hasActiveProfile_ = false;
    deleteConfirmArmed_ = false;
    scrollOffset_ = 0;
    internalViewCol_ = 0;
    internalViewRow_ = 0;
    lastError_[0] = '\0';
    statusNotice_[0] = '\0';
    uiDirty_ = true;
}

void TerminalController::setWifiConnected(bool connected) {
    if (wifiConnected_ == connected) return;
    wifiConnected_ = connected;
    if (!wifiConnected_) {
        if (connState_ == ConnectionState::Disconnected ||
            connState_ == ConnectionState::Failed ||
            connState_ == ConnectionState::Cancelled) {
            connState_ = ConnectionState::NoWifi;
        }
    } else {
        if (connState_ == ConnectionState::NoWifi) {
            connState_ = ConnectionState::Disconnected;
        }
    }
    uiDirty_ = true;
}

void TerminalController::setExternalDisplayReady(bool ready) {
    externalDisplayReady_ = ready;
    syncTerminalGeometry(connState_ == ConnectionState::Connected);
}

int TerminalController::activeTermCols() const {
    return externalDisplayReady_ ? externalVisibleCols(settings_.textScale)
                                 : internalVisibleCols(settings_.textScale);
}

int TerminalController::activeTermRows() const {
    return externalDisplayReady_ ? externalVisibleRows(settings_.textScale)
                                 : internalVisibleRows(settings_.textScale);
}

const HostProfile* TerminalController::activeProfile() const {
    if (!hasActiveProfile_) return nullptr;
    return profiles_.at(activeProfileIndex_);
}

void TerminalController::setScreen(TerminalScreen next) {
    if (screen_ != next) {
        screen_ = next;
        deleteConfirmArmed_ = false;
        mismatchReplaceArmed_ = false;
        uiDirty_ = true;
        if (next == TerminalScreen::Terminal) {
            termBuf_.markAllDirty();
        }
    }
}

void TerminalController::setNotice(const char* msg) {
    copyBounded(statusNotice_, sizeof(statusNotice_), msg ? msg : "");
    uiDirty_ = true;
}

void TerminalController::updateInternalViewportToCursor() {
    const int cr = termBuf_.cursorRow();
    const int cc = termBuf_.cursorCol();
    const int visibleCols = internalVisibleCols(settings_.textScale);
    const int visibleRows = internalVisibleRows(settings_.textScale);
    const int maxCol = std::max(0, termBuf_.cols() - visibleCols);
    const int maxRow = std::max(0, termBuf_.rows() - visibleRows);
    if (cc < internalViewCol_) {
        internalViewCol_ = cc;
    } else if (cc >= internalViewCol_ + visibleCols) {
        internalViewCol_ = cc - visibleCols + 1;
    }
    if (internalViewCol_ < 0) internalViewCol_ = 0;
    if (internalViewCol_ > maxCol) {
        internalViewCol_ = maxCol;
    }

    if (cr < internalViewRow_) {
        internalViewRow_ = cr;
    } else if (cr >= internalViewRow_ + visibleRows) {
        internalViewRow_ = cr - visibleRows + 1;
    }
    if (internalViewRow_ < 0) internalViewRow_ = 0;
    if (internalViewRow_ > maxRow) {
        internalViewRow_ = maxRow;
    }
}

void TerminalController::syncTerminalGeometry(bool notifyRemote) {
    const int targetCols = activeTermCols();
    const int targetRows = activeTermRows();
    const bool changed = (termBuf_.cols() != targetCols || termBuf_.rows() != targetRows);
    termBuf_.resize(targetCols, targetRows);
    if (scrollOffset_ > termBuf_.scrollbackCount()) {
        scrollOffset_ = termBuf_.scrollbackCount();
    }
    updateInternalViewportToCursor();
    if (notifyRemote && changed && connState_ == ConnectionState::Connected) {
        transport_.requestResize(static_cast<uint16_t>(targetCols),
                                 static_cast<uint16_t>(targetRows));
    }
    if (changed) {
        termBuf_.markAllDirty();
        uiDirty_ = true;
    }
}

void TerminalController::changeTextScale(int delta) {
    const int current = static_cast<int>(clampTextScale(settings_.textScale));
    const int requested = current + delta;
    const int next = std::max(static_cast<int>(kMinTextScale),
                              std::min(static_cast<int>(kMaxTextScale), requested));
    if (next == current) return;

    settings_.textScale = static_cast<uint8_t>(next);
    syncTerminalGeometry(true);
    persistenceDirty_ = true;
    termBuf_.markAllDirty();
    uiDirty_ = true;
}

uint32_t TerminalController::connectElapsedSeconds(uint32_t nowMs) const {
    if (nowMs < connectStartedMs_) return 0;
    return (nowMs - connectStartedMs_) / 1000u;
}

bool TerminalController::consumeExitToLauncherRequested() {
    const bool v = exitToLauncherRequested_;
    exitToLauncherRequested_ = false;
    return v;
}

bool TerminalController::consumeToggleFocusRequested() {
    const bool v = toggleFocusRequested_;
    toggleFocusRequested_ = false;
    return v;
}

bool TerminalController::consumePersistenceDirty() {
    const bool v = persistenceDirty_;
    persistenceDirty_ = false;
    return v;
}

bool TerminalController::consumeUiDirty() {
    const bool v = uiDirty_;
    uiDirty_ = false;
    return v;
}

const char* TerminalController::localMenuLabel(size_t index, char* buf, size_t cap) const {
    switch (index) {
        case 0: copyBounded(buf, cap, "DISCONNECT SESSION"); break;
        case 1: copyBounded(buf, cap, "RECONNECT HOST"); break;
        case 2: copyBounded(buf, cap, "PROFILE LIST"); break;
        case 3: copyBounded(buf, cap, "RETURN TO ADV CONSOLE"); break;
        case 4: copyBounded(buf, cap, "CLEAR LOCAL SCROLLBACK"); break;
        case 5: copyBounded(buf, cap, "RESET TERMINAL STATE"); break;
        case 6:
            std::snprintf(buf, cap, "LOCAL ECHO: %s", settings_.localEcho ? "ON" : "OFF");
            break;
        case 7:
            std::snprintf(buf, cap, "BACKSPACE: %s",
                          settings_.backspaceMode == BackspaceMode::Del ? "DEL (0x7F)" : "BS (0x08)");
            break;
        case 8: copyBounded(buf, cap, "CONNECTION & HOST KEY"); break;
        default: copyBounded(buf, cap, ""); break;
    }
    return buf;
}

void TerminalController::openNewProfileEditor() {
    draft_ = ProfileEditDraft{};
    draft_.isNew = true;
    draft_.focusedField = 0;
    draft_.buttonChoice = 0;
    copyBounded(draft_.port, sizeof(draft_.port), "22");
    setScreen(TerminalScreen::ProfileEdit);
}

void TerminalController::openEditProfileEditor(size_t index) {
    const HostProfile* p = profiles_.at(index);
    if (!p) return;
    draft_ = ProfileEditDraft{};
    draft_.isNew = false;
    draft_.editIndex = index;
    draft_.focusedField = 0;
    draft_.buttonChoice = 0;
    copyBounded(draft_.name, sizeof(draft_.name), p->name);
    copyBounded(draft_.host, sizeof(draft_.host), p->host);
    std::snprintf(draft_.port, sizeof(draft_.port), "%u", static_cast<unsigned>(p->port));
    copyBounded(draft_.username, sizeof(draft_.username), p->username);
    copyBounded(draft_.pinnedFingerprint, sizeof(draft_.pinnedFingerprint), p->pinnedFingerprint);
    copyBounded(draft_.keyType, sizeof(draft_.keyType), p->keyType);
    setScreen(TerminalScreen::ProfileEdit);
}

void TerminalController::openPasswordPromptForActive() {
    passwordBuf_.clear();
    statusNotice_[0] = '\0';
    lastError_[0] = '\0';
    setScreen(TerminalScreen::PasswordPrompt);
}

void TerminalController::beginConnectWithEnteredPassword(uint32_t nowMs) {
    const HostProfile* p = activeProfile();
    if (!p) {
        passwordBuf_.clear();
        setScreen(TerminalScreen::ProfileList);
        return;
    }
    if (!wifiConnected_) {
        passwordBuf_.clear();
        connState_ = ConnectionState::NoWifi;
        copyBounded(lastError_, sizeof(lastError_), "Wi-Fi not connected");
        errorChoice_ = 1;  // PROFILES
        setScreen(TerminalScreen::ConnectionError);
        return;
    }

    syncTerminalGeometry(false);

    SshConnectParams params{};
    copyBounded(params.host, sizeof(params.host), p->host);
    params.port = p->port;
    copyBounded(params.username, sizeof(params.username), p->username);
    copyBounded(params.password, sizeof(params.password), passwordBuf_.c_str());
    copyBounded(params.termType, sizeof(params.termType), "xterm");
    params.cols = static_cast<uint16_t>(activeTermCols());
    params.rows = static_cast<uint16_t>(activeTermRows());
    params.timeoutMs = settings_.connectTimeoutMs;

    // Immediately scrub UI password buffer after copying into connect params.
    passwordBuf_.clear();

    hostKeyPromptHandled_ = false;
    pendingHostKey_ = SshHostKeyInfo{};
    connectStartedMs_ = nowMs;
    lastError_[0] = '\0';

    const bool started = transport_.startConnect(params);
    params.wipeSecrets();

    if (!started) {
        connState_ = ConnectionState::Failed;
        copyBounded(lastError_, sizeof(lastError_), "Failed to start SSH worker");
        errorChoice_ = 0;
        setScreen(TerminalScreen::ConnectionError);
        return;
    }

    connState_ = ConnectionState::Resolving;
    setScreen(TerminalScreen::Connecting);
}

void TerminalController::handleKey(const TerminalKeyInput& ev, uint32_t nowMs) {
    if (ev.action == KeyInputAction::None) return;

    switch (screen_) {
        case TerminalScreen::ProfileList:
            handleProfileListKey(ev);
            break;
        case TerminalScreen::ProfileEdit:
            handleProfileEditKey(ev);
            break;
        case TerminalScreen::PasswordPrompt:
            handlePasswordPromptKey(ev, nowMs);
            break;
        case TerminalScreen::HostKeyFirstUse:
            handleHostKeyFirstUseKey(ev);
            break;
        case TerminalScreen::HostKeyMismatch:
            handleHostKeyMismatchKey(ev);
            break;
        case TerminalScreen::Connecting:
            handleConnectingKey(ev);
            break;
        case TerminalScreen::Terminal:
            handleTerminalKey(ev);
            break;
        case TerminalScreen::LocalMenu:
            handleLocalMenuKey(ev, nowMs);
            break;
        case TerminalScreen::HostDetails:
            handleHostDetailsKey(ev);
            break;
        case TerminalScreen::ConnectionError:
            handleConnectionErrorKey(ev);
            break;
    }
}

void TerminalController::handleProfileListKey(const TerminalKeyInput& ev) {
    const size_t totalRows = profiles_.count() + (profiles_.full() ? 0 : 1);

    if (ev.action == KeyInputAction::Tab && !ev.isRepeat) {
        toggleFocusRequested_ = true;
        uiDirty_ = true;
        return;
    }
    if (ev.action == KeyInputAction::Esc ||
        (!ev.ctrl && ev.action == KeyInputAction::Char && (ev.ch == 'q' || ev.ch == 'Q'))) {
        if (!ev.isRepeat) {
            passwordBuf_.clear();
            transport_.requestDisconnect();
            transport_.clearSecrets();
            exitToLauncherRequested_ = true;
        }
        return;
    }

    if (isNavUp(ev)) {
        deleteConfirmArmed_ = false;
        if (selectedProfile_ > 0) {
            --selectedProfile_;
            uiDirty_ = true;
        }
        return;
    }
    if (isNavDown(ev)) {
        deleteConfirmArmed_ = false;
        if (selectedProfile_ + 1 < totalRows) {
            ++selectedProfile_;
            uiDirty_ = true;
        }
        return;
    }

    if (!ev.ctrl && ev.action == KeyInputAction::Char && (ev.ch == 'n' || ev.ch == 'N')) {
        if (!ev.isRepeat && !profiles_.full()) {
            openNewProfileEditor();
        }
        return;
    }

    if (!ev.ctrl && ev.action == KeyInputAction::Char && (ev.ch == 'e' || ev.ch == 'E')) {
        if (!ev.isRepeat && selectedProfile_ < profiles_.count()) {
            openEditProfileEditor(selectedProfile_);
        }
        return;
    }

    if (!ev.ctrl && ev.action == KeyInputAction::Char && (ev.ch == 'd' || ev.ch == 'D')) {
        if (!ev.isRepeat && selectedProfile_ < profiles_.count()) {
            if (!deleteConfirmArmed_) {
                deleteConfirmArmed_ = true;
                setNotice("PRESS D AGAIN TO DELETE");
            } else {
                profiles_.remove(selectedProfile_);
                if (selectedProfile_ >= profiles_.count() && selectedProfile_ > 0) {
                    --selectedProfile_;
                }
                deleteConfirmArmed_ = false;
                persistenceDirty_ = true;
                setNotice("PROFILE DELETED");
            }
        }
        return;
    }

    if (ev.action == KeyInputAction::Enter && !ev.isRepeat) {
        deleteConfirmArmed_ = false;
        if (selectedProfile_ == profiles_.count()) {
            openNewProfileEditor();
        } else if (selectedProfile_ < profiles_.count()) {
            activeProfileIndex_ = selectedProfile_;
            hasActiveProfile_ = true;
            if (!wifiConnected_) {
                connState_ = ConnectionState::NoWifi;
                copyBounded(lastError_, sizeof(lastError_), "Configure Wi-Fi in ADV Console");
                errorChoice_ = 1;
                setScreen(TerminalScreen::ConnectionError);
            } else {
                openPasswordPromptForActive();
            }
        }
    }
}

void TerminalController::handleProfileEditKey(const TerminalKeyInput& ev) {
    if (ev.action == KeyInputAction::Esc && !ev.isRepeat) {
        setScreen(TerminalScreen::ProfileList);
        return;
    }
    if (ev.action == KeyInputAction::Tab && !ev.isRepeat) {
        draft_.focusedField = (draft_.focusedField + 1) % 6;
        uiDirty_ = true;
        return;
    }
    if (ev.action == KeyInputAction::Up) {
        if (draft_.focusedField > 0) {
            --draft_.focusedField;
            uiDirty_ = true;
        }
        return;
    }
    if (ev.action == KeyInputAction::Down) {
        if (draft_.focusedField < 5) {
            ++draft_.focusedField;
            uiDirty_ = true;
        }
        return;
    }

    if (draft_.focusedField == 5) {
        if (isNavLeft(ev) || isNavRight(ev)) {
            draft_.buttonChoice = 1 - draft_.buttonChoice;
            uiDirty_ = true;
            return;
        }
        if (ev.action == KeyInputAction::Enter && !ev.isRepeat) {
            if (draft_.buttonChoice == 1) {
                setScreen(TerminalScreen::ProfileList);
                return;
            }
            uint16_t portNum = 0;
            if (!parsePortString(draft_.port, portNum)) {
                copyBounded(draft_.errorMsg, sizeof(draft_.errorMsg), "Port must be 1-65535");
                uiDirty_ = true;
                return;
            }
            HostProfile candidate{};
            copyBounded(candidate.name, sizeof(candidate.name), draft_.name);
            copyBounded(candidate.host, sizeof(candidate.host), draft_.host);
            candidate.port = portNum;
            copyBounded(candidate.username, sizeof(candidate.username), draft_.username);
            candidate.authMode = AuthMode::Password;
            copyBounded(candidate.pinnedFingerprint, sizeof(candidate.pinnedFingerprint), draft_.pinnedFingerprint);
            copyBounded(candidate.keyType, sizeof(candidate.keyType), draft_.keyType);

            bool ok = false;
            if (draft_.isNew) {
                ok = profiles_.add(candidate, draft_.errorMsg, sizeof(draft_.errorMsg));
                if (ok) selectedProfile_ = profiles_.count() - 1;
            } else {
                ok = profiles_.update(draft_.editIndex, candidate, draft_.errorMsg, sizeof(draft_.errorMsg));
                if (ok) selectedProfile_ = draft_.editIndex;
            }
            if (ok) {
                persistenceDirty_ = true;
                setNotice(draft_.isNew ? "PROFILE SAVED" : "PROFILE UPDATED");
                setScreen(TerminalScreen::ProfileList);
            } else {
                uiDirty_ = true;
            }
        }
        return;
    }

    if (draft_.focusedField == 4) {
        if ((ev.action == KeyInputAction::Back || ev.action == KeyInputAction::Enter) && !ev.isRepeat) {
            if (draft_.pinnedFingerprint[0] != '\0') {
                draft_.pinnedFingerprint[0] = '\0';
                draft_.keyType[0] = '\0';
                uiDirty_ = true;
            } else if (ev.action == KeyInputAction::Enter) {
                draft_.focusedField = 5;
                uiDirty_ = true;
            }
        }
        return;
    }

    if (ev.action == KeyInputAction::Enter && !ev.isRepeat) {
        if (draft_.focusedField < 5) {
            ++draft_.focusedField;
            uiDirty_ = true;
        }
        return;
    }

    if (ev.action == KeyInputAction::Back) {
        bool changed = false;
        if (draft_.focusedField == 0) changed = backspaceField(draft_.name);
        else if (draft_.focusedField == 1) changed = backspaceField(draft_.host);
        else if (draft_.focusedField == 2) changed = backspaceField(draft_.port);
        else if (draft_.focusedField == 3) changed = backspaceField(draft_.username);
        if (changed) {
            draft_.errorMsg[0] = '\0';
            uiDirty_ = true;
        }
        return;
    }

    if (ev.action == KeyInputAction::Char && !ev.ctrl) {
        bool changed = false;
        if (draft_.focusedField == 0) changed = appendCharToField(draft_.name, kMaxNameLen, ev.ch, false);
        else if (draft_.focusedField == 1) changed = appendCharToField(draft_.host, kMaxHostLen, ev.ch, false);
        else if (draft_.focusedField == 2) changed = appendCharToField(draft_.port, 5, ev.ch, true);
        else if (draft_.focusedField == 3) changed = appendCharToField(draft_.username, kMaxUserLen, ev.ch, false);
        if (changed) {
            draft_.errorMsg[0] = '\0';
            uiDirty_ = true;
        }
    }
}

void TerminalController::handlePasswordPromptKey(const TerminalKeyInput& ev, uint32_t nowMs) {
    if (ev.action == KeyInputAction::Esc && !ev.isRepeat) {
        passwordBuf_.clear();
        setScreen(TerminalScreen::ProfileList);
        return;
    }
    if (ev.action == KeyInputAction::Tab && !ev.isRepeat) {
        toggleFocusRequested_ = true;
        uiDirty_ = true;
        return;
    }
    if (ev.action == KeyInputAction::Back) {
        if (passwordBuf_.backspace()) {
            uiDirty_ = true;
        }
        return;
    }
    if (ev.action == KeyInputAction::Enter && !ev.isRepeat) {
        beginConnectWithEnteredPassword(nowMs);
        return;
    }
    if (ev.action == KeyInputAction::Char && !ev.ctrl) {
        if (passwordBuf_.append(ev.ch)) {
            uiDirty_ = true;
        }
    }
}

void TerminalController::handleHostKeyFirstUseKey(const TerminalKeyInput& ev) {
    if (ev.action == KeyInputAction::Tab && !ev.isRepeat) {
        toggleFocusRequested_ = true;
        uiDirty_ = true;
        return;
    }
    if (ev.action == KeyInputAction::Esc && !ev.isRepeat) {
        transport_.respondHostKey(HostKeyReply::Reject);
        connState_ = ConnectionState::Failed;
        copyBounded(lastError_, sizeof(lastError_), "Host key rejected");
        errorChoice_ = 1;
        setScreen(TerminalScreen::ConnectionError);
        return;
    }
    if (isNavLeft(ev) || isNavRight(ev)) {
        dialogChoice_ = 1 - dialogChoice_;
        uiDirty_ = true;
        return;
    }
    if (ev.action == KeyInputAction::Enter && !ev.isRepeat) {
        if (dialogChoice_ == 1) {
            if (hasActiveProfile_) {
                profiles_.pinFingerprint(activeProfileIndex_,
                                         pendingHostKey_.fingerprintHex,
                                         pendingHostKey_.keyType);
                persistenceDirty_ = true;
            }
            transport_.respondHostKey(HostKeyReply::Accept);
            connState_ = ConnectionState::Authenticating;
            setScreen(TerminalScreen::Connecting);
        } else {
            transport_.respondHostKey(HostKeyReply::Reject);
            connState_ = ConnectionState::Failed;
            copyBounded(lastError_, sizeof(lastError_), "Host key rejected");
            errorChoice_ = 1;
            setScreen(TerminalScreen::ConnectionError);
        }
    }
}

void TerminalController::handleHostKeyMismatchKey(const TerminalKeyInput& ev) {
    if (ev.action == KeyInputAction::Tab && !ev.isRepeat) {
        toggleFocusRequested_ = true;
        uiDirty_ = true;
        return;
    }
    if (ev.action == KeyInputAction::Esc && !ev.isRepeat) {
        transport_.respondHostKey(HostKeyReply::Reject);
        connState_ = ConnectionState::Failed;
        copyBounded(lastError_, sizeof(lastError_), "Host key mismatch rejected");
        errorChoice_ = 1;
        setScreen(TerminalScreen::ConnectionError);
        return;
    }
    if (isNavLeft(ev) || isNavRight(ev)) {
        dialogChoice_ = 1 - dialogChoice_;
        mismatchReplaceArmed_ = false;
        uiDirty_ = true;
        return;
    }
    if (ev.action == KeyInputAction::Enter && !ev.isRepeat) {
        if (dialogChoice_ == 0) {
            transport_.respondHostKey(HostKeyReply::Reject);
            connState_ = ConnectionState::Failed;
            copyBounded(lastError_, sizeof(lastError_), "Host key mismatch rejected");
            errorChoice_ = 1;
            setScreen(TerminalScreen::ConnectionError);
            return;
        }
        // Require explicit second confirmation before overwriting a pinned host key.
        if (!mismatchReplaceArmed_) {
            mismatchReplaceArmed_ = true;
            uiDirty_ = true;
            return;
        }
        if (hasActiveProfile_) {
            profiles_.pinFingerprint(activeProfileIndex_,
                                     pendingHostKey_.fingerprintHex,
                                     pendingHostKey_.keyType);
            persistenceDirty_ = true;
        }
        mismatchReplaceArmed_ = false;
        transport_.respondHostKey(HostKeyReply::Accept);
        connState_ = ConnectionState::Authenticating;
        setScreen(TerminalScreen::Connecting);
    }
}

void TerminalController::handleConnectingKey(const TerminalKeyInput& ev) {
    if (ev.action == KeyInputAction::Tab && !ev.isRepeat) {
        toggleFocusRequested_ = true;
        uiDirty_ = true;
        return;
    }
    if (ev.action == KeyInputAction::Esc && !ev.isRepeat) {
        transport_.requestCancel();
        connState_ = ConnectionState::Cancelled;
        copyBounded(lastError_, sizeof(lastError_), "Cancelled by user");
        errorChoice_ = 1;
        setScreen(TerminalScreen::ConnectionError);
    }
}

void TerminalController::handleTerminalKey(const TerminalKeyInput& ev) {
    const EncodedKeyOutput encoded = KeyEncoder::encodeTerminalKey(
        ev, settings_, termBuf_.appCursorKeys(), termBuf_.altScreenActive());

    if (encoded.localAction == LocalKeyAction::TextSmaller) {
        changeTextScale(-1);
        return;
    }
    if (encoded.localAction == LocalKeyAction::TextLarger) {
        changeTextScale(1);
        return;
    }

    // When viewing local scrollback, consume navigation keys locally without sending to host.
    if (scrollOffset_ > 0) {
        if (ev.action == KeyInputAction::Enter && (ev.fn || ev.ctrl) && !ev.isRepeat) {
            localMenuCursor_ = 0;
            setScreen(TerminalScreen::LocalMenu);
            return;
        }
        if (ev.action == KeyInputAction::Tab && (ev.fn || ev.ctrl) && !ev.isRepeat) {
            toggleFocusRequested_ = true;
            uiDirty_ = true;
            return;
        }
        if (ev.action == KeyInputAction::Esc && !ev.isRepeat) {
            scrollOffset_ = 0;
            termBuf_.markAllDirty();
            uiDirty_ = true;
            return;
        }
        if (ev.action == KeyInputAction::Up) {
            const size_t step = ev.ctrl ? 4 : 2;
            const size_t maxOff = termBuf_.scrollbackCount();
            scrollOffset_ = std::min(maxOff, scrollOffset_ + step);
            termBuf_.markAllDirty();
            uiDirty_ = true;
            return;
        }
        if (ev.action == KeyInputAction::Down) {
            const size_t step = ev.ctrl ? 4 : 2;
            scrollOffset_ = (scrollOffset_ > step) ? (scrollOffset_ - step) : 0;
            termBuf_.markAllDirty();
            uiDirty_ = true;
            return;
        }
        return;
    }

    if (encoded.localAction == LocalKeyAction::OpenLocalMenu) {
        localMenuCursor_ = 0;
        setScreen(TerminalScreen::LocalMenu);
        return;
    }
    if (encoded.localAction == LocalKeyAction::ToggleFocus) {
        toggleFocusRequested_ = true;
        uiDirty_ = true;
        return;
    }
    if (encoded.localAction == LocalKeyAction::ScrollUp) {
        const size_t maxOff = termBuf_.scrollbackCount();
        if (maxOff > 0) {
            scrollOffset_ = std::min(maxOff, scrollOffset_ + 2);
            termBuf_.markAllDirty();
            uiDirty_ = true;
        }
        return;
    }
    if (encoded.localAction == LocalKeyAction::ScrollDown) {
        if (scrollOffset_ > 0) {
            scrollOffset_ = (scrollOffset_ > 2) ? (scrollOffset_ - 2) : 0;
            termBuf_.markAllDirty();
            uiDirty_ = true;
        }
        return;
    }
    if (encoded.localAction == LocalKeyAction::PanLeft) {
        if (internalViewCol_ > 0) {
            internalViewCol_ = std::max(0, internalViewCol_ - 4);
            uiDirty_ = true;
        }
        return;
    }
    if (encoded.localAction == LocalKeyAction::PanRight) {
        const int maxCol = std::max(0, termBuf_.cols() - internalVisibleCols(settings_.textScale));
        if (internalViewCol_ < maxCol) {
            internalViewCol_ = std::min(maxCol, internalViewCol_ + 4);
            uiDirty_ = true;
        }
        return;
    }

    if (encoded.length > 0 && connState_ == ConnectionState::Connected) {
        transport_.writeInput(encoded.bytes, encoded.length);
        if (settings_.localEcho) {
            for (size_t i = 0; i < encoded.length; ++i) {
                const uint8_t b = encoded.bytes[i];
                if (b == 0x7Fu || b == 0x08u) {
                    termBuf_.backspace();
                } else if (b == '\r') {
                    termBuf_.carriageReturn();
                    termBuf_.lineFeed();
                } else if (b >= 0x20u && b <= 0x7Eu) {
                    termBuf_.putChar(static_cast<char>(b));
                }
            }
            updateInternalViewportToCursor();
            uiDirty_ = true;
        }
    }
}

void TerminalController::handleLocalMenuKey(const TerminalKeyInput& ev, uint32_t /*nowMs*/) {
    if (ev.action == KeyInputAction::Tab && !ev.isRepeat) {
        toggleFocusRequested_ = true;
        uiDirty_ = true;
        return;
    }
    if ((ev.action == KeyInputAction::Esc ||
         (ev.action == KeyInputAction::Enter && (ev.fn || ev.ctrl))) &&
        !ev.isRepeat) {
        setScreen(TerminalScreen::Terminal);
        return;
    }
    if (isNavUp(ev)) {
        if (localMenuCursor_ > 0) {
            --localMenuCursor_;
            uiDirty_ = true;
        }
        return;
    }
    if (isNavDown(ev)) {
        if (localMenuCursor_ + 1 < static_cast<int>(kLocalMenuItemCount)) {
            ++localMenuCursor_;
            uiDirty_ = true;
        }
        return;
    }
    if (ev.action == KeyInputAction::Enter && !ev.isRepeat) {
        switch (localMenuCursor_) {
            case 0:  // DISCONNECT
                transport_.requestDisconnect();
                connState_ = ConnectionState::Disconnected;
                copyBounded(lastError_, sizeof(lastError_), "Disconnected by user");
                errorChoice_ = 0;
                setScreen(TerminalScreen::ConnectionError);
                break;
            case 1:  // RECONNECT
                transport_.requestDisconnect();
                openPasswordPromptForActive();
                break;
            case 2:  // PROFILE LIST
                transport_.requestDisconnect();
                connState_ = wifiConnected_ ? ConnectionState::Disconnected : ConnectionState::NoWifi;
                setScreen(TerminalScreen::ProfileList);
                break;
            case 3:  // RETURN TO ADV CONSOLE
                passwordBuf_.clear();
                transport_.requestDisconnect();
                transport_.clearSecrets();
                exitToLauncherRequested_ = true;
                break;
            case 4:  // CLEAR LOCAL SCROLLBACK
                termBuf_.clearScrollback();
                scrollOffset_ = 0;
                setNotice("SCROLLBACK CLEARED");
                setScreen(TerminalScreen::Terminal);
                break;
            case 5:  // RESET TERMINAL STATE
                termBuf_.reset();
                parser_.reset();
                scrollOffset_ = 0;
                internalViewCol_ = 0;
                internalViewRow_ = 0;
                setNotice("TERMINAL RESET");
                setScreen(TerminalScreen::Terminal);
                break;
            case 6:  // TOGGLE LOCAL ECHO
                settings_.localEcho = !settings_.localEcho;
                persistenceDirty_ = true;
                uiDirty_ = true;
                break;
            case 7:  // CHANGE BACKSPACE MODE
                settings_.backspaceMode = (settings_.backspaceMode == BackspaceMode::Del)
                                              ? BackspaceMode::Bs
                                              : BackspaceMode::Del;
                persistenceDirty_ = true;
                uiDirty_ = true;
                break;
            case 8:  // HOST & KEY DETAILS
                setScreen(TerminalScreen::HostDetails);
                break;
            default:
                break;
        }
    }
}

void TerminalController::handleHostDetailsKey(const TerminalKeyInput& ev) {
    if (ev.action == KeyInputAction::Tab && !ev.isRepeat) {
        toggleFocusRequested_ = true;
        uiDirty_ = true;
        return;
    }
    if ((ev.action == KeyInputAction::Esc || ev.action == KeyInputAction::Enter) && !ev.isRepeat) {
        setScreen(TerminalScreen::LocalMenu);
    }
}

void TerminalController::handleConnectionErrorKey(const TerminalKeyInput& ev) {
    if (ev.action == KeyInputAction::Tab && !ev.isRepeat) {
        toggleFocusRequested_ = true;
        uiDirty_ = true;
        return;
    }
    if (ev.action == KeyInputAction::Esc && !ev.isRepeat) {
        setScreen(TerminalScreen::ProfileList);
        return;
    }
    if (isNavLeft(ev) || isNavUp(ev)) {
        if (errorChoice_ > 0) {
            --errorChoice_;
            uiDirty_ = true;
        }
        return;
    }
    if (isNavRight(ev) || isNavDown(ev)) {
        if (errorChoice_ < 2) {
            ++errorChoice_;
            uiDirty_ = true;
        }
        return;
    }
    if (ev.action == KeyInputAction::Enter && !ev.isRepeat) {
        if (errorChoice_ == 0) {
            if (hasActiveProfile_ && wifiConnected_) {
                openPasswordPromptForActive();
            } else {
                setNotice(wifiConnected_ ? "SELECT A PROFILE FIRST" : "WI-FI NOT CONNECTED");
            }
        } else if (errorChoice_ == 1) {
            setScreen(TerminalScreen::ProfileList);
        } else {
            passwordBuf_.clear();
            transport_.requestDisconnect();
            transport_.clearSecrets();
            exitToLauncherRequested_ = true;
        }
    }
}

void TerminalController::handleTransportStateTransition(const SshTransportSnapshot& snap) {
    connState_ = snap.state;
    if (snap.errorMsg[0] != '\0') {
        copyBounded(lastError_, sizeof(lastError_), snap.errorMsg);
    }

    if (snap.state == ConnectionState::HostVerification && !hostKeyPromptHandled_) {
        hostKeyPromptHandled_ = true;
        pendingHostKey_ = snap.hostKey;
        const HostProfile* p = activeProfile();
        const HostKeyCheckResult verdict =
            evaluateHostKey(p ? p->pinnedFingerprint : "", snap.hostKey.fingerprintHex);

        if (verdict == HostKeyCheckResult::Match) {
            transport_.respondHostKey(HostKeyReply::Accept);
            connState_ = ConnectionState::Authenticating;
            uiDirty_ = true;
        } else if (verdict == HostKeyCheckResult::FirstUse) {
            dialogChoice_ = 0;  // Safe default: REJECT
            setScreen(TerminalScreen::HostKeyFirstUse);
        } else if (verdict == HostKeyCheckResult::Mismatch) {
            dialogChoice_ = 0;  // Safe default: REJECT
            mismatchReplaceArmed_ = false;
            setScreen(TerminalScreen::HostKeyMismatch);
        } else {
            transport_.respondHostKey(HostKeyReply::Reject);
            connState_ = ConnectionState::Failed;
            copyBounded(lastError_, sizeof(lastError_), "Invalid server host key");
            errorChoice_ = 1;
            setScreen(TerminalScreen::ConnectionError);
        }
        return;
    }

    if (snap.state == ConnectionState::Connected && screen_ == TerminalScreen::Connecting) {
        termBuf_.reset();
        // Keep terminal history scoped to one SSH session. Without this clear,
        // a newly connected host can expose scrollback from the prior host.
        termBuf_.clearScrollback();
        parser_.reset();
        scrollOffset_ = 0;
        internalViewCol_ = 0;
        internalViewRow_ = 0;
        syncTerminalGeometry(false);
        if (const HostProfile* p = activeProfile()) {
            termBuf_.setTitle(p->name);
        }
        setScreen(TerminalScreen::Terminal);
        return;
    }

    if (isConnectionTerminalState(snap.state) &&
        (screen_ == TerminalScreen::Connecting ||
         screen_ == TerminalScreen::Terminal ||
         screen_ == TerminalScreen::LocalMenu ||
         screen_ == TerminalScreen::HostDetails ||
         screen_ == TerminalScreen::HostKeyFirstUse ||
         screen_ == TerminalScreen::HostKeyMismatch)) {
        errorChoice_ = (snap.state == ConnectionState::Failed || snap.state == ConnectionState::Disconnected)
                           ? 0
                           : 1;
        setScreen(TerminalScreen::ConnectionError);
        return;
    }

    uiDirty_ = true;
}

void TerminalController::tick(uint32_t /*nowMs*/) {
    const SshTransportSnapshot snap = transport_.snapshot();
    lastSnap_ = snap;

    if (snap.generation != lastObservedGeneration_) {
        lastObservedGeneration_ = snap.generation;
        handleTransportStateTransition(snap);
    }

    if (connState_ == ConnectionState::Connected) {
        uint8_t chunk[128];
        size_t totalDrained = 0;
        while (totalDrained < kMaxRxDrainPerTick) {
            const size_t want = std::min(sizeof(chunk), kMaxRxDrainPerTick - totalDrained);
            const size_t got = transport_.readOutput(chunk, want);
            if (got == 0) break;
            parser_.feed(chunk, got);
            totalDrained += got;
        }
        if (totalDrained > 0) {
            updateInternalViewportToCursor();
            uiDirty_ = true;
        }
    }
}

}  // namespace terminal_app
