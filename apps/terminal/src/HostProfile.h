#pragma once

#include <cstddef>
#include <cstdint>
#include "TerminalTypes.h"

namespace terminal_app {

enum class AuthMode : uint8_t {
    Password = 0,
};

struct HostProfile {
    char name[kMaxNameLen + 1] = {};
    char host[kMaxHostLen + 1] = {};
    uint16_t port = 22;
    char username[kMaxUserLen + 1] = {};
    AuthMode authMode = AuthMode::Password;
    char pinnedFingerprint[kFingerprintHexLen + 1] = {};
    char keyType[kKeyTypeLen + 1] = {};
};

enum class HostKeyCheckResult : uint8_t {
    Invalid = 0,
    FirstUse,
    Match,
    Mismatch,
};

bool isValidSha256Hex(const char* hex);
void normalizeSha256Hex(const char* src, char outHex[kFingerprintHexLen + 1]);
void formatSha256Hex(const uint8_t digest[32], char outHex[kFingerprintHexLen + 1]);

// Formats 64-char SHA-256 hex into two 35-char grouped lines (AABBCCDD:EEFF0011:...)
// so both stored and received fingerprints fit cleanly on 240x135 and 320x240 displays.
void formatFingerprintTwoLines(const char* hex64,
                               char* line1, size_t cap1,
                               char* line2, size_t cap2);

bool parsePortString(const char* text, uint16_t& outPort);
bool isValidHostString(const char* host);
bool isValidUsernameString(const char* username);
bool validateHostProfile(const HostProfile& profile, char* errorOut, size_t errorCap);

HostKeyCheckResult evaluateHostKey(const char* storedHex, const char* receivedHex);

class ProfileCatalog {
public:
    void clear();
    size_t count() const { return count_; }
    size_t capacity() const { return kMaxProfiles; }
    bool empty() const { return count_ == 0; }
    bool full() const { return count_ >= kMaxProfiles; }

    const HostProfile* at(size_t index) const;
    HostProfile* atMutable(size_t index);

    bool add(const HostProfile& profile, char* errorOut = nullptr, size_t errorCap = 0);
    bool update(size_t index, const HostProfile& profile, char* errorOut = nullptr, size_t errorCap = 0);
    bool remove(size_t index);

    bool pinFingerprint(size_t index, const char* fingerprintHex, const char* keyType);
    bool clearFingerprint(size_t index);

private:
    HostProfile profiles_[kMaxProfiles]{};
    size_t count_ = 0;
};

}  // namespace terminal_app
