#pragma once
#include <string>
namespace keel { struct AppState; }
namespace keel::extensions::native { bool RunUiProbe(AppState&, const std::wstring&); }
