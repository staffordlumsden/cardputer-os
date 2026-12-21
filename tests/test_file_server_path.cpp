#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>

#include "FileServerPath.h"

using namespace cardputer_os;

int main() {
    char buf[kFileServerMaxPath + 16];

    // 1. urlDecodeSafe
    assert(urlDecodeSafe("%2Fapps%2Fdisplay-test", buf, sizeof(buf)));
    assert(std::string(buf) == "/apps/display-test");
    assert(urlDecodeSafe("my+folder%201", buf, sizeof(buf)));
    assert(std::string(buf) == "my folder 1");
    assert(!urlDecodeSafe("%00evil", buf, sizeof(buf)));
    assert(!urlDecodeSafe("%5Cetc%5Cpasswd", buf, sizeof(buf)));
    assert(!urlDecodeSafe("%ZZ", buf, sizeof(buf)));
    assert(!urlDecodeSafe("a%2", buf, sizeof(buf)));

    // 2. normalizeSdPath
    assert(normalizeSdPath(nullptr, buf, sizeof(buf)));
    assert(std::string(buf) == "/");
    assert(normalizeSdPath("", buf, sizeof(buf)));
    assert(std::string(buf) == "/");
    assert(normalizeSdPath("///apps//display-test/", buf, sizeof(buf)));
    assert(std::string(buf) == "/apps/display-test");

    // Traversal and unsafe segments must fail
    assert(!normalizeSdPath("/..", buf, sizeof(buf)));
    assert(!normalizeSdPath("/apps/../secret", buf, sizeof(buf)));
    assert(!normalizeSdPath("/apps/./file", buf, sizeof(buf)));
    assert(!normalizeSdPath("/apps\\evil", buf, sizeof(buf)));
    assert(!normalizeSdPath("/bad\nname", buf, sizeof(buf)));

    std::string tooLong(kFileServerMaxPath + 10, 'a');
    tooLong = "/" + tooLong;
    assert(!normalizeSdPath(tooLong.c_str(), buf, sizeof(buf)));

    // 3. isValidEntryName
    assert(isValidEntryName("notes.txt"));
    assert(isValidEntryName("folder 1"));
    assert(!isValidEntryName(""));
    assert(!isValidEntryName("."));
    assert(!isValidEntryName(".."));
    assert(!isValidEntryName("a/b"));
    assert(!isValidEntryName("a\\b"));
    assert(!isValidEntryName("bad:name"));
    assert(!isValidEntryName("bad*name"));

    // 4. joinSdPath & parentSdPath
    assert(joinSdPath("/", "apps", buf, sizeof(buf)));
    assert(std::string(buf) == "/apps");
    assert(joinSdPath("/apps/", "demo.bin", buf, sizeof(buf)));
    assert(std::string(buf) == "/apps/demo.bin");
    assert(!joinSdPath("/apps", "../evil", buf, sizeof(buf)));

    assert(parentSdPath("/apps/demo.bin", buf, sizeof(buf)));
    assert(std::string(buf) == "/apps");
    assert(parentSdPath("/apps", buf, sizeof(buf)));
    assert(std::string(buf) == "/");
    assert(parentSdPath("/", buf, sizeof(buf)));
    assert(std::string(buf) == "/");

    // 5. formatByteSize
    formatByteSize(512, buf, sizeof(buf));
    assert(std::string(buf) == "512 B");
    formatByteSize(1536, buf, sizeof(buf));
    assert(std::string(buf) == "1.5 KB");
    formatByteSize(2ULL * 1024ULL * 1024ULL, buf, sizeof(buf));
    assert(std::string(buf) == "2.0 MB");

    // 6. guessMimeType
    assert(std::string(guessMimeType("index.HTML")) == "text/html; charset=utf-8");
    assert(std::string(guessMimeType("manifest.json")) == "application/json; charset=utf-8");
    assert(std::string(guessMimeType("firmware.bin")) == "application/octet-stream");

    // 7. jsonEscape
    jsonEscape("a\"b\\c\nd", buf, sizeof(buf));
    assert(std::string(buf) == "a\\\"b\\\\c\\nd");

    // 8. constantTimeEquals
    assert(constantTimeEquals("12345678", "12345678"));
    assert(!constantTimeEquals("12345678", "12345679"));
    assert(!constantTimeEquals("12345678", "1234567"));

    std::printf("FileServerPath tests passed!\n");
    return 0;
}
