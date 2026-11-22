#pragma once
#include <string>
#include <iosfwd>
namespace keel { struct AppState; }
namespace keel::extensions::native {
bool RunArchiveCompressionProbe(AppState&, const std::wstring&, std::ostream&);
}

