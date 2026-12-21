#include "AppManifest.h"

#include <cctype>
#include <cstdio>
#include <cstring>

namespace cardputer_os {

namespace {

void setErr(char* errOut, size_t errCap, const char* msg) {
    if (!errOut || errCap == 0) return;
    if (!msg) {
        errOut[0] = '\0';
        return;
    }
    std::strncpy(errOut, msg, errCap - 1);
    errOut[errCap - 1] = '\0';
}

int hexNibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

}  // namespace

bool isValidAppId(const char* id) {
    if (!id || id[0] == '\0') return false;
    const size_t len = std::strlen(id);
    if (len == 0 || len > 32) return false;
    const char first = id[0];
    if (!((first >= 'a' && first <= 'z') || (first >= '0' && first <= '9'))) {
        return false;
    }
    for (size_t i = 1; i < len; ++i) {
        const char ch = id[i];
        const bool ok = (ch >= 'a' && ch <= 'z') ||
                        (ch >= '0' && ch <= '9') ||
                        ch == '_' || ch == '-';
        if (!ok) return false;
    }
    return true;
}

bool isValidBinaryFilename(const char* filename) {
    if (!filename || filename[0] == '\0') return false;
    const size_t len = std::strlen(filename);
    if (len > 64) return false;
    if (std::strcmp(filename, ".") == 0 || std::strcmp(filename, "..") == 0) {
        return false;
    }
    if (std::strstr(filename, "..") != nullptr) return false;
    for (size_t i = 0; i < len; ++i) {
        const unsigned char uch = static_cast<unsigned char>(filename[i]);
        if (uch < 0x20 || uch == 0x7f || filename[i] == '/' || filename[i] == '\\') {
            return false;
        }
    }
    return true;
}

bool isValidSha256Hex(const char* hex) {
    if (!hex || std::strlen(hex) != 64) return false;
    for (size_t i = 0; i < 64; ++i) {
        if (hexNibble(hex[i]) < 0) return false;
    }
    return true;
}

bool validateManifestFields(const AppManifest& manifest, char* errOut, size_t errCap) {
    if (manifest.schemaVersion != 1) {
        setErr(errOut, errCap, "schema_version must be 1");
        return false;
    }
    if (!isValidAppId(manifest.id)) {
        setErr(errOut, errCap, "Invalid app id");
        return false;
    }
    if (std::strcmp(manifest.target, "cardputer-adv") != 0) {
        setErr(errOut, errCap, "Target must be cardputer-adv");
        return false;
    }
    if (!isValidBinaryFilename(manifest.binary)) {
        setErr(errOut, errCap, "Unsafe binary filename");
        return false;
    }
    if (manifest.sdkVersion < 1 || manifest.sdkVersion > kSupportedSdkVersion) {
        setErr(errOut, errCap, "Unsupported sdk_version");
        return false;
    }
    if (manifest.size == 0 || manifest.size > kOta0MaxBytes) {
        setErr(errOut, errCap, "Binary size out of range");
        return false;
    }
    if (!isValidSha256Hex(manifest.sha256)) {
        setErr(errOut, errCap, "Missing or invalid sha256");
        return false;
    }
    setErr(errOut, errCap, "OK");
    return true;
}

bool parseSha256Hex(const char* hex, uint8_t outBytes[32]) {
    if (!isValidSha256Hex(hex) || !outBytes) return false;
    for (size_t i = 0; i < 32; ++i) {
        const int hi = hexNibble(hex[i * 2]);
        const int lo = hexNibble(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) return false;
        outBytes[i] = static_cast<uint8_t>((hi << 4) | lo);
    }
    return true;
}

void formatSha256Hex(const uint8_t bytes[32], char outHex[65]) {
    static constexpr char kHex[] = "0123456789abcdef";
    if (!outHex) return;
    if (!bytes) {
        outHex[0] = '\0';
        return;
    }
    for (size_t i = 0; i < 32; ++i) {
        outHex[i * 2] = kHex[(bytes[i] >> 4) & 0x0F];
        outHex[i * 2 + 1] = kHex[bytes[i] & 0x0F];
    }
    outHex[64] = '\0';
}

bool digestsEqual(const uint8_t a[32], const uint8_t b[32]) {
    if (!a || !b) return false;
    uint8_t diff = 0;
    for (size_t i = 0; i < 32; ++i) {
        diff |= static_cast<uint8_t>(a[i] ^ b[i]);
    }
    return diff == 0;
}

}  // namespace cardputer_os
