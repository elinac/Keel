#pragma once
#include <string>
#include <iosfwd>
namespace keel { struct AppState; }
namespace keel::extensions::native {
bool RunArchiveStagingProbe(AppState&, const std::wstring&, std::ostream&);
}
