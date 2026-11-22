#pragma once
#include <string>
namespace keel { struct AppState; }
namespace keel::extensions::native {
bool RunFileOpsProbe(AppState& owner, const std::wstring& directory);
}
