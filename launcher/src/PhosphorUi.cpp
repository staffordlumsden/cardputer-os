#include "PhosphorUi.h"

#include <algorithm>
#include <cstring>

namespace adv_console_ui {

namespace {

void line(LovyanGFX& d, int x1, int y1, int x2, int y2, uint16_t c) {
    d.drawLine(x1, y1, x2, y2, c);
}

void drawNetwork(LovyanGFX& d, int x, int y, uint16_t c) {
    d.drawRect(x + 10, y + 1, 8, 8, c);
    line(d, x + 14, y + 9, x + 14, y + 15, c);
    line(d, x + 4, y + 15, x + 24, y + 15, c);
    line(d, x + 4, y + 15, x + 4, y + 20, c);
    line(d, x + 24, y + 15, x + 24, y + 20, c);
    d.drawRect(x, y + 20, 8, 8, c);
    d.drawRect(x + 20, y + 20, 8, 8, c);
}

void drawApps(LovyanGFX& d, int x, int y, uint16_t c) {
    d.drawRect(x + 2, y + 2, 10, 10, c);
    d.drawRect(x + 16, y + 2, 10, 10, c);
    d.fillRect(x + 19, y + 5, 4, 4, c);
    d.drawRect(x + 2, y + 16, 10, 10, c);
    d.drawRect(x + 16, y + 16, 10, 10, c);
}

void drawTerminal(LovyanGFX& d, int x, int y, uint16_t c) {
    d.drawRect(x + 2, y + 4, 24, 19, c);
    line(d, x + 6, y + 9, x + 11, y + 13, c);
    line(d, x + 11, y + 13, x + 6, y + 17, c);
    line(d, x + 14, y + 17, x + 21, y + 17, c);
    line(d, x + 11, y + 23, x + 11, y + 28, c);
    line(d, x + 7, y + 28, x + 21, y + 28, c);
}

void drawEditor(LovyanGFX& d, int x, int y, uint16_t c) {
    line(d, x + 4, y, x + 19, y, c);
    line(d, x + 19, y, x + 25, y + 6, c);
    line(d, x + 25, y + 6, x + 25, y + 28, c);
    line(d, x + 25, y + 28, x + 4, y + 28, c);
    line(d, x + 4, y + 28, x + 4, y, c);
    line(d, x + 19, y, x + 19, y + 6, c);
    line(d, x + 19, y + 6, x + 25, y + 6, c);
    line(d, x + 8, y + 11, x + 21, y + 11, c);
    line(d, x + 8, y + 16, x + 21, y + 16, c);
    line(d, x + 8, y + 21, x + 17, y + 21, c);
}

void drawBluetooth(LovyanGFX& d, int x, int y, uint16_t c) {
    // Classic Nordic Bluetooth rune in the PHOSPHOR/83 single-pixel line language.
    line(d, x + 14, y + 1, x + 14, y + 27, c);
    line(d, x + 14, y + 1, x + 22, y + 8, c);
    line(d, x + 22, y + 8, x + 6, y + 20, c);
    line(d, x + 14, y + 27, x + 22, y + 20, c);
    line(d, x + 22, y + 20, x + 6, y + 8, c);
}

void drawSystem(LovyanGFX& d, int x, int y, uint16_t c) {
    d.drawRect(x + 5, y + 5, 18, 18, c);
    for (int i = 8; i <= 20; i += 6) {
        line(d, x + i, y, x + i, y + 5, c);
        line(d, x + i, y + 23, x + i, y + 28, c);
        line(d, x, y + i, x + 5, y + i, c);
        line(d, x + 23, y + i, x + 28, y + i, c);
    }
    line(d, x + 14, y + 11, x + 14, y + 19, c);
    d.fillRect(x + 13, y + 8, 2, 2, c);
}

void drawBattery(LovyanGFX& d, int x, int y, uint16_t c) {
    d.drawRect(x + 1, y + 7, 24, 15, c);
    d.drawRect(x + 25, y + 11, 3, 7, c);
    d.fillRect(x + 4, y + 10, 15, 9, c);
}

void drawRadar(LovyanGFX& d, int x, int y, uint16_t c) {
    d.drawCircle(x + 14, y + 14, 13, c);
    d.drawCircle(x + 14, y + 14, 8, c);
    d.drawCircle(x + 14, y + 14, 3, c);
    line(d, x + 14, y + 14, x + 24, y + 5, c);
    line(d, x + 1, y + 14, x + 27, y + 14, c);
    line(d, x + 14, y + 1, x + 14, y + 27, c);
    d.fillRect(x + 21, y + 7, 3, 3, c);
}

void drawClock(LovyanGFX& d, int x, int y, uint16_t c) {
    const int points[][2] = {{7,1},{21,1},{27,7},{27,21},{21,27},{7,27},{1,21},{1,7}};
    for (int i = 0; i < 8; ++i) {
        const int j = (i + 1) % 8;
        line(d, x + points[i][0], y + points[i][1], x + points[j][0], y + points[j][1], c);
    }
    line(d, x + 14, y + 6, x + 14, y + 14, c);
    line(d, x + 14, y + 14, x + 22, y + 14, c);
}

void drawDisplay(LovyanGFX& d, int x, int y, uint16_t c) {
    d.drawRect(x, y + 3, 28, 21, c);
    d.drawRect(x + 3, y + 6, 22, 15, c);
    line(d, x + 10, y + 24, x + 10, y + 28, c);
    line(d, x + 18, y + 24, x + 18, y + 28, c);
    line(d, x + 7, y + 28, x + 21, y + 28, c);
}

void drawPower(LovyanGFX& d, int x, int y, uint16_t c) {
    line(d, x + 10, y + 4, x + 6, y + 4, c);
    line(d, x + 6, y + 4, x + 1, y + 9, c);
    line(d, x + 1, y + 9, x + 1, y + 21, c);
    line(d, x + 1, y + 21, x + 7, y + 27, c);
    line(d, x + 7, y + 27, x + 21, y + 27, c);
    line(d, x + 21, y + 27, x + 27, y + 21, c);
    line(d, x + 27, y + 21, x + 27, y + 9, c);
    line(d, x + 27, y + 9, x + 22, y + 4, c);
    line(d, x + 22, y + 4, x + 18, y + 4, c);
    line(d, x + 14, y, x + 14, y + 15, c);
}

}  // namespace

const char* iconLabel(ConsoleIcon icon) {
    switch (icon) {
        case ConsoleIcon::Network: return "NETWORK";
        case ConsoleIcon::Apps: return "APPS";
        case ConsoleIcon::Terminal: return "TERMINAL";
        case ConsoleIcon::Editor: return "EDITOR";
        case ConsoleIcon::Bluetooth: return "BLUETOOTH";
        case ConsoleIcon::Hardware: return "HARDWARE";
        case ConsoleIcon::Usb: return "USB";
        case ConsoleIcon::Battery: return "BATTERY";
        case ConsoleIcon::Radar: return "RADAR";
        case ConsoleIcon::Clock: return "CLOCK";
        case ConsoleIcon::Display: return "DISPLAY";
        case ConsoleIcon::Power: return "POWER";
        default: return "--";
    }
}

void drawIcon(LovyanGFX& d, ConsoleIcon icon, int x, int y, uint16_t c) {
    switch (icon) {
        case ConsoleIcon::Network: drawNetwork(d, x, y, c); break;
        case ConsoleIcon::Apps: drawApps(d, x, y, c); break;
        case ConsoleIcon::Terminal: drawTerminal(d, x, y, c); break;
        case ConsoleIcon::Editor: drawEditor(d, x, y, c); break;
        case ConsoleIcon::Bluetooth: drawBluetooth(d, x, y, c); break;
        case ConsoleIcon::Hardware: drawSystem(d, x, y, c); break;
        case ConsoleIcon::Usb: drawUsbGlyph(d, x, y, 1, c); break;
        case ConsoleIcon::Battery: drawBattery(d, x, y, c); break;
        case ConsoleIcon::Radar: drawRadar(d, x, y, c); break;
        case ConsoleIcon::Clock: drawClock(d, x, y, c); break;
        case ConsoleIcon::Display: drawDisplay(d, x, y, c); break;
        case ConsoleIcon::Power: drawPower(d, x, y, c); break;
    }
}

void drawUsbGlyph(LovyanGFX& d, int x, int y, int scale, uint16_t c) {
    const int s = std::max(1, scale);
    auto sx = [x, s](int value) { return x + value * s; };
    auto sy = [y, s](int value) { return y + value * s; };

    // Classic USB trident, reduced to the PHOSPHOR/83 one-pixel line language.
    line(d, sx(14), sy(25), sx(14), sy(4), c);
    line(d, sx(14), sy(4), sx(10), sy(8), c);
    line(d, sx(14), sy(4), sx(18), sy(8), c);
    line(d, sx(14), sy(17), sx(6), sy(10), c);
    line(d, sx(6), sy(10), sx(3), sy(10), c);
    line(d, sx(14), sy(13), sx(22), sy(7), c);
    d.drawCircle(sx(14), sy(26), 2 * s, c);
    d.drawCircle(sx(3), sy(10), 2 * s, c);
    d.drawRect(sx(22), sy(5), 4 * s, 4 * s, c);
}

void drawBatteryMeter(LovyanGFX& d, int x, int y, int width, int height, int level) {
    d.drawRect(x, y, width, height, colour::Main);
    const int segments = 10;
    const int gap = 2;
    const int innerWidth = width - 4;
    const int segmentWidth = (innerWidth - (segments - 1) * gap) / segments;
    const int filled = level < 0 ? 0 : std::min(segments, (level + 9) / 10);
    for (int i = 0; i < segments; ++i) {
        const int sx = x + 2 + i * (segmentWidth + gap);
        d.fillRect(sx, y + 2, segmentWidth, height - 4,
                   i < filled ? colour::Main : colour::Grid);
    }
}

void drawInternalHeader(LovyanGFX& d,
                        const char* timeText,
                        int batteryLevel,
                        bool wifiEnabled,
                        bool bluetoothEnabled) {
    constexpr int kHeaderHeight = 49;
    d.fillRect(0, 0, d.width(), kHeaderHeight, colour::Off);
    d.setTextSize(2);
    d.setTextColor(colour::Main, colour::Off);
    drawBatteryMeter(d, 4, 4, 96, 13, batteryLevel);
    d.setCursor(108, 3);
    if (batteryLevel < 0) d.print("--%");
    else d.printf("%d%%", std::min(100, std::max(0, batteryLevel)));
    d.setCursor(d.width() - 60, 3);
    d.print(timeText ? timeText : "--:--");
    d.setCursor(4, 28);
    d.printf("[%c] WIFI [%c] BT", wifiEnabled ? 'X' : ' ', bluetoothEnabled ? 'X' : ' ');
    d.drawFastHLine(0, kHeaderHeight - 1, d.width(), colour::Mid);
}

void drawLauncherCarousel(LovyanGFX& d, int selectedIndex, bool internalFocused) {
    constexpr int kBodyTop = 49;
    constexpr int kIconX = 106;
    constexpr int kIconY = 57;
    const ConsoleIcon icon = static_cast<ConsoleIcon>(selectedIndex);
    const uint16_t focusColour = internalFocused ? colour::Peak : colour::Dim;

    d.fillRect(0, kBodyTop, d.width(), d.height() - kBodyTop, colour::Off);
    d.drawRect(98, 52, 44, 39, focusColour);
    drawIcon(d, icon, kIconX, kIconY, colour::Main);

    // Navigation hints are graphics, leaving the only body text as the icon title.
    line(d, 18, 70, 25, 63, focusColour);
    line(d, 18, 70, 25, 77, focusColour);
    line(d, 222, 70, 215, 63, focusColour);
    line(d, 222, 70, 215, 77, focusColour);

    constexpr float kLabelScale = 2.5f;
    const char* label = iconLabel(icon);
    const int textWidth = static_cast<int>(
        std::strlen(label) * 6.0f * kLabelScale);
    d.setTextSize(kLabelScale);
    d.setTextColor(colour::Main, colour::Off);
    d.setCursor((d.width() - textWidth) / 2, 103);
    d.print(label);
}

void drawInternalPowerDialog(LovyanGFX& d, bool yesSelected) {
    constexpr int kBodyTop = 49;
    d.fillRect(0, kBodyTop, d.width(), d.height() - kBodyTop, colour::Off);
    d.drawRect(6, 54, 228, 75, colour::Peak);

    constexpr const char* kPrompt = "Shut down Cardputer ADV?";
    const int promptWidth = static_cast<int>(std::strlen(kPrompt)) * 6;
    d.setTextSize(1);
    d.setTextColor(colour::Peak, colour::Off);
    d.setCursor((d.width() - promptWidth) / 2, 66);
    d.print(kPrompt);

    auto drawButton = [&d](int x, int y, int w, int h, const char* label, bool focused) {
        const uint16_t fill = focused ? colour::Main : colour::Off;
        const uint16_t border = focused ? colour::Peak : colour::Mid;
        const uint16_t fg = focused ? colour::Black : colour::Main;
        d.fillRect(x, y, w, h, fill);
        d.drawRect(x, y, w, h, border);
        const int labelWidth = static_cast<int>(std::strlen(label)) * 12;
        d.setTextSize(2);
        d.setTextColor(fg, fill);
        d.setCursor(x + (w - labelWidth) / 2, y + (h - 14) / 2);
        d.print(label);
    };

    drawButton(34, 88, 76, 26, "[Yes]", yesSelected);
    drawButton(130, 88, 76, 26, "[No]", !yesSelected);
}

}  // namespace adv_console_ui
