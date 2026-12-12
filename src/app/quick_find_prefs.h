#pragma once

namespace keel {

struct AppState;

// 0 快速定位（默认），1 快速过滤，2 传统首字母跳转。
int QuickFindMode(const AppState& s);
void SetQuickFindMode(AppState& s, int mode);
void DisableQuickFind(AppState& s);

} // namespace keel
