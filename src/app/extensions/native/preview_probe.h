#pragma once
#include <string>
#include <iosfwd>
namespace keel { struct AppState; }
namespace keel::extensions::native {
bool RunArchivePreviewProbe(AppState& owner, const std::wstring& output, std::ostream& report);
}
