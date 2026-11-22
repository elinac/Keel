#pragma once
#include <memory>
#include <string>

namespace keel {
struct AppState;
namespace app { struct Tab; }
struct NetworkLocationLoad;
inline constexpr wchar_t kNetworkLocationsPath[] = L"keel:networks";
void RequestNetworkLocations(AppState& state);
void ApplyNetworkLocations(AppState& state);
void CancelNetworkLocations(AppState& state);
void FillNetworkLocationsView(AppState& state, app::Tab& tab);
bool OpenSystemNetworkShortcut(AppState& state, const std::wstring& path);
} // namespace keel
