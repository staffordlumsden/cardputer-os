#pragma once

#include "DocumentStore.h"
#include "EditorTypes.h"
#include "MarkdownParser.h"
#include "ShortcutMap.h"
#include "TextDocument.h"

#include <cstddef>
#include <cstdint>

namespace cardputer_os {
namespace markdown_editor {

enum class MenuItemId : uint8_t {
    NewDoc = 0,
    OpenDoc,
    SaveDoc,
    SaveAsDoc,
    CycleViewMode,
    CycleFontScale,
    ToggleCrt,
    ShortcutsHelp,
    BluetoothPair,
    WifiCast,
    ReturnLauncher,
    Count,
};

enum class InternalQuickAction : uint8_t {
    Mode = 0,
    Save,
    Open,
    Font,
    Bluetooth,
    Cast,
    Menu,
    Exit,
    Count,
};

// Complete hardware-independent editor application state machine.
class EditorSession {
public:
    EditorSession();

    void init(bool externalDisplayReady,
              FontScale initialFontScale = FontScale::Standard25x,
              bool initialCrt = false);

    // Processes one keyboard event and updates dirty flags.
    void handleKey(const EditorKeyEvent& ev, IFileSystem& fs, uint32_t nowMs);

    // Periodic non-blocking update (debounced Dual preview refresh, status timeout).
    void tick(uint32_t nowMs);

    // Explicit view-mode and font-scale transitions preserving cursor/doc/scroll.
    void setViewMode(ViewMode nextMode);
    void togglePreviewMode();
    void toggleDualMode();
    bool decreaseFont();
    bool increaseFont();
    void toggleFocus();

    // Status banner helper.
    void setStatus(const char* text, bool isError, uint32_t nowMs, uint32_t durationMs = 4000);

    // Current active source viewport geometry (External in Edit mode, Internal in
    // Dual mode or Internal-Only fallback).
    ViewportGeometry activeSourceViewport() const;
    size_t& activeSourceScroll();
    size_t activeSourceScroll() const;

    // Document display name ("untitled.md" when unsaved/unnamed).
    void currentDisplayName(char* out, size_t outCap) const;

    // Core shared document & view state.
    TextDocument doc{};
    ViewMode viewMode = ViewMode::Edit;
    FontScale fontScale = FontScale::Standard25x;
    DisplayFocus focus = DisplayFocus::External;
    bool externalReady = true;
    bool crtScanlines = false;  // CLEAN mode is default.
    bool prefsChanged = false;
    bool requestReturnToLauncher = false;
    bool requestBluetoothOverlay = false;
    bool requestToggleCast = false;
    bool btConnected = false;
    bool wifiCastRunning = false;

    // File metadata.
    char currentPath[kMaxPathLen] = {0};
    char currentDir[kMaxPathLen] = "/documents";

    // Independent preserved scroll positions.
    size_t extEditScrollRow = 0;
    size_t intEditScrollRow = 0;
    size_t previewScrollLine = 0;

    // Internal status panel quick-action cursor (used when Internal has focus in
    // Edit or Preview mode).
    uint8_t internalQuickCursor = 0;

    // Modal overlay state.
    UiOverlay overlay = UiOverlay::None;
    PendingAction pendingAction = PendingAction::None;
    uint8_t menuCursor = 0;

    // File browser state.
    BrowserEntry browserEntries[kMaxBrowserEntries]{};
    size_t browserCount = 0;
    size_t browserCursor = 0;
    size_t browserScroll = 0;
    char browserDir[kMaxPathLen] = "/documents";
    FsError browserError = FsError::Ok;

    // Filename input dialog state (Save / Save As).
    char filenameInput[kMaxFilenameLen + 1] = {0};
    size_t filenameLen = 0;
    bool filenameIsSaveAs = false;
    char pendingSavePath[kMaxPathLen] = {0};

    // Confirmation dialog focus (false = CANCEL [default per PHOSPHOR/83], true = CONFIRM).
    bool confirmYesFocused = false;

    // Status message.
    char statusMsg[kMaxStatusLen] = {0};
    bool statusIsError = false;
    uint32_t statusExpiresMs = 0;

    // Dirty redraw flags and Dual-mode preview debounce.
    bool internalDirty = true;
    bool externalDirty = true;
    bool previewRefreshPending = false;
    uint32_t lastEditMs = 0;

private:
    void markAllDirty();
    void reflowCursorAndScroll();
    void syncPreviewToCursor();

    void requestNewDoc(uint32_t nowMs);
    void requestOpenBrowser(IFileSystem& fs, uint32_t nowMs);
    void requestSave(IFileSystem& fs, bool forceSaveAs, uint32_t nowMs);
    void requestReturn(uint32_t nowMs);

    void performNewDoc(uint32_t nowMs);
    void openBrowserNow(IFileSystem& fs, uint32_t nowMs);
    void performSaveToPath(IFileSystem& fs, const char* path, uint32_t nowMs);

    void handleMenuKey(const EditorKeyEvent& ev, IFileSystem& fs, uint32_t nowMs);
    void handleBrowserKey(const EditorKeyEvent& ev, IFileSystem& fs, uint32_t nowMs);
    void handleFilenameKey(const EditorKeyEvent& ev, IFileSystem& fs, uint32_t nowMs);
    void handleConfirmDiscardKey(const EditorKeyEvent& ev, IFileSystem& fs, uint32_t nowMs);
    void handleConfirmOverwriteKey(const EditorKeyEvent& ev, IFileSystem& fs, uint32_t nowMs);
    void handleHelpKey(const EditorKeyEvent& ev);
    void handleInternalQuickNavKey(const EditorKeyEvent& ev, IFileSystem& fs, uint32_t nowMs);
    void handlePreviewNavKey(const EditorKeyEvent& ev, IFileSystem& fs, uint32_t nowMs);
    void handleTextEditKey(const EditorKeyEvent& ev, IFileSystem& fs, uint32_t nowMs);
    bool handleGlobalCommand(EditorCommand cmd, IFileSystem& fs, uint32_t nowMs);
};

}  // namespace markdown_editor
}  // namespace cardputer_os
