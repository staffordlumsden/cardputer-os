#include "TerminalRenderer.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace terminal_app {

namespace {

uint16_t intensityToColour(const PhosphorPalette& pal, AnsiIntensity lvl) {
    switch (lvl) {
        case AnsiIntensity::Dim: return pal.dim;
        case AnsiIntensity::Mid: return pal.mid;
        case AnsiIntensity::Peak: return pal.peak;
        case AnsiIntensity::Main:
        default: return pal.main;
    }
}

void drawTruncated(LovyanGFX& d,
                   int x,
                   int y,
                   const char* text,
                   size_t maxChars,
                   uint16_t fg,
                   uint16_t bg) {
    char buf[64] = {};
    if (text && maxChars > 0) {
        const size_t cap = std::min(maxChars, sizeof(buf) - 1);
        const size_t len = std::strlen(text);
        if (len <= cap) {
            std::memcpy(buf, text, len);
            buf[len] = '\0';
        } else if (cap >= 4) {
            std::memcpy(buf, text, cap - 2);
            buf[cap - 2] = '.';
            buf[cap - 1] = '.';
            buf[cap] = '\0';
        } else {
            std::memcpy(buf, text, cap);
            buf[cap] = '\0';
        }
    }
    d.setFont(&fonts::Font0);
    d.setTextWrap(false);
    d.setTextSize(1.0f);
    d.setTextColor(fg, bg);
    d.setCursor(x, y);
    d.print(buf);
}

void drawButton(LovyanGFX& d,
                int x,
                int y,
                int w,
                int h,
                const char* label,
                bool focused,
                const PhosphorPalette& pal) {
    const uint16_t bg = focused ? pal.main : pal.off;
    const uint16_t fg = focused ? pal.black : pal.main;
    const uint16_t border = focused ? pal.peak : pal.mid;
    d.fillRect(x, y, w, h, bg);
    d.drawRect(x, y, w, h, border);
    const size_t len = std::strlen(label);
    const int textW = static_cast<int>(len) * 6;
    const int tx = x + std::max(2, (w - textW) / 2);
    const int ty = y + std::max(1, (h - 7) / 2);
    drawTruncated(d, tx, ty, label, static_cast<size_t>(std::max(1, (w - 4) / 6)), fg, bg);
}

void drawChrome(LovyanGFX& d,
                const PhosphorPalette& pal,
                int w,
                int h,
                int headerH,
                int footerH,
                const char* titleLeft,
                const char* stateRight,
                const char* footerLeft,
                const char* footerRight,
                bool hasFocus) {
    d.drawRect(0, 0, w, h, hasFocus ? pal.peak : pal.mid);

    // Header
    d.fillRect(1, 1, w - 2, headerH - 1, pal.off);
    d.drawFastHLine(1, headerH, w - 2, pal.mid);
    const int hy = (headerH - 7) / 2;
    const size_t rightLen = stateRight ? std::strlen(stateRight) : 0;
    const int rightX = std::max(6, w - 6 - static_cast<int>(rightLen) * 6);
    const size_t leftMax = static_cast<size_t>(std::max(4, (rightX - 10) / 6));
    drawTruncated(d, 6, hy, titleLeft, leftMax, pal.peak, pal.off);
    if (rightLen > 0) {
        drawTruncated(d, rightX, hy, stateRight, rightLen, pal.mid, pal.off);
    }

    // Footer
    const int fyLine = h - footerH - 1;
    d.drawFastHLine(1, fyLine, w - 2, pal.mid);
    d.fillRect(1, fyLine + 1, w - 2, footerH - 1, pal.off);
    const int fy = fyLine + 1 + (footerH - 7) / 2;
    const size_t frLen = footerRight ? std::strlen(footerRight) : 0;
    const int frX = std::max(6, w - 6 - static_cast<int>(frLen) * 6);
    const size_t flMax = static_cast<size_t>(std::max(4, (frX - 10) / 6));
    drawTruncated(d, 6, fy, footerLeft, flMax, pal.main, pal.off);
    if (frLen > 0) {
        drawTruncated(d, frX, fy, footerRight, frLen, pal.mid, pal.off);
    }
}

void drawTerminalRowSlice(LovyanGFX& d,
                          const PhosphorPalette& pal,
                          const TerminalCell* cells,
                          int termCols,
                          int startCol,
                          int visibleCols,
                          int originX,
                          int y,
                          int cursorColInSlice,
                          const TextScaleMetrics& metrics) {
    const int cellW = metrics.cellW;
    const int cellH = metrics.cellH;
    // Draw contiguous runs sharing the same attribute to minimize SPI bus writes.
    char runBuf[kTermCols + 1];
    int c = 0;
    while (c < visibleCols) {
        const int srcCol = startCol + c;
        const bool isCursor = (c == cursorColInSlice);
        const TerminalCell first =
            (srcCol >= 0 && srcCol < termCols) ? cells[srcCol] : TerminalCell{};

        int runLen = 1;
        if (!isCursor) {
            while (c + runLen < visibleCols && (c + runLen) != cursorColInSlice) {
                const int nextSrc = srcCol + runLen;
                const TerminalCell nextCell =
                    (nextSrc >= 0 && nextSrc < termCols) ? cells[nextSrc] : TerminalCell{};
                if (nextCell.attr != first.attr) break;
                ++runLen;
            }
        }

        for (int i = 0; i < runLen; ++i) {
            const int idx = srcCol + i;
            const char ch = (idx >= 0 && idx < termCols) ? cells[idx].ch : ' ';
            runBuf[i] = (static_cast<uint8_t>(ch) >= 0x20u && static_cast<uint8_t>(ch) <= 0x7Eu)
                            ? ch
                            : '?';
        }
        runBuf[runLen] = '\0';

        uint16_t fg = intensityToColour(pal, first.intensity());
        uint16_t bg = pal.off;
        if (first.inverse()) {
            bg = fg;
            fg = pal.black;
        }
        if (isCursor) {
            fg = pal.black;
            bg = pal.peak;
        }

        const int rx = originX + c * cellW;
        d.fillRect(rx, y, runLen * cellW, cellH, bg);
        d.setFont(&fonts::Font0);
        d.setTextWrap(false);
        d.setTextSize(metrics.scaleX, metrics.scaleY);
        d.setTextColor(fg, bg);
        d.setCursor(rx, y);
        d.print(runBuf);

        if (first.underline() && !isCursor) {
            d.drawFastHLine(rx, y + cellH - 1, runLen * cellW, fg);
        }

        c += runLen;
    }
    d.setTextSize(1.0f);
}

void renderProfileListScreen(LovyanGFX& d,
                             const PhosphorPalette& pal,
                             const TerminalController& ctrl,
                             const RenderContextInfo& info,
                             bool compact) {
    const int w = compact ? 240 : 320;
    const int h = compact ? 135 : 240;
    const int headerH = compact ? 13 : 16;
    const int footerH = compact ? 13 : 16;

    d.fillScreen(pal.off);
    char hdrRight[24] = {};
    std::snprintf(hdrRight, sizeof(hdrRight), "%s %s",
                  info.wifiConnected ? "WIFI" : "NO-WF", info.timeText);
    const char* fLeft = compact ? "ENT:GO N:NEW E:ED Q:EXIT"
                                : "ENT CONNECT  N NEW  E EDIT  D DEL  Q EXIT";
    const char* fRight = info.externalReady ? (info.hasFocus ? "[FOC]" : "[TAB]") : "[INT]";
    drawChrome(d, pal, w, h, headerH, footerH,
               compact ? "TERMINAL" : "TERMINAL // SSH PROFILES",
               hdrRight, fLeft, fRight, info.hasFocus);

    const int bodyTop = headerH + 4;
    const int bodyBottom = h - footerH - 4;
    const int rowH = compact ? 12 : 18;
    const int maxRows = std::max(1, (bodyBottom - bodyTop - (compact ? 12 : 18)) / rowH);
    const size_t totalRows = ctrl.profiles().count() + (ctrl.profiles().full() ? 0 : 1);
    const size_t sel = ctrl.selectedProfileIndex();
    size_t firstRow = 0;
    if (sel >= static_cast<size_t>(maxRows)) {
        firstRow = sel - static_cast<size_t>(maxRows) + 1;
    }

    for (int i = 0; i < maxRows; ++i) {
        const size_t idx = firstRow + static_cast<size_t>(i);
        if (idx >= totalRows) break;
        const int ry = bodyTop + i * rowH;
        const bool active = (idx == sel);
        const uint16_t bg = active ? pal.main : pal.off;
        const uint16_t fg = active ? pal.black : pal.main;
        const uint16_t subFg = active ? pal.black : pal.mid;

        d.fillRect(6, ry, w - 12, rowH - 1, bg);
        if (active) d.drawRect(6, ry, w - 12, rowH - 1, pal.peak);

        if (idx == ctrl.profiles().count()) {
            drawTruncated(d, 10, ry + (rowH - 8) / 2, "[ + ADD SSH PROFILE ]",
                          compact ? 34 : 46, fg, bg);
        } else {
            const HostProfile* p = ctrl.profiles().at(idx);
            char line[80] = {};
            if (compact) {
                std::snprintf(line, sizeof(line), "%s %s@%s",
                              p->pinnedFingerprint[0] ? "*" : " ",
                              p->username, p->host);
                drawTruncated(d, 10, ry + 2, line, 36, fg, bg);
            } else {
                std::snprintf(line, sizeof(line), "%s  %s@%s:%u",
                              p->name, p->username, p->host, static_cast<unsigned>(p->port));
                drawTruncated(d, 10, ry + 5, line, 41, fg, bg);
                drawTruncated(d, w - 48, ry + 5,
                              p->pinnedFingerprint[0] ? "[KEY]" : "[NEW]",
                              5, subFg, bg);
            }
        }
    }

    // Notice or empty-list helper line
    const int noteY = bodyBottom - (compact ? 10 : 14);
    if (ctrl.statusNotice()[0] != '\0') {
        drawTruncated(d, 8, noteY, ctrl.statusNotice(), compact ? 37 : 49, pal.peak, pal.off);
    } else if (ctrl.profiles().empty()) {
        drawTruncated(d, 8, noteY,
                      compact ? "PRESS ENT TO ADD HOST" : "NO SAVED HOSTS - PRESS ENTER TO ADD",
                      compact ? 37 : 49, pal.mid, pal.off);
    } else if (!info.wifiConnected) {
        drawTruncated(d, 8, noteY,
                      compact ? "[!] WI-FI OFFLINE" : "[!] WI-FI NOT CONNECTED (SET IN ADV CONSOLE)",
                      compact ? 37 : 49, pal.peak, pal.off);
    }
}

void renderProfileEditScreen(LovyanGFX& d,
                             const PhosphorPalette& pal,
                             const TerminalController& ctrl,
                             const RenderContextInfo& info,
                             bool compact) {
    const int w = compact ? 240 : 320;
    const int h = compact ? 135 : 240;
    const int headerH = compact ? 13 : 16;
    const int footerH = compact ? 13 : 16;
    const ProfileEditDraft& dr = ctrl.editDraft();

    d.fillScreen(pal.off);
    drawChrome(d, pal, w, h, headerH, footerH,
               dr.isNew ? "NEW SSH PROFILE" : "EDIT SSH PROFILE",
               "PASS-PROMPT",
               compact ? "UP/DN:FLD ENT:NEXT ESC:BACK" : "UP/DN FIELD  TAB NEXT  ESC CANCEL",
               "", info.hasFocus);

    const char* labels[5] = {"NAME", "HOST", "PORT", "USER", "KEY "};
    char keyStatus[24] = {};
    copyBounded(keyStatus, sizeof(keyStatus),
                dr.pinnedFingerprint[0] ? "PINNED (DEL=CLR)" : "NONE (FIRST USE)");
    const char* values[5] = {dr.name, dr.host, dr.port, dr.username, keyStatus};

    const int startY = headerH + (compact ? 4 : 10);
    const int rowStep = compact ? 15 : 26;
    const int boxX = compact ? 42 : 58;
    const int boxW = w - boxX - 8;
    const int boxH = compact ? 12 : 18;

    for (int f = 0; f < 5; ++f) {
        const int ry = startY + f * rowStep;
        const bool focused = (dr.focusedField == f);
        drawTruncated(d, 8, ry + (boxH - 7) / 2, labels[f], 5,
                      focused ? pal.peak : pal.mid, pal.off);
        d.fillRect(boxX, ry, boxW, boxH, pal.off);
        d.drawRect(boxX, ry, boxW, boxH, focused ? pal.peak : pal.mid);

        char shown[70] = {};
        const size_t maxChars = static_cast<size_t>(std::max(4, (boxW - 8) / 6));
        const size_t valLen = std::strlen(values[f]);
        const char* slice = values[f];
        if (valLen > maxChars - (focused && f < 4 ? 1 : 0)) {
            slice = values[f] + (valLen - (maxChars - (focused && f < 4 ? 1 : 0)));
        }
        copyBounded(shown, sizeof(shown), slice);
        drawTruncated(d, boxX + 4, ry + (boxH - 7) / 2, shown, maxChars,
                      focused ? pal.peak : pal.main, pal.off);

        if (focused && f < 4) {
            const int cx = boxX + 4 + static_cast<int>(std::strlen(shown)) * 6;
            if (cx + 5 < boxX + boxW - 2) {
                d.fillRect(cx, ry + (boxH - 7) / 2, 5, 7, pal.peak);
            }
        }
    }

    const int btnY = startY + 5 * rowStep + (compact ? 1 : 4);
    const int btnH = compact ? 14 : 20;
    const int btnW = compact ? 84 : 104;
    drawButton(d, 14, btnY, btnW, btnH, "[ SAVE ]",
               dr.focusedField == 5 && dr.buttonChoice == 0, pal);
    drawButton(d, w - btnW - 14, btnY, btnW, btnH, "[ CANCEL ]",
               dr.focusedField == 5 && dr.buttonChoice == 1, pal);

    if (dr.errorMsg[0] != '\0') {
        const int errY = compact ? (h - footerH - 10) : (btnY + btnH + 10);
        char errLine[72] = {};
        std::snprintf(errLine, sizeof(errLine), "[ERR] %s", dr.errorMsg);
        drawTruncated(d, 8, errY, errLine, compact ? 37 : 49, pal.peak, pal.off);
    }
}

void renderPasswordPromptScreen(LovyanGFX& d,
                                const PhosphorPalette& pal,
                                const TerminalController& ctrl,
                                const RenderContextInfo& info,
                                bool compact) {
    const int w = compact ? 240 : 320;
    const int h = compact ? 135 : 240;
    const int headerH = compact ? 13 : 16;
    const int footerH = compact ? 13 : 16;

    d.fillScreen(pal.off);
    drawChrome(d, pal, w, h, headerH, footerH,
               "SSH PASSWORD",
               "VISIBLE",
               compact ? "ENT:CONNECT  ESC:CANCEL" : "ENTER CONNECT   DEL ERASE   ESC CANCEL",
               "", info.hasFocus);

    const HostProfile* p = ctrl.activeProfile();
    char target[80] = {};
    if (p) {
        std::snprintf(target, sizeof(target), "%s@%s:%u",
                      p->username, p->host, static_cast<unsigned>(p->port));
    }

    const int padX = compact ? 10 : 16;
    const int y1 = headerH + (compact ? 8 : 22);
    drawTruncated(d, padX, y1, p ? p->name : "HOST", compact ? 36 : 46, pal.peak, pal.off);
    drawTruncated(d, padX, y1 + (compact ? 11 : 16), target, compact ? 36 : 46, pal.main, pal.off);
    drawTruncated(d, padX, y1 + (compact ? 22 : 32),
                  (p && p->pinnedFingerprint[0]) ? "[OK] HOST KEY PINNED" : "[!] FIRST-USE KEY VERIFY",
                  compact ? 36 : 46, pal.mid, pal.off);

    const int boxY = y1 + (compact ? 36 : 56);
    const int boxH = compact ? 18 : 24;
    const int boxW = w - padX * 2;
    d.drawRect(padX, boxY, boxW, boxH, pal.peak);

    const char* password = ctrl.passwordBuffer().c_str();
    const size_t maxChars = static_cast<size_t>(std::max(4, (boxW - 16) / 6));
    const size_t passwordLen = std::strlen(password);
    const char* visibleSlice =
        (passwordLen > maxChars) ? (password + (passwordLen - maxChars)) : password;
    drawTruncated(d, padX + 6, boxY + (boxH - 7) / 2,
                  visibleSlice, maxChars, pal.peak, pal.off);
    const int cx = padX + 6 + static_cast<int>(std::strlen(visibleSlice)) * 6;
    if (cx + 5 < padX + boxW - 4) {
        d.fillRect(cx, boxY + (boxH - 7) / 2, 5, 7, pal.peak);
    }

    if (!compact) {
        drawTruncated(d, padX, boxY + boxH + 14,
                      "VISIBLE WHILE TYPING; CLEARED AFTER AUTH/CANCEL.",
                      48, pal.mid, pal.off);
    }
}

void renderHostKeyFirstUseScreen(LovyanGFX& d,
                                 const PhosphorPalette& pal,
                                 const TerminalController& ctrl,
                                 const RenderContextInfo& info,
                                 bool compact) {
    const int w = compact ? 240 : 320;
    const int h = compact ? 135 : 240;
    const int headerH = compact ? 13 : 16;
    const int footerH = compact ? 13 : 16;

    d.fillScreen(pal.off);
    drawChrome(d, pal, w, h, headerH, footerH,
               "[!] VERIFY HOST KEY",
               "FIRST USE",
               compact ? "L/R:SEL ENT:OK ESC:REJ" : "LEFT/RIGHT SELECT  ENTER CONFIRM  ESC REJECT",
               "", info.hasFocus);

    const HostProfile* p = ctrl.activeProfile();
    const SshHostKeyInfo& k = ctrl.pendingHostKey();
    char hostLine[72] = {};
    char typeLine[48] = {};
    char fp1[40] = {};
    char fp2[40] = {};
    if (p) std::snprintf(hostLine, sizeof(hostLine), "%s:%u", p->host, static_cast<unsigned>(p->port));
    std::snprintf(typeLine, sizeof(typeLine), "TYPE: %s  SHA-256:", k.keyType[0] ? k.keyType : "unknown");
    formatFingerprintTwoLines(k.fingerprintHex, fp1, sizeof(fp1), fp2, sizeof(fp2));

    const int x = compact ? 6 : 12;
    int y = headerH + (compact ? 5 : 14);
    drawTruncated(d, x, y, hostLine, compact ? 37 : 48, pal.peak, pal.off);
    y += compact ? 11 : 16;
    drawTruncated(d, x, y, typeLine, compact ? 37 : 48, pal.mid, pal.off);
    y += compact ? 12 : 18;

    const int fpBoxH = compact ? 24 : 34;
    d.drawRect(x, y, w - x * 2, fpBoxH, pal.mid);
    drawTruncated(d, x + 4, y + (compact ? 4 : 7), fp1, 36, pal.main, pal.off);
    drawTruncated(d, x + 4, y + (compact ? 14 : 20), fp2, 36, pal.main, pal.off);
    y += fpBoxH + (compact ? 5 : 14);

    if (!compact) {
        drawTruncated(d, x, y, "CONFIRM FINGERPRINT BEFORE TRUSTING HOST.", 48, pal.mid, pal.off);
        y += 22;
    }

    const int btnH = compact ? 16 : 22;
    const int btnW = compact ? 104 : 134;
    drawButton(d, x, y, btnW, btnH, "[ REJECT ]", ctrl.dialogChoice() == 0, pal);
    drawButton(d, w - x - btnW, y, btnW, btnH,
               compact ? "[ ACCEPT ]" : "[ ACCEPT & SAVE ]",
               ctrl.dialogChoice() == 1, pal);
}

void renderHostKeyMismatchScreen(LovyanGFX& d,
                                 const PhosphorPalette& pal,
                                 const TerminalController& ctrl,
                                 const RenderContextInfo& info,
                                 bool compact) {
    const int w = compact ? 240 : 320;
    const int h = compact ? 135 : 240;
    const int headerH = compact ? 13 : 16;
    const int footerH = compact ? 13 : 16;

    d.fillScreen(pal.off);
    drawChrome(d, pal, w, h, headerH, footerH,
               "[ERR] HOST KEY CHANGED",
               "WARNING",
               compact ? "L/R:SEL ENT:ACT ESC:REJ" : "DEFAULT REJECT   ESC ABORT IMMEDIATELY",
               "", info.hasFocus);

    const HostProfile* p = ctrl.activeProfile();
    const SshHostKeyInfo& k = ctrl.pendingHostKey();
    char s1[40] = {}, s2[40] = {}, r1[40] = {}, r2[40] = {};
    formatFingerprintTwoLines(p ? p->pinnedFingerprint : "", s1, sizeof(s1), s2, sizeof(s2));
    formatFingerprintTwoLines(k.fingerprintHex, r1, sizeof(r1), r2, sizeof(r2));

    const int x = compact ? 6 : 12;
    int y = headerH + (compact ? 3 : 10);
    if (p) {
        char hostLine[72] = {};
        std::snprintf(hostLine, sizeof(hostLine), "HOST: %s:%u",
                      p->host, static_cast<unsigned>(p->port));
        drawTruncated(d, x, y, hostLine, compact ? 37 : 48, pal.main, pal.off);
        y += compact ? 9 : 14;
    }
    drawTruncated(d, x, y, "POSSIBLE MITM OR REINSTALLED HOST!", compact ? 37 : 48, pal.peak, pal.off);
    y += compact ? 9 : 15;

    drawTruncated(d, x, y, "STORED SHA-256:", 20, pal.mid, pal.off);
    y += compact ? 9 : 12;
    drawTruncated(d, x, y, s1, 36, pal.main, pal.off);
    y += compact ? 9 : 12;
    drawTruncated(d, x, y, s2, 36, pal.main, pal.off);
    y += compact ? 11 : 16;

    drawTruncated(d, x, y, "RECEIVED SHA-256:", 20, pal.peak, pal.off);
    y += compact ? 9 : 12;
    drawTruncated(d, x, y, r1, 36, pal.peak, pal.off);
    y += compact ? 9 : 12;
    drawTruncated(d, x, y, r2, 36, pal.peak, pal.off);
    y += compact ? 11 : 18;

    const int btnH = compact ? 15 : 22;
    const int btnW = compact ? 104 : 138;
    drawButton(d, x, y, btnW, btnH, "[ REJECT ]", ctrl.dialogChoice() == 0, pal);
    const char* repLabel = ctrl.mismatchReplaceArmed()
                               ? (compact ? "[ CONFIRM! ]" : "[ CONFIRM REPLACE ]")
                               : (compact ? "[ REPLACE ]" : "[ REPLACE KEY ]");
    drawButton(d, w - x - btnW, y, btnW, btnH, repLabel, ctrl.dialogChoice() == 1, pal);
}

void renderConnectingScreen(LovyanGFX& d,
                            const PhosphorPalette& pal,
                            const TerminalController& ctrl,
                            const RenderContextInfo& info,
                            bool compact) {
    const int w = compact ? 240 : 320;
    const int h = compact ? 135 : 240;
    const int headerH = compact ? 13 : 16;
    const int footerH = compact ? 13 : 16;

    d.fillScreen(pal.off);
    drawChrome(d, pal, w, h, headerH, footerH,
               "SSH CONNECTING",
               info.timeText,
               "ESC CANCEL CONNECTION",
               "", info.hasFocus);

    const HostProfile* p = ctrl.activeProfile();
    const int x = compact ? 10 : 18;
    int y = headerH + (compact ? 10 : 28);

    char stageLine[48] = {};
    std::snprintf(stageLine, sizeof(stageLine), "%s %s",
                  connectionStateTag(ctrl.connectionState()),
                  connectionStateLabel(ctrl.connectionState()));
    drawTruncated(d, x, y, stageLine, compact ? 36 : 46, pal.peak, pal.off);
    y += compact ? 14 : 22;

    if (p) {
        char target[80] = {};
        std::snprintf(target, sizeof(target), "%s@%s:%u",
                      p->username, p->host, static_cast<unsigned>(p->port));
        drawTruncated(d, x, y, target, compact ? 36 : 46, pal.main, pal.off);
    }
    y += compact ? 16 : 24;

    // Segmented progress bar representing stages 1..6
    int stageIdx = 1;
    switch (ctrl.connectionState()) {
        case ConnectionState::Resolving: stageIdx = 1; break;
        case ConnectionState::Connecting: stageIdx = 2; break;
        case ConnectionState::SshHandshake: stageIdx = 3; break;
        case ConnectionState::HostVerification: stageIdx = 4; break;
        case ConnectionState::Authenticating: stageIdx = 5; break;
        case ConnectionState::OpeningPty: stageIdx = 6; break;
        default: stageIdx = 1; break;
    }
    const int barW = w - x * 2;
    const int barH = compact ? 12 : 16;
    d.drawRect(x, y, barW, barH, pal.mid);
    const int segs = 6;
    const int segW = (barW - 4) / segs;
    for (int s = 0; s < stageIdx; ++s) {
        d.fillRect(x + 2 + s * segW, y + 2, segW - 2, barH - 4, pal.main);
    }
    y += barH + (compact ? 10 : 16);

    char elapsed[40] = {};
    const uint32_t sec = ctrl.connectElapsedSeconds(info.nowMs);
    static const char kSpin[] = {'-', '\\', '|', '/'};
    const char spin = kSpin[(info.nowMs / 250u) % 4u];
    std::snprintf(elapsed, sizeof(elapsed), "[%c] ELAPSED: %lus",
                  spin, static_cast<unsigned long>(sec));
    drawTruncated(d, x, y, elapsed, 32, pal.mid, pal.off);
}

void renderLocalMenuScreen(LovyanGFX& d,
                           const PhosphorPalette& pal,
                           const TerminalController& ctrl,
                           const RenderContextInfo& info,
                           bool compact) {
    const int w = compact ? 240 : 320;
    const int h = compact ? 135 : 240;
    const int headerH = compact ? 13 : 16;
    const int footerH = compact ? 13 : 16;

    d.fillScreen(pal.off);
    drawChrome(d, pal, w, h, headerH, footerH,
               "TERMINAL MENU",
               connectionStateLabel(ctrl.connectionState()),
               compact ? "UP/DN:SEL ENT:ACT ESC:TERM" : "UP/DN SELECT  ENTER RUN  ESC/Fn+ENT BACK",
               "", info.hasFocus);

    const int bodyTop = headerH + 4;
    const int rowH = compact ? 11 : 19;
    const int maxRows = compact ? 8 : static_cast<int>(TerminalController::kLocalMenuItemCount);
    const int cur = ctrl.localMenuCursor();
    int first = 0;
    if (cur >= maxRows) first = cur - maxRows + 1;

    for (int i = 0; i < maxRows; ++i) {
        const int idx = first + i;
        if (idx >= static_cast<int>(TerminalController::kLocalMenuItemCount)) break;
        const int ry = bodyTop + i * rowH;
        const bool active = (idx == cur);
        const uint16_t bg = active ? pal.main : pal.off;
        const uint16_t fg = active ? pal.black : pal.main;
        d.fillRect(8, ry, w - 16, rowH - 1, bg);
        if (active) d.drawRect(8, ry, w - 16, rowH - 1, pal.peak);

        char label[48] = {};
        ctrl.localMenuLabel(static_cast<size_t>(idx), label, sizeof(label));
        drawTruncated(d, 12, ry + (rowH - 8) / 2, label, compact ? 35 : 46, fg, bg);
    }
}

void renderHostDetailsScreen(LovyanGFX& d,
                             const PhosphorPalette& pal,
                             const TerminalController& ctrl,
                             const RenderContextInfo& info,
                             bool compact) {
    const int w = compact ? 240 : 320;
    const int h = compact ? 135 : 240;
    const int headerH = compact ? 13 : 16;
    const int footerH = compact ? 13 : 16;

    d.fillScreen(pal.off);
    drawChrome(d, pal, w, h, headerH, footerH,
               "HOST & KEY DETAILS",
               connectionStateTag(ctrl.connectionState()),
               "ENT/ESC BACK TO MENU",
               "", info.hasFocus);

    const HostProfile* p = ctrl.activeProfile();
    const SshTransportSnapshot& snap = ctrl.lastSnapshot();
    const char* fpHex = snap.hostKey.present ? snap.hostKey.fingerprintHex
                                             : (p ? p->pinnedFingerprint : "");
    const char* kt = snap.hostKey.present ? snap.hostKey.keyType
                                          : (p ? p->keyType : "");
    char fp1[40] = {}, fp2[40] = {};
    formatFingerprintTwoLines(fpHex, fp1, sizeof(fp1), fp2, sizeof(fp2));

    const int x = compact ? 8 : 14;
    int y = headerH + (compact ? 4 : 12);
    const int step = compact ? 11 : 17;

    char buf[80] = {};
    if (p) {
        std::snprintf(buf, sizeof(buf), "HOST: %s@%s:%u",
                      p->username, p->host, static_cast<unsigned>(p->port));
        drawTruncated(d, x, y, buf, compact ? 37 : 48, pal.peak, pal.off);
        y += step;
    }
    std::snprintf(buf, sizeof(buf), "STATE: %s  PTY: %dx%d",
                  connectionStateLabel(ctrl.connectionState()),
                  ctrl.terminalBuffer().cols(), ctrl.terminalBuffer().rows());
    drawTruncated(d, x, y, buf, compact ? 37 : 48, pal.main, pal.off);
    y += step;

    std::snprintf(buf, sizeof(buf), "KEY: %s", (kt && kt[0]) ? kt : "none");
    drawTruncated(d, x, y, buf, compact ? 37 : 48, pal.mid, pal.off);
    y += step;

    drawTruncated(d, x, y, fp1, 36, pal.main, pal.off);
    y += compact ? 10 : 14;
    drawTruncated(d, x, y, fp2, 36, pal.main, pal.off);
    y += step;

    std::snprintf(buf, sizeof(buf), "RX:%luB TX:%luB DROP:%lu/%lu",
                  static_cast<unsigned long>(snap.rxBytes),
                  static_cast<unsigned long>(snap.txBytes),
                  static_cast<unsigned long>(snap.rxDropped),
                  static_cast<unsigned long>(snap.txDropped));
    drawTruncated(d, x, y, buf, compact ? 37 : 48, pal.mid, pal.off);
    y += step;

    if (!compact) {
        std::snprintf(buf, sizeof(buf), "SCROLLBACK: %u/%u  BS: %s  ECHO: %s",
                      static_cast<unsigned>(ctrl.terminalBuffer().scrollbackCount()),
                      static_cast<unsigned>(ctrl.terminalBuffer().maxScrollback()),
                      ctrl.settings().backspaceMode == BackspaceMode::Del ? "DEL" : "BS",
                      ctrl.settings().localEcho ? "ON" : "OFF");
        drawTruncated(d, x, y, buf, 48, pal.mid, pal.off);
    }
}

void renderConnectionErrorScreen(LovyanGFX& d,
                                 const PhosphorPalette& pal,
                                 const TerminalController& ctrl,
                                 const RenderContextInfo& info,
                                 bool compact) {
    const int w = compact ? 240 : 320;
    const int h = compact ? 135 : 240;
    const int headerH = compact ? 13 : 16;
    const int footerH = compact ? 13 : 16;

    d.fillScreen(pal.off);
    drawChrome(d, pal, w, h, headerH, footerH,
               "SESSION ENDED",
               connectionStateTag(ctrl.connectionState()),
               compact ? "L/R:SEL ENT:ACT ESC:LIST" : "LEFT/RIGHT SELECT  ENTER CONFIRM  ESC LIST",
               "", info.hasFocus);

    const int x = compact ? 8 : 16;
    int y = headerH + (compact ? 8 : 24);

    char stLine[48] = {};
    std::snprintf(stLine, sizeof(stLine), "%s %s",
                  connectionStateTag(ctrl.connectionState()),
                  connectionStateLabel(ctrl.connectionState()));
    drawTruncated(d, x, y, stLine, compact ? 37 : 46, pal.peak, pal.off);
    y += compact ? 13 : 20;

    if (const HostProfile* p = ctrl.activeProfile()) {
        char hostLine[72] = {};
        std::snprintf(hostLine, sizeof(hostLine), "%s@%s:%u",
                      p->username, p->host, static_cast<unsigned>(p->port));
        drawTruncated(d, x, y, hostLine, compact ? 37 : 46, pal.mid, pal.off);
        y += compact ? 12 : 18;
    }

    const char* err = ctrl.lastError()[0] ? ctrl.lastError() : "No active SSH connection";
    drawTruncated(d, x, y, err, compact ? 37 : 46, pal.main, pal.off);
    y += compact ? 18 : 34;

    if (compact) {
        const int bw = 72;
        drawButton(d, 6, y, bw, 16, "[RECONN]", ctrl.errorChoice() == 0, pal);
        drawButton(d, 84, y, bw, 16, "[HOSTS]", ctrl.errorChoice() == 1, pal);
        drawButton(d, 162, y, bw, 16, "[EXIT]", ctrl.errorChoice() == 2, pal);
    } else {
        const int bw = 92;
        drawButton(d, 14, y, bw, 22, "[ RECONNECT ]", ctrl.errorChoice() == 0, pal);
        drawButton(d, 114, y, bw, 22, "[ PROFILES ]", ctrl.errorChoice() == 1, pal);
        drawButton(d, 214, y, bw, 22, "[ CONSOLE ]", ctrl.errorChoice() == 2, pal);
    }

    if (ctrl.statusNotice()[0] != '\0') {
        drawTruncated(d, x, y + (compact ? 22 : 34), ctrl.statusNotice(),
                      compact ? 37 : 46, pal.peak, pal.off);
    }
}

void renderTerminalGridSurface(LovyanGFX& d,
                               const PhosphorPalette& pal,
                               const TerminalController& ctrl,
                               const RenderContextInfo& info,
                               SurfaceRenderCache& cache,
                               uint32_t dirtyRowMask,
                               bool fullRedraw,
                               bool compact) {
    const int w = compact ? 240 : 320;
    const int h = compact ? 135 : 240;
    const int headerH = compact ? 13 : 16;
    const int footerH = compact ? 13 : 16;
    const int originX = compact ? 6 : 8;
    const int originY = compact ? 16 : 22;
    const uint8_t textScale = clampTextScale(ctrl.settings().textScale);
    const TextScaleMetrics metrics = textScaleMetrics(textScale);

    const TerminalBuffer& tb = ctrl.terminalBuffer();
    const int termCols = tb.cols();
    const int termRows = tb.rows();
    const int surfCols = compact ? internalVisibleCols(textScale) : externalVisibleCols(textScale);
    const int surfRows = compact ? internalVisibleRows(textScale) : externalVisibleRows(textScale);
    const int visCols = std::min(surfCols, termCols);
    const int visRows = std::min(surfRows, termRows);
    const int maxViewCol = std::max(0, termCols - visCols);
    const int maxViewRow = std::max(0, termRows - visRows);
    const int viewCol = (maxViewCol > 0) ? std::min(maxViewCol, ctrl.internalViewCol()) : 0;
    const int viewRow = (maxViewRow > 0) ? std::min(maxViewRow, ctrl.internalViewRow()) : 0;

    const size_t scrollOff = ctrl.scrollOffset();
    const bool cursorShown = (scrollOff == 0 && tb.cursorVisible());
    const int curR = tb.cursorRow();
    const int curC = tb.cursorCol();

    char titleBuf[kMaxTitleLen + 1] = {};
    if (tb.title()[0] != '\0') {
        copyBounded(titleBuf, sizeof(titleBuf), tb.title());
    } else if (const HostProfile* p = ctrl.activeProfile()) {
        copyBounded(titleBuf, sizeof(titleBuf), p->name);
    } else {
        copyBounded(titleBuf, sizeof(titleBuf), "TERMINAL");
    }

    char hdrRight[24] = {};
    if (scrollOff > 0) {
        std::snprintf(hdrRight, sizeof(hdrRight), "SB:-%u %s",
                      static_cast<unsigned>(scrollOff), metrics.label);
    } else if (compact) {
        std::snprintf(hdrRight, sizeof(hdrRight), "%s %s R%d",
                      connectionStateTag(ctrl.connectionState()),
                      metrics.label, viewRow);
    } else {
        std::snprintf(hdrRight, sizeof(hdrRight), "%s %s %s",
                      connectionStateTag(ctrl.connectionState()),
                      metrics.label, info.timeText);
    }

    const bool viewportShifted =
        (!cache.initialized) ||
        (cache.lastScreen != TerminalScreen::Terminal) ||
        (cache.lastScrollOffset != scrollOff) ||
        (cache.lastViewCol != viewCol) ||
        (cache.lastViewRow != viewRow) ||
        (cache.lastTermCols != termCols) ||
        (cache.lastTermRows != termRows) ||
        (cache.lastTextScale != textScale);

    const bool chromeChanged =
        fullRedraw || viewportShifted ||
        (cache.lastHasFocus != info.hasFocus) ||
        (std::strcmp(cache.lastTitle, titleBuf) != 0) ||
        (std::strcmp(cache.lastHeaderRight, hdrRight) != 0);

    if (fullRedraw || viewportShifted) {
        d.fillScreen(pal.off);
        if (!compact) {
            d.drawRect(4, 19, 312, 200, pal.grid);
        }
    }

    if (chromeChanged) {
        const char* fLeft = (scrollOff > 0)
                                ? (compact ? "Fn+U/D:SCRL ESC:LIVE"
                                           : "Fn+UP/DN SCROLL  ESC LIVE  Fn+ENT MENU")
                                : (compact ? "^-/+Z Fn+ENT:M Fn+U/D"
                                           : "^-/+ ZOOM  Fn+ENT MENU  Fn+UP/DN SCRL");
        const char* fRight = tb.altScreenActive() ? "ALT" : (info.hasFocus ? "FOC" : "2ND");
        drawChrome(d, pal, w, h, headerH, footerH, titleBuf, hdrRight, fLeft, fRight, info.hasFocus);
    }

    uint32_t rowsToDraw = (fullRedraw || viewportShifted)
                              ? ((1u << static_cast<uint32_t>(termRows)) - 1u)
                              : dirtyRowMask;
    if (cache.lastCursorRow >= 0 && cache.lastCursorRow < termRows &&
        (cache.lastCursorRow != curR || cache.lastCursorCol != curC ||
         cache.lastCursorVisible != cursorShown)) {
        rowsToDraw |= (1u << static_cast<uint32_t>(cache.lastCursorRow));
    }
    if (curR >= 0 && curR < termRows &&
        (cache.lastCursorRow != curR || cache.lastCursorCol != curC ||
         cache.lastCursorVisible != cursorShown)) {
        rowsToDraw |= (1u << static_cast<uint32_t>(curR));
    }

    for (int vr = 0; vr < visRows; ++vr) {
        const int termRow = viewRow + vr;
        if (termRow < 0 || termRow >= termRows) continue;
        if ((rowsToDraw & (1u << static_cast<uint32_t>(termRow))) == 0) continue;

        const TerminalCell* cells = tb.rowPtr(termRow, scrollOff);
        int cursorSliceCol = -1;
        if (cursorShown && termRow == curR && curC >= viewCol && curC < viewCol + visCols) {
            cursorSliceCol = curC - viewCol;
        }
        drawTerminalRowSlice(d, pal, cells, termCols, viewCol, visCols,
                             originX, originY + vr * metrics.cellH,
                             cursorSliceCol, metrics);
    }

    cache.initialized = true;
    cache.lastScreen = TerminalScreen::Terminal;
    cache.lastCursorRow = curR;
    cache.lastCursorCol = curC;
    cache.lastCursorVisible = cursorShown;
    cache.lastScrollOffset = scrollOff;
    cache.lastViewCol = viewCol;
    cache.lastViewRow = viewRow;
    cache.lastTermCols = termCols;
    cache.lastTermRows = termRows;
    cache.lastTextScale = textScale;
    cache.lastHasFocus = info.hasFocus;
    copyBounded(cache.lastTitle, sizeof(cache.lastTitle), titleBuf);
    copyBounded(cache.lastHeaderRight, sizeof(cache.lastHeaderRight), hdrRight);
}

void renderSurface(LovyanGFX& d,
                   const PhosphorPalette& pal,
                   const TerminalController& ctrl,
                   const RenderContextInfo& info,
                   SurfaceRenderCache& cache,
                   uint32_t dirtyRowMask,
                   bool fullRedraw,
                   bool compact) {
    const TerminalScreen scr = ctrl.screen();
    if (scr == TerminalScreen::Terminal) {
        renderTerminalGridSurface(d, pal, ctrl, info, cache, dirtyRowMask, fullRedraw, compact);
        return;
    }

    cache.initialized = true;
    cache.lastScreen = scr;
    cache.lastHasFocus = info.hasFocus;

    switch (scr) {
        case TerminalScreen::ProfileList:
            renderProfileListScreen(d, pal, ctrl, info, compact);
            break;
        case TerminalScreen::ProfileEdit:
            renderProfileEditScreen(d, pal, ctrl, info, compact);
            break;
        case TerminalScreen::PasswordPrompt:
            renderPasswordPromptScreen(d, pal, ctrl, info, compact);
            break;
        case TerminalScreen::HostKeyFirstUse:
            renderHostKeyFirstUseScreen(d, pal, ctrl, info, compact);
            break;
        case TerminalScreen::HostKeyMismatch:
            renderHostKeyMismatchScreen(d, pal, ctrl, info, compact);
            break;
        case TerminalScreen::Connecting:
            renderConnectingScreen(d, pal, ctrl, info, compact);
            break;
        case TerminalScreen::LocalMenu:
            renderLocalMenuScreen(d, pal, ctrl, info, compact);
            break;
        case TerminalScreen::HostDetails:
            renderHostDetailsScreen(d, pal, ctrl, info, compact);
            break;
        case TerminalScreen::ConnectionError:
            renderConnectionErrorScreen(d, pal, ctrl, info, compact);
            break;
        case TerminalScreen::Terminal:
            break;
    }
}

}  // namespace

void TerminalRenderer::invalidateAll() {
    extCache_.invalidate();
    intCache_.invalidate();
}

void TerminalRenderer::renderExternal(LovyanGFX& d,
                                      const TerminalController& ctrl,
                                      const RenderContextInfo& info,
                                      uint32_t dirtyRowMask,
                                      bool fullRedraw) {
    renderSurface(d, kExternalPalette, ctrl, info, extCache_, dirtyRowMask, fullRedraw, false);
}

void TerminalRenderer::renderInternal(LovyanGFX& d,
                                      const TerminalController& ctrl,
                                      const RenderContextInfo& info,
                                      uint32_t dirtyRowMask,
                                      bool fullRedraw) {
    renderSurface(d, kInternalPalette, ctrl, info, intCache_, dirtyRowMask, fullRedraw, true);
}

}  // namespace terminal_app
