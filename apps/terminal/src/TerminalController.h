#pragma once

#include <cstddef>
#include <cstdint>
#include "AnsiParser.h"
#include "ConnectionState.h"
#include "HostProfile.h"
#include "KeyEncoder.h"
#include "PasswordBuffer.h"
#include "SshTransport.h"
#include "TerminalBuffer.h"
#include "TerminalTypes.h"

namespace terminal_app {

enum class TerminalScreen : uint8_t {
    ProfileList = 0,
    ProfileEdit,
    PasswordPrompt,
    HostKeyFirstUse,
    HostKeyMismatch,
    Connecting,
    Terminal,
    LocalMenu,
    HostDetails,
    ConnectionError,
};

struct ProfileEditDraft {
    bool isNew = true;
    size_t editIndex = 0;
    int focusedField = 0;  // 0=name, 1=host, 2=port, 3=user, 4=key, 5=buttons
    int buttonChoice = 0;  // 0=SAVE, 1=CANCEL
    char name[kMaxNameLen + 1] = {};
    char host[kMaxHostLen + 1] = {};
    char port[6] = "22";
    char username[kMaxUserLen + 1] = {};
    char pinnedFingerprint[kFingerprintHexLen + 1] = {};
    char keyType[kKeyTypeLen + 1] = {};
    char errorMsg[kErrorTextLen] = {};
};

class TerminalController {
public:
    static constexpr size_t kLocalMenuItemCount = 9;
    static constexpr size_t kMaxRxDrainPerTick = 512;

    explicit TerminalController(ISshTransport& transport);

    void resetAll();
    void setWifiConnected(bool connected);
    bool wifiConnected() const { return wifiConnected_; }
    void setExternalDisplayReady(bool ready);
    bool externalDisplayReady() const { return externalDisplayReady_; }
    int activeTermCols() const;
    int activeTermRows() const;

    void handleKey(const TerminalKeyInput& ev, uint32_t nowMs);
    void tick(uint32_t nowMs);

    // State accessors for renderer and persistence layer
    TerminalScreen screen() const { return screen_; }
    ConnectionState connectionState() const { return connState_; }
    const char* lastError() const { return lastError_; }
    const char* statusNotice() const { return statusNotice_; }

    ProfileCatalog& profiles() { return profiles_; }
    const ProfileCatalog& profiles() const { return profiles_; }
    TerminalSettings& settings() { return settings_; }
    const TerminalSettings& settings() const { return settings_; }

    TerminalBuffer& terminalBuffer() { return termBuf_; }
    const TerminalBuffer& terminalBuffer() const { return termBuf_; }

    size_t selectedProfileIndex() const { return selectedProfile_; }
    const HostProfile* activeProfile() const;
    const ProfileEditDraft& editDraft() const { return draft_; }
    const PasswordBuffer<kMaxPasswordLen>& passwordBuffer() const { return passwordBuf_; }

    int dialogChoice() const { return dialogChoice_; }
    bool mismatchReplaceArmed() const { return mismatchReplaceArmed_; }
    int localMenuCursor() const { return localMenuCursor_; }
    int errorChoice() const { return errorChoice_; }
    bool deleteConfirmArmed() const { return deleteConfirmArmed_; }

    size_t scrollOffset() const { return scrollOffset_; }
    int internalViewCol() const { return internalViewCol_; }
    int internalViewRow() const { return internalViewRow_; }
    uint32_t connectElapsedSeconds(uint32_t nowMs) const;

    const SshTransportSnapshot& lastSnapshot() const { return lastSnap_; }
    const SshHostKeyInfo& pendingHostKey() const { return pendingHostKey_; }

    // One-shot flags consumed by platform shell (main.cpp)
    bool consumeExitToLauncherRequested();
    bool consumeToggleFocusRequested();
    bool consumePersistenceDirty();
    bool consumeUiDirty();
    bool uiDirty() const { return uiDirty_; }
    void markUiDirty() { uiDirty_ = true; }

    const char* localMenuLabel(size_t index, char* buf, size_t cap) const;

private:
    static void onParserReply(const char* data, size_t len, void* ctx);

    void setScreen(TerminalScreen next);
    void setNotice(const char* msg);
    void updateInternalViewportToCursor();
    void syncTerminalGeometry(bool notifyRemote);
    void changeTextScale(int delta);

    void handleProfileListKey(const TerminalKeyInput& ev);
    void handleProfileEditKey(const TerminalKeyInput& ev);
    void handlePasswordPromptKey(const TerminalKeyInput& ev, uint32_t nowMs);
    void handleHostKeyFirstUseKey(const TerminalKeyInput& ev);
    void handleHostKeyMismatchKey(const TerminalKeyInput& ev);
    void handleConnectingKey(const TerminalKeyInput& ev);
    void handleTerminalKey(const TerminalKeyInput& ev);
    void handleLocalMenuKey(const TerminalKeyInput& ev, uint32_t nowMs);
    void handleHostDetailsKey(const TerminalKeyInput& ev);
    void handleConnectionErrorKey(const TerminalKeyInput& ev);

    void openNewProfileEditor();
    void openEditProfileEditor(size_t index);
    void openPasswordPromptForActive();
    void beginConnectWithEnteredPassword(uint32_t nowMs);
    void handleTransportStateTransition(const SshTransportSnapshot& snap);

    ISshTransport& transport_;
    ProfileCatalog profiles_{};
    TerminalSettings settings_{};
    TerminalBuffer termBuf_{};
    AnsiParser parser_;

    TerminalScreen screen_ = TerminalScreen::ProfileList;
    ConnectionState connState_ = ConnectionState::NoWifi;
    bool wifiConnected_ = false;
    bool externalDisplayReady_ = true;

    size_t selectedProfile_ = 0;  // 0..count-1 are profiles, count == "+ ADD HOST"
    size_t activeProfileIndex_ = 0;
    bool hasActiveProfile_ = false;
    bool deleteConfirmArmed_ = false;

    ProfileEditDraft draft_{};
    PasswordBuffer<kMaxPasswordLen> passwordBuf_{};
    SshHostKeyInfo pendingHostKey_{};
    bool hostKeyPromptHandled_ = false;

    int dialogChoice_ = 0;          // 0 = REJECT (safe default), 1 = ACCEPT / REPLACE
    bool mismatchReplaceArmed_ = false;
    int localMenuCursor_ = 0;
    int errorChoice_ = 0;           // 0 = RECONNECT, 1 = PROFILES, 2 = LAUNCHER

    size_t scrollOffset_ = 0;
    int internalViewCol_ = 0;
    int internalViewRow_ = 0;

    uint32_t connectStartedMs_ = 0;
    SshTransportSnapshot lastSnap_{};
    uint32_t lastObservedGeneration_ = 0;

    char lastError_[kErrorTextLen] = {};
    char statusNotice_[kErrorTextLen] = {};

    bool exitToLauncherRequested_ = false;
    bool toggleFocusRequested_ = false;
    bool persistenceDirty_ = false;
    bool uiDirty_ = true;
};

}  // namespace terminal_app
