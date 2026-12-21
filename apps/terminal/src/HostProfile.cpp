#include "HostProfile.h"

#include <cctype>
#include <cstdio>
#include <cstring>

namespace terminal_app {

namespace {

bool isHexChar(char c) {
    return (c >= '0' && c <= '9') ||
           (c >= 'a' && c <= 'f') ||
           (c >= 'A' && c <= 'F');
}

char toLowerAscii(char c) {
    if (c >= 'A' && c <= 'Z') return static_cast<char>(c - 'A' + 'a');
    return c;
}

char toUpperAscii(char c) {
    if (c >= 'a' && c <= 'z') return static_cast<char>(c - 'a' + 'A');
    return c;
}

bool hasPrintableOnly(const char* s) {
    if (!s) return false;
    for (size_t i = 0; s[i] != '\0'; ++i) {
        const uint8_t ch = static_cast<uint8_t>(s[i]);
        if (ch < 0x20u || ch > 0x7Eu) return false;
    }
    return true;
}

bool isAllDigitsAndDots(const char* s) {
    for (size_t i = 0; s[i] != '\0'; ++i) {
        if (!((s[i] >= '0' && s[i] <= '9') || s[i] == '.')) return false;
    }
    return true;
}

bool isValidIpv4(const char* s) {
    if (!s || s[0] == '\0') return false;
    int octets = 0;
    size_t i = 0;
    while (s[i] != '\0') {
        if (octets >= 4) return false;
        if (s[i] < '0' || s[i] > '9') return false;
        int val = 0;
        int digits = 0;
        while (s[i] >= '0' && s[i] <= '9') {
            val = val * 10 + (s[i] - '0');
            ++digits;
            ++i;
            if (digits > 3 || val > 255) return false;
        }
        ++octets;
        if (s[i] == '.') {
            ++i;
            if (s[i] == '\0') return false;
        } else if (s[i] != '\0') {
            return false;
        }
    }
    return octets == 4;
}

}  // namespace

bool isValidSha256Hex(const char* hex) {
    if (!hex) return false;
    size_t len = 0;
    while (hex[len] != '\0') {
        if (!isHexChar(hex[len])) return false;
        ++len;
        if (len > kFingerprintHexLen) return false;
    }
    return len == kFingerprintHexLen;
}

void normalizeSha256Hex(const char* src, char outHex[kFingerprintHexLen + 1]) {
    if (!outHex) return;
    if (!isValidSha256Hex(src)) {
        outHex[0] = '\0';
        return;
    }
    for (size_t i = 0; i < kFingerprintHexLen; ++i) {
        outHex[i] = toLowerAscii(src[i]);
    }
    outHex[kFingerprintHexLen] = '\0';
}

void formatSha256Hex(const uint8_t digest[32], char outHex[kFingerprintHexLen + 1]) {
    static const char kHex[] = "0123456789abcdef";
    if (!outHex) return;
    if (!digest) {
        outHex[0] = '\0';
        return;
    }
    for (size_t i = 0; i < 32; ++i) {
        outHex[i * 2] = kHex[(digest[i] >> 4) & 0x0Fu];
        outHex[i * 2 + 1] = kHex[digest[i] & 0x0Fu];
    }
    outHex[kFingerprintHexLen] = '\0';
}

void formatFingerprintTwoLines(const char* hex64,
                               char* line1, size_t cap1,
                               char* line2, size_t cap2) {
    if (line1 && cap1 > 0) line1[0] = '\0';
    if (line2 && cap2 > 0) line2[0] = '\0';
    if (!isValidSha256Hex(hex64)) {
        copyBounded(line1, cap1, "<invalid fingerprint>");
        return;
    }

    auto buildHalf = [&](size_t startIdx, char* dst, size_t cap) {
        if (!dst || cap == 0) return;
        size_t pos = 0;
        for (size_t g = 0; g < 4; ++g) {
            if (g > 0 && pos + 1 < cap) {
                dst[pos++] = ':';
            }
            for (size_t j = 0; j < 8 && pos + 1 < cap; ++j) {
                dst[pos++] = toUpperAscii(hex64[startIdx + g * 8 + j]);
            }
        }
        dst[pos] = '\0';
    };

    buildHalf(0, line1, cap1);
    buildHalf(32, line2, cap2);
}

bool parsePortString(const char* text, uint16_t& outPort) {
    if (!text || text[0] == '\0') return false;
    uint32_t value = 0;
    size_t len = 0;
    for (size_t i = 0; text[i] != '\0'; ++i) {
        if (text[i] < '0' || text[i] > '9') return false;
        value = value * 10u + static_cast<uint32_t>(text[i] - '0');
        ++len;
        if (len > 5 || value > 65535u) return false;
    }
    if (value == 0u) return false;
    outPort = static_cast<uint16_t>(value);
    return true;
}

bool isValidHostString(const char* host) {
    if (!host) return false;
    const size_t len = std::strlen(host);
    if (len == 0 || len > kMaxHostLen) return false;

    if (isAllDigitsAndDots(host)) {
        return isValidIpv4(host);
    }

    if (host[0] == '.' || host[len - 1] == '.' || host[0] == '-' || host[len - 1] == '-') {
        return false;
    }

    size_t labelLen = 0;
    for (size_t i = 0; i < len; ++i) {
        const char c = host[i];
        if (c == '.') {
            if (labelLen == 0 || host[i - 1] == '-') return false;
            labelLen = 0;
            continue;
        }
        const bool alnum = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                           (c >= '0' && c <= '9');
        if (!alnum && c != '-') return false;
        if (c == '-' && labelLen == 0) return false;
        ++labelLen;
        if (labelLen > 63) return false;
    }
    return labelLen > 0;
}

bool isValidUsernameString(const char* username) {
    if (!username) return false;
    const size_t len = std::strlen(username);
    if (len == 0 || len > kMaxUserLen) return false;
    for (size_t i = 0; i < len; ++i) {
        const uint8_t ch = static_cast<uint8_t>(username[i]);
        if (ch <= 0x20u || ch > 0x7Eu) return false;  // No spaces or control chars
    }
    return true;
}

bool validateHostProfile(const HostProfile& profile, char* errorOut, size_t errorCap) {
    auto fail = [&](const char* msg) {
        if (errorOut && errorCap > 0) copyBounded(errorOut, errorCap, msg);
        return false;
    };

    const size_t nameLen = std::strlen(profile.name);
    if (nameLen == 0 || nameLen > kMaxNameLen || !hasPrintableOnly(profile.name)) {
        return fail("Name required (1-24 ASCII)");
    }
    bool allSpaces = true;
    for (size_t i = 0; i < nameLen; ++i) {
        if (profile.name[i] != ' ') {
            allSpaces = false;
            break;
        }
    }
    if (allSpaces) {
        return fail("Name cannot be blank");
    }

    if (!isValidHostString(profile.host)) {
        return fail("Invalid host or IPv4");
    }

    if (profile.port == 0) {
        return fail("Port must be 1-65535");
    }

    if (!isValidUsernameString(profile.username)) {
        return fail("Invalid username (1-32)");
    }

    if (profile.pinnedFingerprint[0] != '\0' && !isValidSha256Hex(profile.pinnedFingerprint)) {
        return fail("Invalid SHA-256 host key");
    }

    if (errorOut && errorCap > 0) errorOut[0] = '\0';
    return true;
}

HostKeyCheckResult evaluateHostKey(const char* storedHex, const char* receivedHex) {
    if (!isValidSha256Hex(receivedHex)) {
        return HostKeyCheckResult::Invalid;
    }
    if (!storedHex || storedHex[0] == '\0') {
        return HostKeyCheckResult::FirstUse;
    }
    if (!isValidSha256Hex(storedHex)) {
        return HostKeyCheckResult::Mismatch;
    }

    // Constant-time hex comparison (case-insensitive)
    uint8_t diff = 0;
    for (size_t i = 0; i < kFingerprintHexLen; ++i) {
        const uint8_t a = static_cast<uint8_t>(toLowerAscii(storedHex[i]));
        const uint8_t b = static_cast<uint8_t>(toLowerAscii(receivedHex[i]));
        diff |= static_cast<uint8_t>(a ^ b);
    }
    return diff == 0 ? HostKeyCheckResult::Match : HostKeyCheckResult::Mismatch;
}

void ProfileCatalog::clear() {
    for (size_t i = 0; i < kMaxProfiles; ++i) {
        profiles_[i] = HostProfile{};
    }
    count_ = 0;
}

const HostProfile* ProfileCatalog::at(size_t index) const {
    return index < count_ ? &profiles_[index] : nullptr;
}

HostProfile* ProfileCatalog::atMutable(size_t index) {
    return index < count_ ? &profiles_[index] : nullptr;
}

bool ProfileCatalog::add(const HostProfile& profile, char* errorOut, size_t errorCap) {
    if (count_ >= kMaxProfiles) {
        if (errorOut && errorCap > 0) copyBounded(errorOut, errorCap, "Profile list full (max 8)");
        return false;
    }
    HostProfile normalized = profile;
    if (normalized.pinnedFingerprint[0] != '\0') {
        normalizeSha256Hex(profile.pinnedFingerprint, normalized.pinnedFingerprint);
    }
    if (!validateHostProfile(normalized, errorOut, errorCap)) {
        return false;
    }
    profiles_[count_++] = normalized;
    return true;
}

bool ProfileCatalog::update(size_t index, const HostProfile& profile, char* errorOut, size_t errorCap) {
    if (index >= count_) {
        if (errorOut && errorCap > 0) copyBounded(errorOut, errorCap, "Profile index out of range");
        return false;
    }
    HostProfile normalized = profile;
    if (normalized.pinnedFingerprint[0] != '\0') {
        normalizeSha256Hex(profile.pinnedFingerprint, normalized.pinnedFingerprint);
    }
    if (!validateHostProfile(normalized, errorOut, errorCap)) {
        return false;
    }
    profiles_[index] = normalized;
    return true;
}

bool ProfileCatalog::remove(size_t index) {
    if (index >= count_) return false;
    for (size_t i = index; i + 1 < count_; ++i) {
        profiles_[i] = profiles_[i + 1];
    }
    --count_;
    profiles_[count_] = HostProfile{};
    return true;
}

bool ProfileCatalog::pinFingerprint(size_t index, const char* fingerprintHex, const char* keyType) {
    if (index >= count_ || !isValidSha256Hex(fingerprintHex)) return false;
    normalizeSha256Hex(fingerprintHex, profiles_[index].pinnedFingerprint);
    copyBounded(profiles_[index].keyType, sizeof(profiles_[index].keyType), keyType ? keyType : "");
    return true;
}

bool ProfileCatalog::clearFingerprint(size_t index) {
    if (index >= count_) return false;
    profiles_[index].pinnedFingerprint[0] = '\0';
    profiles_[index].keyType[0] = '\0';
    return true;
}

}  // namespace terminal_app
