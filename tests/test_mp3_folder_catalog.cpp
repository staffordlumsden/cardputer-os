#include "../apps/mp3-player/src/FolderCatalog.h"

#include <cassert>
#include <cstring>

int main() {
    const char* tracks[] = {
        "/Alpha/one.mp3",
        "/Alpha/Nested/two.mp3",
        "/Beta/three.mp3",
        "/loose.mp3",
    };
    mp3_player::FolderCatalog catalog;
    mp3_player::buildFolderCatalog(catalog, tracks, sizeof(tracks) / sizeof(tracks[0]));

    assert(catalog.count == 4);
    assert(std::strcmp(catalog.entries[0].path, "/") == 0);
    assert(catalog.entries[0].trackCount == 4);
    assert(std::strcmp(catalog.entries[1].path, "/Alpha") == 0);
    assert(catalog.entries[1].trackCount == 2);
    assert(std::strcmp(catalog.entries[2].path, "/Alpha/Nested") == 0);
    assert(catalog.entries[2].trackCount == 1);
    assert(std::strcmp(catalog.entries[3].path, "/Beta") == 0);
    assert(catalog.entries[3].trackCount == 1);

    assert(mp3_player::trackBelongsToFolder("/Alpha/one.mp3", "/Alpha"));
    assert(mp3_player::trackBelongsToFolder("/Alpha/Nested/two.mp3", "/Alpha"));
    assert(!mp3_player::trackBelongsToFolder("/Alphabet/three.mp3", "/Alpha"));
    assert(!mp3_player::trackBelongsToFolder("/Alpha", "/Alpha"));
    assert(mp3_player::trackBelongsToFolder("/loose.mp3", "/"));
}
