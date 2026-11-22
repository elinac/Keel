#pragma once
#include <string>
namespace keel { struct AppState; }
namespace keel::extensions::native {
bool RunTargetProbe(AppState& owner, const std::wstring& directory);
}
