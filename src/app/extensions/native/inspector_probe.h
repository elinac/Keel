#pragma once
#include <string>
namespace keel { struct AppState; }
namespace keel::extensions::native { bool RunInspectorProbe(AppState&, const std::wstring&); }
