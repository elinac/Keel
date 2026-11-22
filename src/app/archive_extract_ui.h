// archive_extract_ui.h — per-window extract queue for double-click and Enter.
#pragma once

#include <windows.h>

namespace keel {
struct AppState;
namespace fs { struct DirEntry; }
namespace app { struct Pane; }
}

namespace keel {

// True when this file is an archive the double-click/Enter path should not open.
bool ConsumeExtractOpen(AppState& s, const std::wstring& full, const fs::DirEntry& entry);

void HandleExtractMessage(AppState& s, UINT message, WPARAM wparam, LPARAM lparam);
void ShutdownExtractQueue(AppState& s);

// After a listing refresh: select successful folders once, if the pane is still current.
void ApplyExtractSelection(AppState& s, app::Pane& pane);

} // namespace keel
