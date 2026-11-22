#pragma once
#include <string>
namespace keel { struct AppState; }
namespace keel::extensions::native { bool RunDataProbe(AppState &, const std::wstring &); }
