#pragma once

#include <cstddef>
#include <cstdint>
#include "TerminalTypes.h"

namespace terminal_app {

// Bounded password buffer that wipes its backing bytes on clear() and destruction.
template <size_t MaxLen = kMaxPasswordLen>
class PasswordBuffer {
public:
    PasswordBuffer() { clear(); }
    ~PasswordBuffer() { clear(); }

    PasswordBuffer(const PasswordBuffer&) = delete;
    PasswordBuffer& operator=(const PasswordBuffer&) = delete;

    bool append(char c) {
        if (length_ >= MaxLen || static_cast<uint8_t>(c) < 0x20 || static_cast<uint8_t>(c) > 0x7E) {
            return false;
        }
        data_[length_++] = c;
        data_[length_] = '\0';
        return true;
    }

    bool setFrom(const char* src) {
        clear();
        if (!src) return true;
        while (*src != '\0' && length_ < MaxLen) {
            data_[length_++] = *src++;
        }
        data_[length_] = '\0';
        return *src == '\0';
    }

    bool backspace() {
        if (length_ == 0) return false;
        --length_;
        secureZeroMemory(&data_[length_], 1);
        data_[length_] = '\0';
        return true;
    }

    void clear() {
        secureZeroMemory(data_, sizeof(data_));
        length_ = 0;
    }

    size_t length() const { return length_; }
    size_t capacity() const { return MaxLen; }
    bool empty() const { return length_ == 0; }
    const char* c_str() const { return data_; }
    const char* rawStorage() const { return data_; }
    size_t rawStorageSize() const { return sizeof(data_); }

    void copyMasked(char* out, size_t cap, char maskChar = '*') const {
        if (!out || cap == 0) return;
        const size_t n = (length_ < cap - 1) ? length_ : (cap - 1);
        for (size_t i = 0; i < n; ++i) {
            out[i] = maskChar;
        }
        out[n] = '\0';
    }

private:
    char data_[MaxLen + 1];
    size_t length_ = 0;
};

}  // namespace terminal_app
