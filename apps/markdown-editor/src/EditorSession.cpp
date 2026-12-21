#include "EditorSession.h"

#include "PathSafety.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace cardputer_os {
namespace markdown_editor {

EditorSession::EditorSession() {
    init(true, FontScale::Standard25x, false);
}

void EditorSession::init(bool externalDisplayReady,
                         FontScale initialFontScale,
                         bool initialCrt) {
    doc.clear();
    externalReady = externalDisplayReady;
    fontScale = initialFontScale;
    crtScanlines = initialCrt;
    viewMode = ViewMode::Edit;
    focus = externalReady ? DisplayFocus::External : DisplayFocus::Internal;
    prefsChanged = false;
    requestReturnToLauncher = false;

    currentPath[0] = '\0';
    std::strcpy(currentDir, kDocumentsRoot);
    std::strcpy(browserDir, kDocumentsRoot);

    extEditScrollRow = 0;
    intEditScrollRow = 0;
    previewScrollLine = 0;
    internalQuickCursor = 0;

    overlay = UiOverlay::None;
    pendingAction = PendingAction::None;
    menuCursor = 0;
    browserCount = 0;
    browserCursor = 0;
    browserScroll = 0;
    browserError = FsError::Ok;
    filenameInput[0] = '\0';
    filenameLen = 0;
    filenameIsSaveAs = false;
    pendingSavePath[0] = '\0';
    confirmYesFocused = false;

    statusMsg[0] = '\0';
    statusIsError = false;
    statusExpiresMs = 0;
    previewRefreshPending = false;
    lastEditMs = 0;
    markAllDirty();
}

void EditorSession::markAllDirty() {
    internalDirty = true;
    externalDirty = true;
}

void EditorSession::setStatus(const char* text,
                              bool isError,
                              uint32_t nowMs,
                              uint32_t durationMs) {
    if (!text) {
        statusMsg[0] = '\0';
        statusIsError = false;
        statusExpiresMs = 0;
    } else {
        std::strncpy(statusMsg, text, sizeof(statusMsg) - 1);
        statusMsg[sizeof(statusMsg) - 1] = '\0';
        statusIsError = isError;
        statusExpiresMs = nowMs + durationMs;
    }
    markAllDirty();
}

ViewportGeometry EditorSession::activeSourceViewport() const {
    const bool useExternal = externalReady && (viewMode == ViewMode::Edit);
    return computeViewportGeometry(useExternal, fontScale);
}

size_t& EditorSession::activeSourceScroll() {
    const bool useExternal = externalReady && (viewMode == ViewMode::Edit);
    return useExternal ? extEditScrollRow : intEditScrollRow;
}

size_t EditorSession::activeSourceScroll() const {
    const bool useExternal = externalReady && (viewMode == ViewMode::Edit);
    return useExternal ? extEditScrollRow : intEditScrollRow;
}

void EditorSession::currentDisplayName(char* out, size_t outCap) const {
    if (!out || outCap == 0) return;
    if (currentPath[0] == '\0') {
        std::strncpy(out, "untitled.md", outCap - 1);
        out[outCap - 1] = '\0';
        return;
    }
    extractBasename(currentPath, out, outCap);
}

void EditorSession::reflowCursorAndScroll() {
    const ViewportGeometry extVg = computeViewportGeometry(true, fontScale);
    const CursorVisualPos extPos = doc.computeCursorVisual(extVg.cols);
    TextDocument::clampScrollToCursor(extEditScrollRow, extPos.visualRow,
                                      extVg.rows, extPos.totalVisualRows);

    const ViewportGeometry intVg = computeViewportGeometry(false, fontScale);
    const CursorVisualPos intPos = doc.computeCursorVisual(intVg.cols);
    TextDocument::clampScrollToCursor(intEditScrollRow, intPos.visualRow,
                                      intVg.rows, intPos.totalVisualRows);
}

void EditorSession::syncPreviewToCursor() {
    const uint16_t widthPx = externalReady ? 306 : 226;
    const FontScale previewScale = externalReady ? fontScale : internalMinFontScale(fontScale);
    const size_t srcLine = doc.cursorLogicalLine();
    const PreviewLayoutSummary sum = MarkdownLayout::collectVisibleLines(
        doc.data(), doc.length(), widthPx, previewScale, 0, 0, nullptr, srcLine);
    if (sum.totalLines == 0) {
        previewScrollLine = 0;
        return;
    }
    if (previewScrollLine >= sum.totalLines) {
        previewScrollLine = sum.totalLines - 1;
    }
}

void EditorSession::setViewMode(ViewMode nextMode) {
    if (!externalReady && nextMode == ViewMode::Dual) {
        // Dual mode requires both screens; fall back gracefully to Edit.
        nextMode = ViewMode::Edit;
    }
    if (viewMode == nextMode) return;
    viewMode = nextMode;

    if (externalReady) {
        if (viewMode == ViewMode::Dual) {
            // In Dual mode, internal screen hosts live editing, external hosts preview.
            focus = DisplayFocus::Internal;
        } else {
            focus = DisplayFocus::External;
        }
    } else {
        focus = DisplayFocus::Internal;
    }

    reflowCursorAndScroll();
    syncPreviewToCursor();
    previewRefreshPending = false;
    markAllDirty();
}

void EditorSession::togglePreviewMode() {
    if (viewMode == ViewMode::Preview) {
        setViewMode(ViewMode::Edit);
    } else {
        setViewMode(ViewMode::Preview);
    }
}

void EditorSession::toggleDualMode() {
    if (!externalReady) {
        return;
    }
    if (viewMode == ViewMode::Dual) {
        setViewMode(ViewMode::Edit);
    } else {
        setViewMode(ViewMode::Dual);
    }
}

bool EditorSession::decreaseFont() {
    const FontScale next = decreaseFontScale(fontScale);
    if (next == fontScale) return false;
    fontScale = next;
    prefsChanged = true;
    reflowCursorAndScroll();
    syncPreviewToCursor();
    markAllDirty();
    return true;
}

bool EditorSession::increaseFont() {
    const FontScale next = increaseFontScale(fontScale);
    if (next == fontScale) return false;
    fontScale = next;
    prefsChanged = true;
    reflowCursorAndScroll();
    syncPreviewToCursor();
    markAllDirty();
    return true;
}

void EditorSession::toggleFocus() {
    if (!externalReady) {
        focus = DisplayFocus::Internal;
        internalDirty = true;
        return;
    }
    focus = (focus == DisplayFocus::Internal) ? DisplayFocus::External
                                              : DisplayFocus::Internal;
    markAllDirty();
}

void EditorSession::performNewDoc(uint32_t nowMs) {
    doc.clear();
    currentPath[0] = '\0';
    extEditScrollRow = 0;
    intEditScrollRow = 0;
    previewScrollLine = 0;
    overlay = UiOverlay::None;
    pendingAction = PendingAction::None;
    setStatus("NEW DOCUMENT", false, nowMs, 2500);
}

void EditorSession::requestNewDoc(uint32_t nowMs) {
    if (doc.modified()) {
        pendingAction = PendingAction::NewDoc;
        confirmYesFocused = false;  // Default destructive action is Cancel.
        overlay = UiOverlay::ConfirmDiscard;
        markAllDirty();
        return;
    }
    performNewDoc(nowMs);
}

void EditorSession::openBrowserNow(IFileSystem& fs, uint32_t nowMs) {
    overlay = UiOverlay::FileBrowser;
    pendingAction = PendingAction::None;
    browserCursor = 0;
    browserScroll = 0;
    browserError = DocumentStore::listDirectory(fs, browserDir, browserEntries,
                                                kMaxBrowserEntries, browserCount);
    if (browserError != FsError::Ok) {
        setStatus(fsErrorMessage(browserError), true, nowMs, 5000);
    }
    markAllDirty();
}

void EditorSession::requestOpenBrowser(IFileSystem& fs, uint32_t nowMs) {
    if (doc.modified()) {
        pendingAction = PendingAction::OpenBrowser;
        confirmYesFocused = false;
        overlay = UiOverlay::ConfirmDiscard;
        markAllDirty();
        return;
    }
    openBrowserNow(fs, nowMs);
}

void EditorSession::performSaveToPath(IFileSystem& fs, const char* path, uint32_t nowMs) {
    const FsError err = DocumentStore::saveDocument(fs, path, doc);
    if (err != FsError::Ok) {
        // Never discard document contents or clear modified flag on save error.
        setStatus(fsErrorMessage(err), true, nowMs, 6000);
        return;
    }
    std::strncpy(currentPath, path, sizeof(currentPath) - 1);
    currentPath[sizeof(currentPath) - 1] = '\0';

    // Update currentDir to saved document's folder.
    const char* slash = std::strrchr(currentPath, '/');
    if (slash && slash > currentPath) {
        const size_t dLen = static_cast<size_t>(slash - currentPath);
        char dirCandidate[kMaxPathLen + 1];
        if (dLen < sizeof(dirCandidate)) {
            std::memcpy(dirCandidate, currentPath, dLen);
            dirCandidate[dLen] = '\0';
            normalizeDocumentDir(dirCandidate, currentDir, sizeof(currentDir));
            std::strcpy(browserDir, currentDir);
        }
    }

    doc.setModified(false);
    overlay = UiOverlay::None;

    char base[kMaxFilenameLen + 1];
    extractBasename(currentPath, base, sizeof(base));
    char msg[kMaxStatusLen];
    std::snprintf(msg, sizeof(msg), "SAVED %.48s", base);
    setStatus(msg, false, nowMs, 3500);
}

void EditorSession::requestSave(IFileSystem& fs, bool forceSaveAs, uint32_t nowMs) {
    if (!forceSaveAs && currentPath[0] != '\0') {
        performSaveToPath(fs, currentPath, nowMs);
        return;
    }
    // Open filename input dialog prefilled with existing basename (if any).
    filenameIsSaveAs = forceSaveAs;
    if (currentPath[0] != '\0') {
        extractBasename(currentPath, filenameInput, sizeof(filenameInput));
    } else {
        filenameInput[0] = '\0';
    }
    filenameLen = std::strlen(filenameInput);
    overlay = UiOverlay::FilenameInput;
    markAllDirty();
}

void EditorSession::requestReturn(uint32_t nowMs) {
    (void)nowMs;
    if (doc.modified()) {
        pendingAction = PendingAction::ReturnLauncher;
        confirmYesFocused = false;
        overlay = UiOverlay::ConfirmDiscard;
        markAllDirty();
        return;
    }
    requestReturnToLauncher = true;
}

bool EditorSession::handleGlobalCommand(EditorCommand cmd, IFileSystem& fs, uint32_t nowMs) {
    switch (cmd) {
        case EditorCommand::ToggleFocus:
            toggleFocus();
            return true;
        case EditorCommand::NewDoc:
            requestNewDoc(nowMs);
            return true;
        case EditorCommand::OpenDoc:
            requestOpenBrowser(fs, nowMs);
            return true;
        case EditorCommand::SaveDoc:
            requestSave(fs, false, nowMs);
            return true;
        case EditorCommand::SaveAsDoc:
            requestSave(fs, true, nowMs);
            return true;
        case EditorCommand::TogglePreview:
            togglePreviewMode();
            setStatus(viewMode == ViewMode::Preview ? "MODE: PREVIEW" : "MODE: EDIT",
                      false, nowMs, 2000);
            return true;
        case EditorCommand::ToggleDual:
            if (!externalReady) {
                setStatus("DUAL NEEDS EXT DISPLAY", true, nowMs, 3000);
            } else {
                toggleDualMode();
                setStatus(viewMode == ViewMode::Dual ? "MODE: DUAL" : "MODE: EDIT",
                          false, nowMs, 2000);
            }
            return true;
        case EditorCommand::FontDecrease: {
            const bool changed = decreaseFont();
            char msg[32];
            std::snprintf(msg, sizeof(msg), changed ? "FONT: %s" : "FONT MIN: %s",
                          fontScaleLabel(fontScale));
            setStatus(msg, false, nowMs, 2000);
            return true;
        }
        case EditorCommand::FontIncrease: {
            const bool changed = increaseFont();
            char msg[32];
            std::snprintf(msg, sizeof(msg), changed ? "FONT: %s" : "FONT MAX: %s",
                          fontScaleLabel(fontScale));
            setStatus(msg, false, nowMs, 2000);
            return true;
        }
        case EditorCommand::OpenMenu:
            overlay = UiOverlay::Menu;
            markAllDirty();
            return true;
        case EditorCommand::OpenBluetooth:
            overlay = UiOverlay::None;
            requestBluetoothOverlay = true;
            markAllDirty();
            return true;
        case EditorCommand::ToggleCast:
            overlay = UiOverlay::None;
            requestToggleCast = true;
            markAllDirty();
            return true;
        case EditorCommand::ReturnLauncher:
            requestReturn(nowMs);
            return true;
        default:
            return false;
    }
}

void EditorSession::handleMenuKey(const EditorKeyEvent& ev, IFileSystem& fs, uint32_t nowMs) {
    const DecodedShortcut d = decodeShortcut(ev, ShortcutContext::ReadOnlyNav);
    const uint8_t count = static_cast<uint8_t>(MenuItemId::Count);

    if (d.command == EditorCommand::Escape || d.command == EditorCommand::OpenMenu) {
        overlay = UiOverlay::None;
        markAllDirty();
        return;
    }
    if (d.command == EditorCommand::MoveUp) {
        menuCursor = (menuCursor == 0) ? (count - 1) : (menuCursor - 1);
        markAllDirty();
        return;
    }
    if (d.command == EditorCommand::MoveDown) {
        menuCursor = static_cast<uint8_t>((menuCursor + 1) % count);
        markAllDirty();
        return;
    }
    if (d.command == EditorCommand::MoveLeft) {
        if (static_cast<MenuItemId>(menuCursor) == MenuItemId::CycleFontScale) {
            decreaseFont();
        }
        return;
    }
    if (d.command == EditorCommand::MoveRight) {
        if (static_cast<MenuItemId>(menuCursor) == MenuItemId::CycleFontScale) {
            increaseFont();
        }
        return;
    }
    if (d.command == EditorCommand::Confirm) {
        const MenuItemId item = static_cast<MenuItemId>(menuCursor);
        overlay = UiOverlay::None;
        switch (item) {
            case MenuItemId::NewDoc:
                requestNewDoc(nowMs);
                break;
            case MenuItemId::OpenDoc:
                requestOpenBrowser(fs, nowMs);
                break;
            case MenuItemId::SaveDoc:
                requestSave(fs, false, nowMs);
                break;
            case MenuItemId::SaveAsDoc:
                requestSave(fs, true, nowMs);
                break;
            case MenuItemId::CycleViewMode:
                if (viewMode == ViewMode::Edit) setViewMode(ViewMode::Preview);
                else if (viewMode == ViewMode::Preview && externalReady) setViewMode(ViewMode::Dual);
                else setViewMode(ViewMode::Edit);
                break;
            case MenuItemId::CycleFontScale:
                if (fontScale == FontScale::Compact2x) increaseFont();
                else if (fontScale == FontScale::Standard25x) increaseFont();
                else {
                    fontScale = FontScale::Compact2x;
                    prefsChanged = true;
                    reflowCursorAndScroll();
                    syncPreviewToCursor();
                    markAllDirty();
                }
                overlay = UiOverlay::Menu;  // Keep menu open for quick cycling.
                break;
            case MenuItemId::ToggleCrt:
                crtScanlines = !crtScanlines;
                prefsChanged = true;
                overlay = UiOverlay::Menu;
                markAllDirty();
                break;
            case MenuItemId::BluetoothPair:
                requestBluetoothOverlay = true;
                markAllDirty();
                break;
            case MenuItemId::WifiCast:
                requestToggleCast = true;
                markAllDirty();
                break;
            case MenuItemId::ShortcutsHelp:
                overlay = UiOverlay::HelpShortcuts;
                markAllDirty();
                break;
            case MenuItemId::ReturnLauncher:
                requestReturn(nowMs);
                break;
            default:
                break;
        }
        return;
    }

    // Allow Ctrl shortcuts directly from Menu as well.
    if (ev.ctrl) {
        overlay = UiOverlay::None;
        handleGlobalCommand(d.command, fs, nowMs);
    }
}

void EditorSession::handleBrowserKey(const EditorKeyEvent& ev, IFileSystem& fs, uint32_t nowMs) {
    const DecodedShortcut d = decodeShortcut(ev, ShortcutContext::ReadOnlyNav);
    if (d.command == EditorCommand::Escape || d.command == EditorCommand::OpenMenu) {
        overlay = UiOverlay::None;
        markAllDirty();
        return;
    }
    if (d.command == EditorCommand::Backspace) {
        // Go up one directory (clamped at /documents).
        char parent[kMaxPathLen + 1];
        if (parentDocumentDir(browserDir, parent, sizeof(parent)) &&
            std::strcmp(parent, browserDir) != 0) {
            std::strcpy(browserDir, parent);
            openBrowserNow(fs, nowMs);
        }
        return;
    }
    if (d.command == EditorCommand::InsertChar && (d.ch == 'r' || d.ch == 'R')) {
        openBrowserNow(fs, nowMs);
        return;
    }
    if (browserCount == 0) return;

    if (d.command == EditorCommand::MoveUp) {
        browserCursor = (browserCursor == 0) ? (browserCount - 1) : (browserCursor - 1);
        markAllDirty();
        return;
    }
    if (d.command == EditorCommand::MoveDown) {
        browserCursor = (browserCursor + 1) % browserCount;
        markAllDirty();
        return;
    }
    if (d.command == EditorCommand::Confirm && browserCursor < browserCount) {
        const BrowserEntry& entry = browserEntries[browserCursor];
        if (entry.isParent) {
            char parent[kMaxPathLen + 1];
            if (parentDocumentDir(browserDir, parent, sizeof(parent))) {
                std::strcpy(browserDir, parent);
                openBrowserNow(fs, nowMs);
            }
            return;
        }
        if (entry.isDir) {
            char nextDir[kMaxPathLen + 1];
            if (joinDocumentPath(browserDir, entry.name, nextDir, sizeof(nextDir))) {
                std::strcpy(browserDir, nextDir);
                openBrowserNow(fs, nowMs);
            }
            return;
        }

        // Open file.
        char targetPath[kMaxPathLen + 1];
        if (!joinDocumentPath(browserDir, entry.name, targetPath, sizeof(targetPath))) {
            setStatus("INVALID PATH", true, nowMs, 4000);
            return;
        }
        const FsError err = DocumentStore::loadDocument(fs, targetPath, doc);
        if (err != FsError::Ok) {
            setStatus(fsErrorMessage(err), true, nowMs, 5000);
            return;
        }
        std::strcpy(currentPath, targetPath);
        std::strcpy(currentDir, browserDir);
        extEditScrollRow = 0;
        intEditScrollRow = 0;
        previewScrollLine = 0;
        overlay = UiOverlay::None;

        char msg[kMaxStatusLen];
        std::snprintf(msg, sizeof(msg), "OPENED %.48s", entry.name);
        setStatus(msg, false, nowMs, 3000);
    }
}

void EditorSession::handleFilenameKey(const EditorKeyEvent& ev, IFileSystem& fs, uint32_t nowMs) {
    const DecodedShortcut d = decodeShortcut(ev, ShortcutContext::FilenameInput);
    if (d.command == EditorCommand::Escape || d.command == EditorCommand::OpenMenu) {
        overlay = UiOverlay::None;
        markAllDirty();
        return;
    }
    if (d.command == EditorCommand::Backspace) {
        if (filenameLen > 0) {
            filenameInput[--filenameLen] = '\0';
            markAllDirty();
        }
        return;
    }
    if (d.command == EditorCommand::InsertChar) {
        if (filenameLen < kMaxFilenameLen) {
            filenameInput[filenameLen++] = d.ch;
            filenameInput[filenameLen] = '\0';
            markAllDirty();
        }
        return;
    }
    if (d.command == EditorCommand::Confirm) {
        char finalName[kMaxFilenameLen + 1];
        if (!ensureMarkdownExtension(filenameInput, finalName, sizeof(finalName))) {
            setStatus("INVALID FILENAME", true, nowMs, 4000);
            return;
        }
        char fullPath[kMaxPathLen + 1];
        if (!joinDocumentPath(currentDir, finalName, fullPath, sizeof(fullPath))) {
            setStatus("PATH TOO LONG / INVALID", true, nowMs, 4000);
            return;
        }

        // Confirm overwrite if target file already exists and differs from currentPath
        // (or during explicit Save As onto any existing file).
        FsError existErr = FsError::Ok;
        const bool alreadyExists = DocumentStore::fileExists(fs, fullPath, existErr);
        if (existErr != FsError::Ok) {
            setStatus(fsErrorMessage(existErr), true, nowMs, 5000);
            return;
        }
        const bool sameAsCurrent = (currentPath[0] != '\0' && std::strcmp(fullPath, currentPath) == 0);
        if (alreadyExists && (!sameAsCurrent || filenameIsSaveAs)) {
            std::strcpy(pendingSavePath, fullPath);
            confirmYesFocused = false;  // Default is Cancel!
            overlay = UiOverlay::ConfirmOverwrite;
            markAllDirty();
            return;
        }

        performSaveToPath(fs, fullPath, nowMs);
    }
}

void EditorSession::handleConfirmDiscardKey(const EditorKeyEvent& ev,
                                            IFileSystem& fs,
                                            uint32_t nowMs) {
    const DecodedShortcut d = decodeShortcut(ev, ShortcutContext::DialogConfirm);
    if (d.command == EditorCommand::Escape) {
        overlay = UiOverlay::None;
        pendingAction = PendingAction::None;
        markAllDirty();
        return;
    }
    if (d.command == EditorCommand::MoveLeft || d.command == EditorCommand::MoveRight ||
        d.command == EditorCommand::MoveUp || d.command == EditorCommand::MoveDown) {
        confirmYesFocused = !confirmYesFocused;
        markAllDirty();
        return;
    }
    if (d.command == EditorCommand::Confirm) {
        if (!confirmYesFocused) {
            overlay = UiOverlay::None;
            pendingAction = PendingAction::None;
            markAllDirty();
            return;
        }
        const PendingAction act = pendingAction;
        overlay = UiOverlay::None;
        pendingAction = PendingAction::None;
        if (act == PendingAction::NewDoc) {
            performNewDoc(nowMs);
        } else if (act == PendingAction::OpenBrowser) {
            openBrowserNow(fs, nowMs);
        } else if (act == PendingAction::ReturnLauncher) {
            requestReturnToLauncher = true;
        }
    }
}

void EditorSession::handleConfirmOverwriteKey(const EditorKeyEvent& ev,
                                              IFileSystem& fs,
                                              uint32_t nowMs) {
    const DecodedShortcut d = decodeShortcut(ev, ShortcutContext::DialogConfirm);
    if (d.command == EditorCommand::Escape) {
        overlay = UiOverlay::FilenameInput;
        markAllDirty();
        return;
    }
    if (d.command == EditorCommand::MoveLeft || d.command == EditorCommand::MoveRight ||
        d.command == EditorCommand::MoveUp || d.command == EditorCommand::MoveDown) {
        confirmYesFocused = !confirmYesFocused;
        markAllDirty();
        return;
    }
    if (d.command == EditorCommand::Confirm) {
        if (!confirmYesFocused) {
            overlay = UiOverlay::FilenameInput;
            markAllDirty();
            return;
        }
        overlay = UiOverlay::None;
        performSaveToPath(fs, pendingSavePath, nowMs);
    }
}

void EditorSession::handleHelpKey(const EditorKeyEvent& ev) {
    const DecodedShortcut d = decodeShortcut(ev, ShortcutContext::ReadOnlyNav);
    if (d.command == EditorCommand::Escape || d.command == EditorCommand::Confirm) {
        overlay = UiOverlay::None;
        markAllDirty();
    }
}

void EditorSession::handleInternalQuickNavKey(const EditorKeyEvent& ev,
                                              IFileSystem& fs,
                                              uint32_t nowMs) {
    const DecodedShortcut d = decodeShortcut(ev, ShortcutContext::ReadOnlyNav);
    if (handleGlobalCommand(d.command, fs, nowMs)) return;

    const uint8_t count = static_cast<uint8_t>(InternalQuickAction::Count);
    if (d.command == EditorCommand::Escape) {
        overlay = UiOverlay::Menu;
        markAllDirty();
        return;
    }
    if (d.command == EditorCommand::MoveLeft || d.command == EditorCommand::MoveUp) {
        internalQuickCursor = (internalQuickCursor == 0) ? (count - 1) : (internalQuickCursor - 1);
        internalDirty = true;
        return;
    }
    if (d.command == EditorCommand::MoveRight || d.command == EditorCommand::MoveDown) {
        internalQuickCursor = static_cast<uint8_t>((internalQuickCursor + 1) % count);
        internalDirty = true;
        return;
    }
    if (d.command == EditorCommand::Confirm) {
        switch (static_cast<InternalQuickAction>(internalQuickCursor)) {
            case InternalQuickAction::Mode:
                if (viewMode == ViewMode::Edit) setViewMode(ViewMode::Preview);
                else if (viewMode == ViewMode::Preview && externalReady) setViewMode(ViewMode::Dual);
                else setViewMode(ViewMode::Edit);
                break;
            case InternalQuickAction::Save:
                requestSave(fs, false, nowMs);
                break;
            case InternalQuickAction::Open:
                requestOpenBrowser(fs, nowMs);
                break;
            case InternalQuickAction::Font:
                if (!increaseFont()) {
                    fontScale = FontScale::Compact2x;
                    prefsChanged = true;
                    reflowCursorAndScroll();
                    syncPreviewToCursor();
                    markAllDirty();
                }
                break;
            case InternalQuickAction::Bluetooth:
                requestBluetoothOverlay = true;
                markAllDirty();
                break;
            case InternalQuickAction::Cast:
                requestToggleCast = true;
                markAllDirty();
                break;
            case InternalQuickAction::Menu:
                overlay = UiOverlay::Menu;
                markAllDirty();
                break;
            case InternalQuickAction::Exit:
                requestReturn(nowMs);
                break;
            default:
                break;
        }
    }
}

void EditorSession::handlePreviewNavKey(const EditorKeyEvent& ev,
                                        IFileSystem& fs,
                                        uint32_t nowMs) {
    const DecodedShortcut d = decodeShortcut(ev, ShortcutContext::ReadOnlyNav);
    if (handleGlobalCommand(d.command, fs, nowMs)) return;

    if (d.command == EditorCommand::Escape) {
        overlay = UiOverlay::Menu;
        markAllDirty();
        return;
    }

    const uint16_t widthPx = externalReady ? 306 : 226;
    const FontScale previewScale = externalReady ? fontScale : internalMinFontScale(fontScale);
    const PreviewLayoutSummary sum = MarkdownLayout::collectVisibleLines(
        doc.data(), doc.length(), widthPx, previewScale, 0, 0, nullptr, 0);
    const size_t maxScroll = sum.totalLines > 1 ? (sum.totalLines - 1) : 0;

    if (d.command == EditorCommand::MoveUp) {
        if (previewScrollLine > 0) {
            --previewScrollLine;
            markAllDirty();
        }
    } else if (d.command == EditorCommand::MoveDown) {
        if (previewScrollLine < maxScroll) {
            ++previewScrollLine;
            markAllDirty();
        }
    } else if (d.command == EditorCommand::MoveLeft) {
        const size_t step = 4;
        previewScrollLine = previewScrollLine > step ? (previewScrollLine - step) : 0;
        markAllDirty();
    } else if (d.command == EditorCommand::MoveRight) {
        const size_t step = 4;
        previewScrollLine = std::min(maxScroll, previewScrollLine + step);
        markAllDirty();
    }
}

void EditorSession::handleTextEditKey(const EditorKeyEvent& ev,
                                      IFileSystem& fs,
                                      uint32_t nowMs) {
    const DecodedShortcut d = decodeShortcut(ev, ShortcutContext::TextEdit);
    if (handleGlobalCommand(d.command, fs, nowMs)) return;

    if (d.command == EditorCommand::Escape) {
        overlay = UiOverlay::Menu;
        markAllDirty();
        return;
    }

    const ViewportGeometry vg = activeSourceViewport();
    size_t& scrollRow = activeSourceScroll();
    bool mutated = false;
    bool moved = false;

    switch (d.command) {
        case EditorCommand::InsertChar:
            if (!doc.insertChar(d.ch)) {
                setStatus("DOC LIMIT 32KB REACHED", true, nowMs, 4000);
                return;
            }
            mutated = true;
            break;
        case EditorCommand::Newline:
            if (!doc.insertNewline(true)) {
                setStatus("DOC LIMIT 32KB REACHED", true, nowMs, 4000);
                return;
            }
            mutated = true;
            break;
        case EditorCommand::Backspace:
            mutated = doc.backspace();
            break;
        case EditorCommand::MoveLeft:
            moved = doc.moveLeft();
            break;
        case EditorCommand::MoveRight:
            moved = doc.moveRight();
            break;
        case EditorCommand::MoveUp:
            moved = doc.moveUp(vg.cols);
            break;
        case EditorCommand::MoveDown:
            moved = doc.moveDown(vg.cols);
            break;
        default:
            break;
    }

    if (mutated || moved) {
        const CursorVisualPos pos = doc.computeCursorVisual(vg.cols);
        TextDocument::clampScrollToCursor(scrollRow, pos.visualRow, vg.rows, pos.totalVisualRows);

        if (viewMode == ViewMode::Dual && externalReady) {
            internalDirty = true;
            if (mutated) {
                // Debounce external formatted preview refresh while typing rapidly.
                previewRefreshPending = true;
                lastEditMs = nowMs;
            }
        } else {
            markAllDirty();
        }
    }
}

void EditorSession::handleKey(const EditorKeyEvent& ev, IFileSystem& fs, uint32_t nowMs) {
    if (ev.action == EditorKeyAction::None) return;

    switch (overlay) {
        case UiOverlay::Menu:
            handleMenuKey(ev, fs, nowMs);
            return;
        case UiOverlay::FileBrowser:
            handleBrowserKey(ev, fs, nowMs);
            return;
        case UiOverlay::FilenameInput:
            handleFilenameKey(ev, fs, nowMs);
            return;
        case UiOverlay::ConfirmDiscard:
            handleConfirmDiscardKey(ev, fs, nowMs);
            return;
        case UiOverlay::ConfirmOverwrite:
            handleConfirmOverwriteKey(ev, fs, nowMs);
            return;
        case UiOverlay::HelpShortcuts:
            handleHelpKey(ev);
            return;
        case UiOverlay::None:
            break;
    }

    if (!externalReady) {
        // Internal-only fallback: Edit or Preview directly on the internal display.
        if (viewMode == ViewMode::Preview) {
            handlePreviewNavKey(ev, fs, nowMs);
        } else {
            handleTextEditKey(ev, fs, nowMs);
        }
        return;
    }

    // Dual-screen routing based on active ViewMode and DisplayFocus.
    if (viewMode == ViewMode::Edit) {
        if (focus == DisplayFocus::External) {
            handleTextEditKey(ev, fs, nowMs);
        } else {
            handleInternalQuickNavKey(ev, fs, nowMs);
        }
    } else if (viewMode == ViewMode::Preview) {
        if (focus == DisplayFocus::External) {
            handlePreviewNavKey(ev, fs, nowMs);
        } else {
            handleInternalQuickNavKey(ev, fs, nowMs);
        }
    } else {
        // ViewMode::Dual: Internal = editable Markdown source, External = formatted preview.
        if (focus == DisplayFocus::Internal) {
            handleTextEditKey(ev, fs, nowMs);
        } else {
            handlePreviewNavKey(ev, fs, nowMs);
        }
    }
}

void EditorSession::tick(uint32_t nowMs) {
    if (statusExpiresMs != 0 && nowMs >= statusExpiresMs) {
        statusExpiresMs = 0;
        statusMsg[0] = '\0';
        statusIsError = false;
        markAllDirty();
    }

    if (previewRefreshPending && (nowMs - lastEditMs) >= kDualPreviewDebounceMs) {
        previewRefreshPending = false;
        syncPreviewToCursor();
        externalDirty = true;
    }
}

}  // namespace markdown_editor
}  // namespace cardputer_os
