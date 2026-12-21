#include "TlsRootBundle.h"

namespace cardputer_os {
namespace rss_reader {
namespace {
size_t get16(const uint8_t* value) {
    return (static_cast<size_t>(value[0]) << 8) | value[1];
}
}  // namespace

bool TlsRootBundle::open(const uint8_t* data, size_t length) {
    data_ = nullptr;
    count_ = 0;
    if (!data || length < 6 || length > kMaxBytes) return false;
    const size_t count = get16(data);
    if (!count || count > kMaxRoots) return false;
    size_t offset = 2;
    for (size_t i = 0; i < count; ++i) {
        if (length - offset < 4) return false;
        const size_t subjectLength = get16(data + offset);
        const size_t keyLength = get16(data + offset + 2);
        if (!subjectLength || !keyLength || subjectLength > 2048 || keyLength > 2048) return false;
        if (subjectLength + keyLength > length - offset - 4) return false;
        offsets_[i] = static_cast<uint32_t>(offset);
        offset += 4 + subjectLength + keyLength;
    }
    if (offset != length) return false;
    data_ = data;
    count_ = count;
    return true;
}

bool TlsRootBundle::root(size_t index, TlsRootKey& output) const {
    if (!data_ || index >= count_) return false;
    const uint8_t* entry = data_ + offsets_[index];
    output.subjectLength = get16(entry);
    output.keyLength = get16(entry + 2);
    output.subject = entry + 4;
    output.key = output.subject + output.subjectLength;
    return true;
}

}  // namespace rss_reader
}  // namespace cardputer_os
