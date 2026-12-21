#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

class String {
public:
    String() = default;
    explicit String(const std::string& value) : value_(value) {}
    bool isEmpty() const { return value_.empty(); }
    size_t length() const { return value_.length(); }
    char operator[](size_t index) const { return value_[index]; }
    bool startsWith(const char* prefix) const { return value_.find(prefix) == 0; }

private:
    std::string value_;
};

struct FakeSerial {
    template <typename... Args>
    void printf(const char*, Args...) {}
};
extern FakeSerial Serial;

inline uint32_t millis() {
    static uint32_t now = 0;
    return ++now;
}
