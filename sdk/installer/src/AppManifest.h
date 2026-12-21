#pragma once

#include <cstddef>
#include <cstdint>

namespace cardputer_os {

constexpr uint32_t kOta0MaxBytes = 0x500000;  // 5 MiB (matches partitions.csv & package_app.py)
constexpr uint8_t kEspImageMagic = 0xE9;
constexpr uint16_t kSupportedSdkVersion = 1;

struct AppManifest {
    int schemaVersion = 0;
    char id[33] = {0};
    char name[49] = {0};
    char version[25] = {0};
    char target[25] = {0};
    char binary[65] = {0};
    int sdkVersion = 0;
    uint32_t size = 0;
    char sha256[65] = {0};
    char category[25] = {0};
    bool externalDisplay = true;
    bool internalDisplay = true;
};

// Matches ^[a-z0-9][a-z0-9_-]{0,31}$ from tools/package_app.py.
bool isValidAppId(const char* id);

// Validates a safe relative binary filename (no '/', '\\', '..').
bool isValidBinaryFilename(const char* filename);

// Validates a 64-character hex SHA-256 string.
bool isValidSha256Hex(const char* hex);

// Validates all required manifest fields, target, sdk_version, size, and sha256.
bool validateManifestFields(const AppManifest& manifest, char* errOut, size_t errCap);

// Parses a 64-character hex string into 32 raw bytes.
bool parseSha256Hex(const char* hex, uint8_t outBytes[32]);

// Formats 32 raw bytes into a lowercase 64-character hex string + NUL.
void formatSha256Hex(const uint8_t bytes[32], char outHex[65]);

// Constant-time 32-byte digest comparison.
bool digestsEqual(const uint8_t a[32], const uint8_t b[32]);

}  // namespace cardputer_os
