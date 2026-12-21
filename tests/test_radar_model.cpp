#include <cassert>
#include <cmath>
#include <cstring>

#include "RadarModel.h"

using namespace radar_app;

int main() {
    assert(clampRssi(-120) == -100);
    assert(clampRssi(-20) == -30);
    assert(signalPercent(-100) == 0);
    assert(signalPercent(-30) == 100);
    assert(estimateDistanceMetres(-59) > 0.9f);
    assert(estimateDistanceMetres(-59) < 1.1f);

    SignalTarget targets[3]{};
    targets[0].rssi = -82;
    targets[1].rssi = -41;
    targets[2].rssi = -64;
    std::strcpy(targets[0].name, "weak");
    std::strcpy(targets[1].name, "strong");
    std::strcpy(targets[2].name, "middle");
    sortStrongestFirst(targets, 3);
    assert(std::strcmp(targets[0].name, "strong") == 0);
    assert(std::strcmp(targets[1].name, "middle") == 0);
    assert(std::strcmp(targets[2].name, "weak") == 0);
    return 0;
}
