#pragma once

#include "EditorTypes.h"

namespace cardputer_os {
namespace markdown_editor {

struct EditorPrefs {
    FontScale fontScale = FontScale::Standard25x;
    bool crtScanlines = false;  // CLEAN mode default.
};

void loadEditorPrefs(EditorPrefs& outPrefs);
void saveEditorPrefs(const EditorPrefs& prefs);

}  // namespace markdown_editor
}  // namespace cardputer_os
