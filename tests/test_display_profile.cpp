#include "DisplayProfile.h"
#include <cassert>
#include <cstring>
using namespace cardputer_os;
int main() {
    auto p = defaultDisplayProfile();
    assert(validateDisplayProfile(p).ok);
    assert(p.external.pins.miso == -1); // write-only test avoids shared SD MISO
    p.external.enabled = true;
    p.mode = DisplayMode::Independent;
    assert(validateDisplayProfile(p).ok);
    assert(p.external.rotation == 1);
    p.external.rotation = 8;
    assert(!validateDisplayProfile(p).ok);
    p.external.rotation = 1;
    p.external.pins.dc = 40;
    assert(!validateDisplayProfile(p).ok);
    p.external.pins.dc = 15;
    p.external.pins.rst = 13;
    assert(validateDisplayProfile(p).ok);
    p.external.pins.sck = 4;
    assert(!validateDisplayProfile(p).ok);
    p.external.pins.sck = 40;
    p.external.pins.dc = 6;
    p.external.pins.rst = 3;
    p.external.pins.cs = 13;
    assert(!validateDisplayProfile(p).ok);
    p.external.pins.cs = 5;
    p.mode = DisplayMode::Mirror;
    assert(!validateDisplayProfile(p).ok);
    p.mode = DisplayMode::Independent;
    std::strcpy(p.external.controller, "ILI9488");
    assert(!validateDisplayProfile(p).ok);
}
