#pragma once

#include <cstddef>
#include <cstdint>

namespace cardputer_os {
namespace rss_reader {

struct TlsRootKey {
    const uint8_t* subject = nullptr;
    size_t subjectLength = 0;
    const uint8_t* key = nullptr;
    size_t keyLength = 0;
};

// Read-only view of the legacy ESP-IDF subject/SPKI bundle. Never trusts SD
// input or downloads new anchors. Bounded indexing also handles duplicate DNs.
class TlsRootBundle {
public:
    static constexpr size_t kMaxRoots = 200;
    static constexpr size_t kMaxBytes = 65536;
    bool open(const uint8_t* data, size_t length);
    size_t count() const { return count_; }
    bool root(size_t index, TlsRootKey& output) const;

private:
    const uint8_t* data_ = nullptr;
    size_t count_ = 0;
    uint32_t offsets_[kMaxRoots] = {};
};

}  // namespace rss_reader
}  // namespace cardputer_os
