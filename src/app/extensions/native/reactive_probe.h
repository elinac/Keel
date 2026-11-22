#pragma once
#include <string>
namespace keel { struct AppState; }
namespace keel::extensions::native { bool RunReactiveProbe(AppState&, const std::wstring&); }
