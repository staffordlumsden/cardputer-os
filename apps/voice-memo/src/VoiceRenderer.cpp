#include "VoiceRenderer.h"

#include "VoiceMath.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace cardputer_os {
namespace voice_memo_app {

namespace {

constexpr int kEqX0 = 10;
constexpr int kEqTop = 44;
constexpr int kEqBot = 108;
constexpr int kEqH = kEqBot - kEqTop;  // 64 px -> 16 segments of 4 px
constexpr int kMaxSegs = kEqH / 4;
constexpr int kBarW = 15;
constexpr int kBarStep = 19;

constexpr size_t kVisibleMemoRows = 4;

void drawTextScaled(LovyanGFX& d,
                    int x,
                    int y,
                    const char* text,
                    int maxWidthPx,
                    float scale,
                    uint16_t fg,
                    uint16_t bg) {
    if (!text) return;
    const int charW = std::max(1, static_cast<int>(std::lround(6.0f * scale)));
    if (maxWidthPx < charW) return;
    const size_t maxChars = static_cast<size_t>(maxWidthPx / charW);
    char buf[64];
    const size_t len = std::strlen(text);
    const size_t cap = std::min(maxChars, sizeof(buf) - 1);
    if (len <= cap) {
        std::memcpy(buf, text, len);
        buf[len] = '\0';
    } else if (cap >= 2) {
        std::memcpy(buf, text, cap - 1);
        buf[cap - 1] = '~';
        buf[cap] = '\0';
    } else {
        buf[0] = '\0';
    }
    d.setFont(&fonts::Font0);
    d.setTextWrap(false);
    d.setTextSize(scale);
    d.setTextColor(fg, bg);
    d.setCursor(x, y);
    d.print(buf);
}

void drawFieldIfChanged(LovyanGFX& d,
                        int x,
                        int y,
                        int w,
                        int h,
                        const char* nextText,
                        char* cacheBuf,
                        size_t cacheCap,
                        float scale,
                        uint16_t fg,
                        uint16_t bg,
                        bool force) {
    if (!force && std::strcmp(cacheBuf, nextText) == 0) {
        return;
    }
    d.fillRect(x, y, w, h, bg);
    drawTextScaled(d, x, y, nextText, w, scale, fg, bg);
    std::strncpy(cacheBuf, nextText, cacheCap - 1);
    cacheBuf[cacheCap - 1] = '\0';
}

const char* modeBadge(VoiceMode mode) {
    switch (mode) {
        case VoiceMode::Recording: return "[REC]";
        case VoiceMode::Playing: return "[PLAY]";
        default: return "[MON]";
    }
}

}  // namespace

void VoiceRenderer::begin() {
    invalidateAll();
}

void VoiceRenderer::invalidateAll() {
    extInit_ = false;
    intInit_ = false;
    prevExtHeader_[0] = '\0';
    prevMicDb_[0] = '\0';
    prevMicPeak_[0] = '\0';
    prevMicHz_[0] = '\0';
    prevTimer_[0] = '\0';
    prevStatus_[0] = '\0';
    for (size_t i = 0; i < kEqBands; ++i) {
        prevBarSegs_[i] = 0;
        prevPeakY_[i] = -1;
        prevIntBars_[i] = 0;
    }
    prevVuPx_ = 0;
    prevVolPx_ = -1;
    prevIntVolPx_ = -1;
    prevMemoCount_ = 9999;
    prevSelectedMemo_ = 9999;
    prevScrollOffset_ = 9999;

    prevIntHeader_[0] = '\0';
    prevIntDbHz_[0] = '\0';
    prevIntMemo_[0] = '\0';
}

void VoiceRenderer::drawExternalStaticChrome(LovyanGFX& d) {
    const PhosphorPalette& pal = kExternalPalette;
    const int w = d.width();
    const int h = d.height();

    d.fillScreen(pal.off);
    d.drawRect(0, 0, w, h, pal.mid);
    d.drawFastHLine(1, 17, w - 2, pal.mid);

    // Microphone telemetry labels (y=20..39)
    drawTextScaled(d, 10, 20, "LEVEL", 40, 1.0f, pal.mid, pal.off);
    drawTextScaled(d, 98, 20, "PEAK", 36, 1.0f, pal.mid, pal.off);
    drawTextScaled(d, 162, 20, "DOM FREQ", 64, 1.0f, pal.mid, pal.off);
    drawTextScaled(d, 250, 20, "TIMER", 48, 1.0f, pal.mid, pal.off);

    // 16-band FFT spectrum frame (y=42..110)
    d.drawRect(6, kEqTop - 2, 308, kEqH + 4, pal.mid);
    for (int g = 1; g <= 3; ++g) {
        const int gy = kEqTop + (kEqH * g) / 4;
        d.drawFastHLine(7, gy, 3, pal.grid);
        d.drawFastHLine(310, gy, 3, pal.grid);
    }

    // Frequency axis labels
    drawTextScaled(d, 10, 112, "125", 24, 1.0f, pal.mid, pal.off);
    drawTextScaled(d, 67, 112, "312", 24, 1.0f, pal.mid, pal.off);
    drawTextScaled(d, 124, 112, "750", 24, 1.0f, pal.mid, pal.off);
    drawTextScaled(d, 181, 112, "1.8K", 28, 1.0f, pal.mid, pal.off);
    drawTextScaled(d, 238, 112, "4.0K", 28, 1.0f, pal.mid, pal.off);
    drawTextScaled(d, 290, 112, "7.8K", 28, 1.0f, pal.mid, pal.off);

    // Horizontal -dBFS VU bar (left) + visible Volume Control (right) (y=122..133)
    drawTextScaled(d, 8, 124, "-dB", 24, 1.0f, pal.mid, pal.off);
    d.drawRect(36, 122, 166, 11, pal.mid);
    drawTextScaled(d, 206, 124, "VOL", 20, 1.0f, pal.mid, pal.off);
    d.drawRect(226, 122, 11, 11, pal.mid);
    drawTextScaled(d, 229, 124, "-", 8, 1.0f, pal.peak, pal.off);
    d.drawRect(239, 122, 60, 11, pal.mid);
    d.drawRect(301, 122, 11, 11, pal.mid);
    drawTextScaled(d, 304, 124, "+", 8, 1.0f, pal.peak, pal.off);

    // SD Voice Memos list frame (y=138..218)
    d.drawFastHLine(1, 137, w - 2, pal.mid);
    drawTextScaled(d, 8, 141, "SD RECORDINGS (/recordings)", 200, 1.0f, pal.peak, pal.off);
    d.drawRect(6, 152, 308, 56, pal.mid);

    // Footer (y=222..238)
    d.drawFastHLine(1, h - 18, w - 2, pal.mid);
    drawTextScaled(d, 6, h - 13,
                   "R:REC  ENT:PLAY/STOP  ;/,:SEL  +/-:VOL  D:DEL  Q:EXIT",
                   w - 12, 1.0f, pal.mid, pal.off);
}

void VoiceRenderer::renderExternal(LovyanGFX& d, const VoiceModel& model) {
    const PhosphorPalette& pal = kExternalPalette;
    const bool firstDraw = !extInit_;
    if (firstDraw) {
        drawExternalStaticChrome(d);
        extInit_ = true;
    }

    // Header
    char hdr[48];
    const unsigned volPct = (static_cast<unsigned>(model.volume) * 100u) / 255u;
    std::snprintf(hdr, sizeof(hdr), "VOICE MEMO  %s  %s  VOL:%u%%",
                  modeBadge(model.mode),
                  model.sdMounted ? "[SD]" : "[NO SD]",
                  volPct);
    drawFieldIfChanged(d, 6, 5, 308, 10, hdr, prevExtHeader_, sizeof(prevExtHeader_),
                       1.0f, model.mode == VoiceMode::Recording ? pal.peak : pal.main,
                       pal.off, firstDraw);

    // Mic numeric readouts + timer
    char dbBuf[16];
    char pkBuf[16];
    char hzBuf[16];
    char tmBuf[16];
    std::snprintf(dbBuf, sizeof(dbBuf), "%5.1f dB", model.mic.dbFs);
    std::snprintf(pkBuf, sizeof(pkBuf), "%5.1f", model.mic.peakDbFs);
    if (model.mic.dominantHz > 0) {
        std::snprintf(hzBuf, sizeof(hzBuf), "%4u Hz", static_cast<unsigned>(model.mic.dominantHz));
    } else {
        std::snprintf(hzBuf, sizeof(hzBuf), "  -- Hz");
    }

    if (model.mode == VoiceMode::Recording) {
        formatDuration(model.recordSec, tmBuf, sizeof(tmBuf));
    } else if (model.mode == VoiceMode::Playing) {
        char pos[8], tot[8];
        formatDuration(model.playPosSec, pos, sizeof(pos));
        formatDuration(model.playTotalSec, tot, sizeof(tot));
        std::snprintf(tmBuf, sizeof(tmBuf), "%s/%s", pos, tot);
    } else {
        std::snprintf(tmBuf, sizeof(tmBuf), "--:--");
    }

    drawFieldIfChanged(d, 10, 29, 82, 11, dbBuf, prevMicDb_, sizeof(prevMicDb_),
                       1.0f, pal.peak, pal.off, firstDraw);
    drawFieldIfChanged(d, 98, 29, 58, 11, pkBuf, prevMicPeak_, sizeof(prevMicPeak_),
                       1.0f, pal.main, pal.off, firstDraw);
    drawFieldIfChanged(d, 162, 29, 80, 11, hzBuf, prevMicHz_, sizeof(prevMicHz_),
                       1.0f, pal.peak, pal.off, firstDraw);
    drawFieldIfChanged(d, 250, 29, 64, 11, tmBuf, prevTimer_, sizeof(prevTimer_),
                       1.0f, model.mode == VoiceMode::Recording ? pal.peak : pal.main,
                       pal.off, firstDraw);

    // 16-band segmented FFT bars + peak-hold ticks
    for (size_t i = 0; i < kEqBands; ++i) {
        const int bx = kEqX0 + static_cast<int>(i) * kBarStep;
        const int newSegs = (static_cast<int>(model.mic.bands[i]) * kMaxSegs) / 100;
        const int oldSegs = prevBarSegs_[i];

        if (newSegs > oldSegs) {
            for (int s = oldSegs; s < newSegs; ++s) {
                const int sy = kEqBot - (s + 1) * 4;
                uint16_t col = pal.mid;
                if (s >= (kMaxSegs * 80) / 100) col = pal.peak;
                else if (s >= (kMaxSegs * 45) / 100) col = pal.main;
                d.fillRect(bx, sy, kBarW, 3, col);
            }
        } else if (newSegs < oldSegs) {
            const int eraseTop = kEqBot - oldSegs * 4;
            const int eraseH = (oldSegs - newSegs) * 4;
            d.fillRect(bx, eraseTop, kBarW, eraseH, pal.off);
        }
        prevBarSegs_[i] = newSegs;

        const int peakSegs = (static_cast<int>(model.mic.peakHold[i]) * kMaxSegs) / 100;
        const int newPeakY = (peakSegs > 0) ? (kEqBot - peakSegs * 4) : -1;
        const int oldPeakY = prevPeakY_[i];
        if (oldPeakY != newPeakY) {
            if (oldPeakY >= kEqTop) {
                const int activeTop = kEqBot - newSegs * 4;
                if (oldPeakY < activeTop) {
                    d.fillRect(bx, oldPeakY, kBarW, 2, pal.off);
                }
            }
            if (newPeakY >= kEqTop) {
                d.fillRect(bx, newPeakY, kBarW, 2, pal.peak);
            }
            prevPeakY_[i] = newPeakY;
        }
    }

    // Horizontal -dB VU bar
    const int vuPx = std::max(0, std::min(162, static_cast<int>(((model.mic.dbFs + 60.0f) / 60.0f) * 162.0f)));
    if (vuPx > prevVuPx_) {
        d.fillRect(38 + prevVuPx_, 124, vuPx - prevVuPx_, 7, pal.main);
    } else if (vuPx < prevVuPx_) {
        d.fillRect(38 + vuPx, 124, prevVuPx_ - vuPx, 7, pal.off);
    }
    prevVuPx_ = vuPx;

    // Visible Volume bar
    const int volPx = std::max(0, std::min(56, (static_cast<int>(model.volume) * 56) / 255));
    if (firstDraw || volPx != prevVolPx_) {
        if (volPx > 0) {
            d.fillRect(241, 124, volPx, 7, model.volume >= 200 ? pal.peak : pal.main);
        }
        if (volPx < 56) {
            d.fillRect(241 + volPx, 124, 56 - volPx, 7, pal.off);
        }
        prevVolPx_ = volPx;
    }

    // SD Recordings List
    if (firstDraw || prevMemoCount_ != model.memoCount ||
        prevSelectedMemo_ != model.selectedMemo ||
        prevScrollOffset_ != model.scrollOffset ||
        prevListMode_ != model.mode) {
        d.fillRect(7, 153, 306, 54, pal.off);
        if (!model.sdMounted) {
            drawTextScaled(d, 14, 174, "NO SD CARD MOUNTED", 280, 1.0f, pal.mid, pal.off);
        } else if (model.memoCount == 0) {
            drawTextScaled(d, 14, 174, "NO RECORDINGS YET - PRESS [R] TO RECORD",
                           290, 1.0f, pal.mid, pal.off);
        } else {
            for (size_t r = 0; r < kVisibleMemoRows; ++r) {
                const size_t idx = model.scrollOffset + r;
                if (idx >= model.memoCount) break;
                const MemoEntry& m = model.memos[idx];
                const int ry = 155 + static_cast<int>(r) * 13;
                const bool sel = (idx == model.selectedMemo);
                const uint16_t bg = sel ? pal.main : pal.off;
                const uint16_t fg = sel ? pal.black : pal.main;
                if (sel) {
                    d.fillRect(8, ry - 1, 304, 12, bg);
                }
                char dur[8];
                formatDuration(m.durationSec, dur, sizeof(dur));
                char rowTxt[48];
                const unsigned kb = std::max(1u, static_cast<unsigned>((m.sizeBytes + 512u) / 1024u));
                std::snprintf(rowTxt, sizeof(rowTxt), "%c %-16s  %s  %4u KB",
                              sel ? '>' : ' ', m.filename, dur, kb);
                drawTextScaled(d, 12, ry + 1, rowTxt, 296, 1.0f, fg, bg);
            }
        }
        prevMemoCount_ = model.memoCount;
        prevSelectedMemo_ = model.selectedMemo;
        prevScrollOffset_ = model.scrollOffset;
        prevListMode_ = model.mode;
    }

    drawFieldIfChanged(d, 8, 210, 304, 10, model.statusMsg, prevStatus_, sizeof(prevStatus_),
                       1.0f, pal.peak, pal.off, firstDraw);
}

void VoiceRenderer::drawInternalStaticChrome(LovyanGFX& d) {
    const PhosphorPalette& pal = kInternalPalette;
    const int w = d.width();
    const int h = d.height();
    d.fillScreen(pal.off);
    d.drawRect(0, 0, w, h, pal.mid);
    d.drawFastHLine(1, 14, w - 2, pal.mid);
    d.drawRect(6, 32, 228, 56, pal.mid);
    drawTextScaled(d, 6, 108, "VOL-", 26, 1.0f, pal.mid, pal.off);
    d.drawRect(34, 107, 186, 9, pal.mid);
    drawTextScaled(d, 224, 108, "+", 10, 1.0f, pal.peak, pal.off);
    d.drawFastHLine(1, h - 15, w - 2, pal.mid);
    drawTextScaled(d, 6, h - 11, "R:REC ENT:PLAY +/-:VOL Q:EXIT",
                   w - 12, 1.0f, pal.mid, pal.off);
}

void VoiceRenderer::renderInternal(LovyanGFX& d, const VoiceModel& model) {
    const PhosphorPalette& pal = kInternalPalette;
    const bool firstDraw = !intInit_;
    if (firstDraw) {
        drawInternalStaticChrome(d);
        intInit_ = true;
    }

    char hdr[36];
    char tm[8];
    formatDuration(model.mode == VoiceMode::Recording ? model.recordSec : model.playPosSec,
                   tm, sizeof(tm));
    std::snprintf(hdr, sizeof(hdr), "VOICE %s %s %s",
                  modeBadge(model.mode),
                  tm,
                  model.sdMounted ? "SD" : "--");
    drawFieldIfChanged(d, 6, 4, 228, 9, hdr, prevIntHeader_, sizeof(prevIntHeader_),
                       1.0f, model.mode == VoiceMode::Recording ? pal.peak : pal.main,
                       pal.off, firstDraw);

    char dbHz[32];
    if (model.mic.dominantHz > 0) {
        std::snprintf(dbHz, sizeof(dbHz), "%5.1f dB   %4u Hz",
                      model.mic.dbFs, static_cast<unsigned>(model.mic.dominantHz));
    } else {
        std::snprintf(dbHz, sizeof(dbHz), "%5.1f dB     -- Hz", model.mic.dbFs);
    }
    drawFieldIfChanged(d, 8, 19, 224, 10, dbHz, prevIntDbHz_, sizeof(prevIntDbHz_),
                       1.0f, pal.peak, pal.off, firstDraw);

    // Compact 16-band EQ inside (6, 32, 228, 56) -> 12 px bar + 2 px gap
    constexpr int kIntEqBot = 86;
    constexpr int kIntMaxSegs = 13;  // 13 * 4 = 52 px
    for (size_t i = 0; i < kEqBands; ++i) {
        const int bx = 10 + static_cast<int>(i) * 14;
        const int newSegs = (static_cast<int>(model.mic.bands[i]) * kIntMaxSegs) / 100;
        const int oldSegs = prevIntBars_[i];
        if (newSegs > oldSegs) {
            for (int s = oldSegs; s < newSegs; ++s) {
                const int sy = kIntEqBot - (s + 1) * 4;
                const uint16_t col = (s >= 10) ? pal.peak : ((s >= 5) ? pal.main : pal.mid);
                d.fillRect(bx, sy, 11, 3, col);
            }
        } else if (newSegs < oldSegs) {
            const int eraseTop = kIntEqBot - oldSegs * 4;
            d.fillRect(bx, eraseTop, 11, (oldSegs - newSegs) * 4, pal.off);
        }
        prevIntBars_[i] = newSegs;
    }

    char memoTxt[36];
    if (model.memoCount > 0 && model.selectedMemo < model.memoCount) {
        char dur[8];
        formatDuration(model.memos[model.selectedMemo].durationSec, dur, sizeof(dur));
        std::snprintf(memoTxt, sizeof(memoTxt), "> %s (%s)",
                      model.memos[model.selectedMemo].filename, dur);
    } else {
        std::snprintf(memoTxt, sizeof(memoTxt), "%s", model.statusMsg);
    }
    drawFieldIfChanged(d, 6, 92, 228, 11, memoTxt, prevIntMemo_, sizeof(prevIntMemo_),
                       1.0f, pal.main, pal.off, firstDraw);

    const int intVolPx = std::max(0, std::min(182, (static_cast<int>(model.volume) * 182) / 255));
    if (firstDraw || intVolPx != prevIntVolPx_) {
        if (intVolPx > 0) {
            d.fillRect(36, 109, intVolPx, 5, model.volume >= 200 ? pal.peak : pal.main);
        }
        if (intVolPx < 182) {
            d.fillRect(36 + intVolPx, 109, 182 - intVolPx, 5, pal.off);
        }
        prevIntVolPx_ = intVolPx;
    }
}

}  // namespace voice_memo_app
}  // namespace cardputer_os
