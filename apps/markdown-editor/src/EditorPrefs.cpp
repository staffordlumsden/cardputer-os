#include "EditorPrefs.h"

#include <Preferences.h>

namespace cardputer_os {
namespace markdown_editor {

namespace {
constexpr const char* kPrefsNamespace = "adv_mdedit";
}  // namespace

void loadEditorPrefs(EditorPrefs& outPrefs) {
    outPrefs = EditorPrefs{};
    Preferences prefs;
    if (!prefs.begin(kPrefsNamespace, true)) {
        return;
    }
    const uint8_t scaleVal = prefs.getUChar("font_scale",
                                            static_cast<uint8_t>(FontScale::Standard25x));
    if (scaleVal <= static_cast<uint8_t>(FontScale::Large3x)) {
        outPrefs.fontScale = static_cast<FontScale>(scaleVal);
    }
    outPrefs.crtScanlines = prefs.getBool("crt_scan", false);
    prefs.end();
}

void saveEditorPrefs(const EditorPrefs& prefs) {
    Preferences store;
    if (!store.begin(kPrefsNamespace, false)) {
        return;
    }
    store.putUChar("font_scale", static_cast<uint8_t>(prefs.fontScale));
    store.putBool("crt_scan", prefs.crtScanlines);
    store.end();
}

}  // namespace markdown_editor
}  // namespace cardputer_os
