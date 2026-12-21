#pragma once

#include <cstddef>
#include <cstdint>
#include "TerminalBuffer.h"

namespace terminal_app {

using TerminalReplyCallback = void (*)(const char* data, size_t len, void* ctx);

class AnsiParser {
public:
    static constexpr size_t kMaxCsiParams = 16;
    static constexpr size_t kMaxCsiBytes = 64;
    static constexpr size_t kMaxOscBuf = 96;
    static constexpr size_t kMaxOscTotalBytes = 256;
    static constexpr size_t kMaxDcsTotalBytes = 256;

    explicit AnsiParser(TerminalBuffer& buffer);

    void reset();
    void setReplyCallback(TerminalReplyCallback cb, void* ctx) {
        replyCb_ = cb;
        replyCtx_ = ctx;
    }

    void feed(uint8_t byte);
    void feed(const uint8_t* data, size_t len);
    void feed(const char* text);

    uint32_t malformedSequenceCount() const { return malformedCount_; }

private:
    enum class State : uint8_t {
        Ground = 0,
        Esc,
        EscCharset,
        CsiEntry,
        Osc,
        OscEsc,
        DcsSkip,
        DcsEsc,
    };

    void resetSequenceBuffers();
    void handleGroundByte(uint8_t b);
    void handleC0(uint8_t b);
    void emitUnicodeCodepoint(uint32_t cp);
    void flushIncompleteUtf8();

    void handleEscByte(uint8_t b);
    void handleCsiByte(uint8_t b);
    void dispatchCsi(char finalByte);
    void dispatchSgr();
    void dispatchDecPrivateMode(bool enable);
    void handleOscByte(uint8_t b);
    void finishOsc();
    void handleDcsByte(uint8_t b);

    int paramOrDefault(size_t index, int defVal) const;

    TerminalBuffer& buf_;
    State state_ = State::Ground;

    // UTF-8 incremental decoder state
    uint32_t utf8Codepoint_ = 0;
    uint8_t utf8Expected_ = 0;
    uint8_t utf8Seen_ = 0;
    uint32_t utf8MinValid_ = 0;

    // CSI accumulator
    int csiParams_[kMaxCsiParams]{};
    size_t csiParamCount_ = 0;
    bool csiHasDigits_ = false;
    bool csiPrivate_ = false;
    bool csiOverflow_ = false;
    char csiIntermediate_ = '\0';
    size_t csiRawCount_ = 0;

    // OSC accumulator
    char oscBuf_[kMaxOscBuf + 1]{};
    size_t oscLen_ = 0;
    size_t oscTotalBytes_ = 0;

    // DCS/APC/PM skip counter
    size_t dcsTotalBytes_ = 0;

    uint32_t malformedCount_ = 0;
    TerminalReplyCallback replyCb_ = nullptr;
    void* replyCtx_ = nullptr;
};

}  // namespace terminal_app
