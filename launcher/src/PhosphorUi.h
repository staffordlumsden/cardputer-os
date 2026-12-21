#pragma once

#include <M5GFX.h>
#include <cstddef>
#include <cstdint>

namespace adv_console_ui {

namespace colour {
constexpr uint16_t Peak = 0xFE6C;
constexpr uint16_t Main = 0xFD80;
constexpr uint16_t Mid = 0xC3C3;
constexpr uint16_t Dim = 0x7A21;
constexpr uint16_t Grid = 0x3900;
constexpr uint16_t Off = 0x0820;
constexpr uint16_t Black = 0x0000;
}  // namespace colour

enum class ConsoleIcon : uint8_t {
    Network = 0,
    Apps,
    Terminal,
    Editor,
    Bluetooth,
    Hardware,
    Usb,
    Battery,
    Radar,
    Clock,
    Display,
    Power,
};

constexpr size_t kConsoleIconCount = 12;

const char* iconLabel(ConsoleIcon icon);
void drawIcon(LovyanGFX& display, ConsoleIcon icon, int x, int y, uint16_t color);
void drawUsbGlyph(LovyanGFX& display,
                  int x,
                  int y,
                  int scale,
                  uint16_t color);
void drawBatteryMeter(LovyanGFX& display, int x, int y, int width, int height, int level);
void drawInternalHeader(LovyanGFX& display,
                        const char* timeText,
                        int batteryLevel,
                        bool wifiEnabled,
                        bool bluetoothEnabled);
void drawLauncherCarousel(LovyanGFX& display, int selectedIndex, bool internalFocused);
void drawInternalPowerDialog(LovyanGFX& display, bool yesSelected);

}  // namespace adv_console_ui
