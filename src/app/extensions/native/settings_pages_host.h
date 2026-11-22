#pragma once
#include <windows.h>
namespace keel { struct AppState; namespace ui { struct WindowViewModel; } }
namespace keel::extensions::native {
void SyncSettingsPagesHost(AppState& owner, const ui::WindowViewModel& vm);
void CloseSettingsPagesHost(HWND owner);
}
