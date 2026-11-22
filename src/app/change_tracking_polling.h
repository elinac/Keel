#pragma once
#include <windows.h>

namespace keel::app {
inline bool ShouldPollChangeTracking(HWND window) {
    return window && IsWindowVisible(window) && !IsIconic(window);
}
}
