#pragma once

#include "EditorSession.h"
#include <M5GFX.h>

namespace cardputer_os {
namespace markdown_editor {

struct RenderContext {
    const EditorSession* session = nullptr;
    bool sdMounted = false;
    const char* timeText = "--:--";
};

// Renders the internal 240x135 ST7789V2 surface directly (caller wraps in startWrite/endWrite).
void renderInternalScreen(LovyanGFX& d, const RenderContext& ctx);

// Callback compatible with DisplayManager::renderExternal(ExternalRenderCallback, void*).
// Renders the external 320x240 ILI9341 surface while SpiBusLock is held.
void renderExternalScreenCallback(LovyanGFX& d, void* rawCtx);

}  // namespace markdown_editor
}  // namespace cardputer_os
