#pragma once
#include <string>
namespace keel {
struct AppState;
}
namespace keel::app::ai {
bool RunAiAuthorizationProbe(AppState &state, const std::wstring &directory);
}
