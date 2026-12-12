#pragma once
#include "../ui/quick_find_layout.h"
#include <vector>

namespace keel {
struct AppState;
namespace app { struct Tab; }
namespace ui { struct WindowViewModel; struct Theme; }

struct QuickFindHost {
    HWND edit = nullptr;
    const app::Tab* owner = nullptr;
    bool composing = false;
    bool syncing = false;
    struct Surface {
        const app::Tab* tab;
        int slot;
        ui::QuickFindLayout layout;
    };
    std::vector<Surface> surfaces;
};

bool TypeQuickFind(AppState& s, wchar_t ch);
bool QuickFindKey(AppState& s, WPARAM key);
bool QuickFindPointer(AppState& s, UINT message, int x, int y);
void SyncQuickFindEdit(AppState& s);
void DrawQuickFind(AppState& s, const ui::WindowViewModel& vm, const ui::Theme& theme);
} // namespace keel
