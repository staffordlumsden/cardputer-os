#pragma once

#include <cstddef>
#include <cstdint>
#include <cctype>
#include <string>

class String {
public:
    String() = default;
    explicit String(const std::string& value) : value_(value) {}
    bool isEmpty() const { return value_.empty(); }
    const char* c_str() const { return value_.c_str(); }
    bool equalsIgnoreCase(const char* other) const {
        size_t i = 0;
        for (; i < value_.size(); ++i) {
            if (!other[i] || std::tolower(static_cast<unsigned char>(value_[i])) !=
                             std::tolower(static_cast<unsigned char>(other[i]))) return false;
        }
        return other[i] == '\0';
    }
private:
    std::string value_;
};

struct FakeSerial {
    template <typename... Args> void printf(const char*, Args...) {}
};
extern FakeSerial Serial;
struct FakeEsp { unsigned getFreeHeap() const { return 100000; } };
extern FakeEsp ESP;
extern uint32_t fakeNow;
inline uint32_t millis() { return ++fakeNow; }
