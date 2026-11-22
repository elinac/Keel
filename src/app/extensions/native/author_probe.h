#pragma once
#include <string>
namespace keel { struct AppState; }
namespace keel::extensions::native { bool RunAuthorProbe(AppState&, const std::wstring&); }
