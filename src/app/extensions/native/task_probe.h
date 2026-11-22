#pragma once
#include <iosfwd>
#include <string>
namespace keel { struct AppState; }
namespace keel::extensions::native {
bool RunArchiveTaskProbe(AppState&, const std::wstring& output, std::ostream& report);
}
