#pragma once

#include <cstddef>
#include <cstdint>

namespace terminal_app {

// Fixed-capacity byte ring buffer with explicit overflow accounting.
// Designed for bounded transport <-> UI queues without dynamic allocation.
template <size_t Capacity>
class FixedByteRing {
public:
    static_assert(Capacity >= 2, "Ring capacity must be at least 2");

    void clear() {
        head_ = 0;
        tail_ = 0;
        count_ = 0;
        droppedBytes_ = 0;
    }

    size_t capacity() const { return Capacity; }
    size_t size() const { return count_; }
    size_t freeSpace() const { return Capacity - count_; }
    bool empty() const { return count_ == 0; }
    bool full() const { return count_ == Capacity; }
    uint32_t droppedBytes() const { return droppedBytes_; }

    size_t write(const uint8_t* data, size_t len) {
        if (!data || len == 0) return 0;
        size_t written = 0;
        while (written < len && count_ < Capacity) {
            buf_[head_] = data[written++];
            head_ = (head_ + 1) % Capacity;
            ++count_;
        }
        if (written < len) {
            droppedBytes_ += static_cast<uint32_t>(len - written);
        }
        return written;
    }

    bool push(uint8_t b) {
        return write(&b, 1) == 1;
    }

    size_t read(uint8_t* out, size_t maxLen) {
        if (!out || maxLen == 0) return 0;
        size_t n = 0;
        while (n < maxLen && count_ > 0) {
            out[n++] = buf_[tail_];
            tail_ = (tail_ + 1) % Capacity;
            --count_;
        }
        return n;
    }

    bool pop(uint8_t& out) {
        return read(&out, 1) == 1;
    }

private:
    uint8_t buf_[Capacity] = {};
    size_t head_ = 0;
    size_t tail_ = 0;
    size_t count_ = 0;
    uint32_t droppedBytes_ = 0;
};

}  // namespace terminal_app
