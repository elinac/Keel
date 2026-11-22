#pragma once
#include <string>
namespace keel { struct AppState; }
namespace keel::extensions::native {
bool RunPackageProbe(AppState& owner, const std::wstring& output);
}
