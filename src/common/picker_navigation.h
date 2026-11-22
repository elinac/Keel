#pragma once
#include <string_view>
namespace keel::picker_navigation {
inline constexpr wchar_t kComputerPath[] = L"keel:computer";
inline bool IsComputerPath(std::wstring_view path) noexcept { return path == kComputerPath; }
}
