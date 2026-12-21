#include "FolderCatalog.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

using namespace mp3_player;

namespace {

int gFailures = 0;

void expect(bool cond, const char* msg, int line) {
    if (!cond) {
        std::fprintf(stderr, "FAIL line %d: %s\n", line, msg);
        ++gFailures;
    }
}

#define CHECK(cond) expect((cond), #cond, __LINE__)

void testCaseInsensitiveSortAndReversePlayback() {
    const char* paths[4] = {
        "/pod/03_gamma.mp3",
        "/pod/01_Alpha.mp3",
        "/music/track_b.mp3",
        "/pod/02_beta.mp3",
    };

    std::sort(paths, paths + 4, [](const char* a, const char* b) {
        return comparePathCaseInsensitive(a, b) < 0;
    });

    CHECK(std::strcmp(paths[0], "/music/track_b.mp3") == 0);
    CHECK(std::strcmp(paths[1], "/pod/01_Alpha.mp3") == 0);
    CHECK(std::strcmp(paths[2], "/pod/02_beta.mp3") == 0);
    CHECK(std::strcmp(paths[3], "/pod/03_gamma.mp3") == 0);

    // Forward order in /pod: 01 -> 02 -> 03 -> wraps to 01.
    size_t idx = 0;
    CHECK(visibleTrackAtOrder(paths, 4, "/pod", false, 0, idx) && idx == 1);
    CHECK(visibleTrackAtOrder(paths, 4, "/pod", false, 2, idx) && idx == 3);

    size_t next = 0;
    CHECK(stepVisibleTrackOrder(paths, 4, "/pod", false, 1, 1, 1, next) && next == 2);
    CHECK(stepVisibleTrackOrder(paths, 4, "/pod", false, 3, 3, 1, next) && next == 1);

    // Reverse order (Z-A) in /pod: 03 -> 02 -> 01 -> wraps to 03.
    CHECK(visibleTrackAtOrder(paths, 4, "/pod", true, 0, idx) && idx == 3);
    CHECK(visibleTrackAtOrder(paths, 4, "/pod", true, 1, idx) && idx == 2);
    CHECK(visibleTrackAtOrder(paths, 4, "/pod", true, 2, idx) && idx == 1);

    CHECK(visibleOrdinalForOrder(paths, 4, "/pod", true, 3) == 0);
    CHECK(visibleOrdinalForOrder(paths, 4, "/pod", true, 1) == 2);

    // Stepping Next (+1) in reverse order moves from 03 (idx 3) -> 02 (idx 2) -> 01 (idx 1) -> 03 (idx 3).
    CHECK(stepVisibleTrackOrder(paths, 4, "/pod", true, 3, 3, 1, next) && next == 2);
    CHECK(stepVisibleTrackOrder(paths, 4, "/pod", true, 2, 2, 1, next) && next == 1);
    CHECK(stepVisibleTrackOrder(paths, 4, "/pod", true, 1, 1, 1, next) && next == 3);

    // Stepping Back (-1) in reverse order moves from 02 (idx 2) -> 03 (idx 3).
    CHECK(stepVisibleTrackOrder(paths, 4, "/pod", true, 2, 2, -1, next) && next == 3);
}

}  // namespace

int main() {
    testCaseInsensitiveSortAndReversePlayback();
    if (gFailures != 0) {
        std::fprintf(stderr, "MP3 Player order C++ tests FAILED (%d failures)\n", gFailures);
        return 1;
    }
    std::printf("MP3 Player order C++ tests passed!\n");
    return 0;
}
