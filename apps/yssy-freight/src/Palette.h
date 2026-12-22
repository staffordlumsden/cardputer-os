#pragma once

#include <cstdint>

namespace yssy {

// RGB888 -> RGB565 constexpr helper (standard LovyanGFX format)
constexpr uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
    return static_cast<uint16_t>(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
}

// Blend two RGB565 colours (t: 0..255)
inline uint16_t blend565(uint16_t a, uint16_t b, uint8_t t) {
    const uint16_t ar = (a >> 11) & 0x1F;
    const uint16_t ag = (a >> 5) & 0x3F;
    const uint16_t ab = a & 0x1F;
    const uint16_t br = (b >> 11) & 0x1F;
    const uint16_t bg = (b >> 5) & 0x3F;
    const uint16_t bb = b & 0x1F;
    const uint16_t r = ar + (((int)br - (int)ar) * t >> 8);
    const uint16_t g = ag + (((int)bg - (int)ag) * t >> 8);
    const uint16_t bl = ab + (((int)bb - (int)ab) * t >> 8);
    return static_cast<uint16_t>((r << 11) | (g << 5) | bl);
}

// 4x4 Bayer ordered dithering threshold matrix (0..15)
constexpr uint8_t kBayer4x4[4][4] = {
    { 0,  8,  2, 10},
    {12,  4, 14,  6},
    { 3, 11,  1,  9},
    {15,  7, 13,  5}
};

struct TimeTheme {
    const char* name;
    const char* shortCode;
    uint16_t sky[5];       // top -> horizon
    uint16_t sunCore;
    uint16_t sunHalo;
    uint16_t sunOuter;
    uint16_t cloudLit;
    uint16_t cloudMid;
    uint16_t cloudShade;
    uint16_t skylineFar;
    uint16_t skylineNear;
    uint16_t windowLit;
    uint16_t waterDeep;
    uint16_t waterMid;
    uint16_t waterReflect;
    uint16_t waterSparkle;
    uint16_t seawall;
    uint8_t  starAlpha;    // 0..255 visibility
    bool     isNight;
};

// Four hand-crafted 16-bit atmospheric themes cycling every sector.
constexpr TimeTheme kThemes[4] = {
    // 0: GOLDEN HOUR over Botany Bay
    {
        "GOLDEN HOUR", "GOLD",
        {
            rgb565( 28,  72, 138), // deep cerulean zenith
            rgb565( 64, 122, 178), // sky blue
            rgb565(168, 152, 168), // soft lilac haze
            rgb565(245, 166, 108), // warm apricot
            rgb565(255, 214, 128), // golden horizon
        },
        rgb565(255, 250, 224),
        rgb565(255, 210, 110),
        rgb565(244, 142,  76),
        rgb565(255, 238, 200),
        rgb565(240, 186, 148),
        rgb565(138, 112, 138),
        rgb565( 88,  96, 128),
        rgb565( 50,  54,  82),
        rgb565(255, 224, 136),
        rgb565( 22,  66, 108),
        rgb565( 44, 104, 146),
        rgb565(248, 186, 104),
        rgb565(255, 246, 200),
        rgb565( 58,  52,  66),
        30,
        false
    },
    // 1: SYDNEY SUNSET (OutRun magenta-amber!)
    {
        "SYDNEY SUNSET", "DUSK",
        {
            rgb565( 34,  22,  74), // deep indigo zenith
            rgb565( 96,  38, 106), // plum
            rgb565(184,  58, 104), // magenta rose
            rgb565(238, 108,  72), // burnt coral
            rgb565(255, 188,  84), // amber glow
        },
        rgb565(255, 240, 184),
        rgb565(255, 136,  72),
        rgb565(212,  62,  96),
        rgb565(255, 198, 132),
        rgb565(214,  98, 112),
        rgb565( 98,  46,  92),
        rgb565( 66,  38,  78),
        rgb565( 34,  20,  52),
        rgb565(255, 196,  96),
        rgb565( 26,  24,  68),
        rgb565( 66,  38,  86),
        rgb565(246, 128,  78),
        rgb565(255, 224, 146),
        rgb565( 42,  26,  52),
        120,
        false
    },
    // 2: HARBOUR TWILIGHT (Deep blue hour + warm gold lights)
    {
        "TWILIGHT HOUR", "BLUE",
        {
            rgb565( 10,  18,  48), // midnight navy
            rgb565( 20,  38,  86), // deep cobalt
            rgb565( 42,  62, 122), // blue hour
            rgb565( 98,  76, 128), // violet mist
            rgb565(188, 118,  98), // last amber band
        },
        rgb565(240, 244, 255),
        rgb565(142, 178, 232),
        rgb565( 64,  92, 148),
        rgb565(148, 148, 186),
        rgb565( 82,  86, 132),
        rgb565( 38,  42,  76),
        rgb565( 28,  34,  62),
        rgb565( 16,  20,  40),
        rgb565(255, 206, 108),
        rgb565( 10,  22,  52),
        rgb565( 22,  46,  86),
        rgb565(156, 134, 146),
        rgb565(232, 238, 255),
        rgb565( 24,  28,  44),
        210,
        true
    },
    // 3: MIDNIGHT STORM (Dramatic slate + electric cyan flashes)
    {
        "NIGHT STORM", "STRM",
        {
            rgb565(  6,  10,  22), // obsidian
            rgb565( 14,  22,  42), // storm slate
            rgb565( 24,  38,  64), // rain cloud
            rgb565( 38,  58,  82), // brooding teal
            rgb565( 62,  88, 108), // distant city glow
        },
        rgb565(214, 234, 248),
        rgb565( 88, 146, 182),
        rgb565( 38,  68,  98),
        rgb565( 86, 114, 138),
        rgb565( 44,  64,  88),
        rgb565( 20,  28,  44),
        rgb565( 16,  24,  40),
        rgb565(  8,  12,  22),
        rgb565(255, 194,  92),
        rgb565(  6,  14,  28),
        rgb565( 16,  34,  56),
        rgb565( 72, 132, 162),
        rgb565(198, 238, 255),
        rgb565( 16,  20,  30),
        245,
        true
    }
};

// Shared sprite & UI colours (crisp, harmonious, never garish)
namespace col {
constexpr uint16_t Black        = rgb565(  0,   0,   0);
constexpr uint16_t White        = rgb565(255, 252, 245);
constexpr uint16_t Cream        = rgb565(248, 234, 200);
constexpr uint16_t Outline      = rgb565( 18,  14,  24);

// UPS 747-8F inspired espresso & burnished gold livery!
constexpr uint16_t HullDark     = rgb565( 54,  30,  20);
constexpr uint16_t HullMid      = rgb565( 98,  58,  34);
constexpr uint16_t HullLight    = rgb565(146,  92,  52);
constexpr uint16_t HullBelly    = rgb565(222, 212, 196);
constexpr uint16_t HullBellySh  = rgb565(168, 158, 148);
constexpr uint16_t GoldBright   = rgb565(255, 214,  82);
constexpr uint16_t GoldMid      = rgb565(224, 160,  36);
constexpr uint16_t GoldDark     = rgb565(142,  92,  20);
constexpr uint16_t CockpitGlass = rgb565(132, 224, 250);
constexpr uint16_t CockpitGlint = rgb565(240, 252, 255);

// Avionics & indicators
constexpr uint16_t NavRed       = rgb565(255,  62,  68);
constexpr uint16_t NavGreen     = rgb565( 64, 242, 136);
constexpr uint16_t FuelCyan     = rgb565( 56, 228, 216);
constexpr uint16_t FuelDark     = rgb565( 16, 118, 124);
constexpr uint16_t FlareOrange  = rgb565(255, 168,  48);
constexpr uint16_t FlareWhite   = rgb565(255, 248, 214);
constexpr uint16_t DangerRed    = rgb565(238,  48,  64);
constexpr uint16_t DangerDark   = rgb565(118,  20,  34);
constexpr uint16_t StormDark    = rgb565( 28,  30,  52);
constexpr uint16_t StormMid     = rgb565( 54,  62,  96);
constexpr uint16_t StormRim     = rgb565(118, 134, 176);
constexpr uint16_t Lightning    = rgb565(214, 244, 255);
constexpr uint16_t DroneMetal   = rgb565( 96, 106, 124);
constexpr uint16_t DroneDark    = rgb565( 42,  48,  62);

// Runway & PAPI
constexpr uint16_t Asphalt      = rgb565( 46,  48,  56);
constexpr uint16_t AsphaltLight = rgb565( 68,  72,  82);
constexpr uint16_t GrassEdge    = rgb565( 38,  84,  52);
constexpr uint16_t GrassDark    = rgb565( 24,  54,  36);

// Cockpit UI (internal 240x135 + external HUD badges)
constexpr uint16_t PanelBg      = rgb565( 12,  16,  28);
constexpr uint16_t PanelBezel   = rgb565( 36,  48,  72);
constexpr uint16_t PanelHi      = rgb565( 78, 104, 144);
constexpr uint16_t AmberHud     = rgb565(255, 178,  48);
constexpr uint16_t AmberDim     = rgb565(138,  86,  22);
constexpr uint16_t RadarBg      = rgb565(  6,  24,  24);
constexpr uint16_t RadarGrid    = rgb565( 18,  72,  66);
constexpr uint16_t RadarSweep   = rgb565( 64, 232, 184);
} // namespace col

// Sample the 5-stop sky gradient with 4x4 Bayer ordered dithering.
inline uint16_t sampleSkyDithered(const TimeTheme& theme, int x, int y, int maxH) {
    if (y < 0) y = 0;
    if (y >= maxH) y = maxH - 1;
    // Fixed-point position across 4 intervals (0 .. 4*256)
    const int pos = (y * 4 * 256) / maxH;
    int idx = pos >> 8;
    if (idx > 3) idx = 3;
    const int frac = pos & 0xFF; // 0..255
    // 16-level ordered dither for crisp 16-bit console sky bands
    const int ditherStep = (frac * 16) >> 8;
    const int sub = (frac * 16) & 0xFF;
    const int b = kBayer4x4[y & 3][x & 3] * 16;
    const uint8_t t = static_cast<uint8_t>((ditherStep + (sub > b ? 1 : 0)) * 16 > 255
                                               ? 255
                                               : (ditherStep + (sub > b ? 1 : 0)) * 16);
    return blend565(theme.sky[idx], theme.sky[idx + 1], t);
}

} // namespace yssy
