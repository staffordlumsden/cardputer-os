#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>

#include "AppManifest.h"

using namespace cardputer_os;

namespace {

AppManifest makeValidManifest() {
    AppManifest m{};
    m.schemaVersion = 1;
    std::strcpy(m.id, "display-test");
    std::strcpy(m.name, "Display Test");
    std::strcpy(m.version, "0.2.0");
    std::strcpy(m.target, "cardputer-adv");
    std::strcpy(m.binary, "app.bin");
    m.sdkVersion = 1;
    m.size = 65536;
    std::strcpy(m.sha256, "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef");
    return m;
}

}  // namespace

int main() {
    // 1. App ID rules
    assert(isValidAppId("display-test"));
    assert(isValidAppId("a"));
    assert(isValidAppId("app_123"));
    assert(!isValidAppId(""));
    assert(!isValidAppId("-bad"));
    assert(!isValidAppId("Upper"));
    assert(!isValidAppId("../evil"));
    assert(!isValidAppId("abcdefghijklmnopqrstuvwxyz0123456"));  // 33 chars

    // 2. Binary filename rules
    assert(isValidBinaryFilename("app.bin"));
    assert(!isValidBinaryFilename(""));
    assert(!isValidBinaryFilename("."));
    assert(!isValidBinaryFilename(".."));
    assert(!isValidBinaryFilename("../app.bin"));
    assert(!isValidBinaryFilename("sub/app.bin"));
    assert(!isValidBinaryFilename("sub\\app.bin"));

    // 3. SHA-256 hex & digest round-trip
    const char* hex = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
    assert(isValidSha256Hex(hex));
    assert(!isValidSha256Hex("0123"));
    assert(!isValidSha256Hex("zzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzz"));

    uint8_t rawA[32] = {0};
    uint8_t rawB[32] = {0};
    assert(parseSha256Hex(hex, rawA));
    assert(parseSha256Hex(hex, rawB));
    assert(digestsEqual(rawA, rawB));
    rawB[31] ^= 0x01;
    assert(!digestsEqual(rawA, rawB));

    char roundTrip[65] = {0};
    formatSha256Hex(rawA, roundTrip);
    assert(std::string(roundTrip) == hex);

    // 4. Full manifest validation
    char err[64] = {0};
    AppManifest m = makeValidManifest();
    assert(validateManifestFields(m, err, sizeof(err)));

    AppManifest badSchema = m;
    badSchema.schemaVersion = 2;
    assert(!validateManifestFields(badSchema, err, sizeof(err)));

    AppManifest badTarget = m;
    std::strcpy(badTarget.target, "esp32-cyd");
    assert(!validateManifestFields(badTarget, err, sizeof(err)));

    AppManifest badSize = m;
    badSize.size = kOta0MaxBytes + 1;
    assert(!validateManifestFields(badSize, err, sizeof(err)));

    AppManifest zeroSize = m;
    zeroSize.size = 0;
    assert(!validateManifestFields(zeroSize, err, sizeof(err)));

    AppManifest missingSha = m;
    missingSha.sha256[0] = '\0';
    assert(!validateManifestFields(missingSha, err, sizeof(err)));

    std::printf("AppManifest tests passed!\n");
    return 0;
}
