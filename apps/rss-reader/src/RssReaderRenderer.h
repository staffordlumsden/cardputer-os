#pragma once

#include <M5GFX.h>

#include "RssReaderModel.h"

namespace cardputer_os {
namespace rss_reader {

struct RenderContext {
    const RssReaderModel* model = nullptr;
    bool externalReady = false;
    bool externalFocused = false;
    bool sdMounted = false;
    bool usbOwned = false;
    bool wifiConnected = false;
    bool refreshing = false;
};

// Independent 240x135 ST7789V2 layout. Caller owns startWrite/endWrite.
void renderInternal(LovyanGFX& display, const RenderContext& context);

// Redraw only the reader viewport and its changing status/position line.
// Caller owns startWrite/endWrite.
void renderInternalArticleViewport(LovyanGFX& display,
                                   const RenderContext& context);

// Callback for DisplayManager::renderExternal(), which holds the shared SPI
// mutex while this function draws the independent 320x240 ILI9341 layout.
void renderExternalCallback(LovyanGFX& display, void* rawContext);

// Callback for partial article scrolling/zoom redraws.
void renderExternalArticleViewportCallback(LovyanGFX& display, void* rawContext);

}  // namespace rss_reader
}  // namespace cardputer_os
