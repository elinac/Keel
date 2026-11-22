#pragma once
namespace keel { struct AppState; struct AppCore; }
namespace keel::ui { struct WindowViewModel; }
namespace keel {
void FillExtensionStoreView(AppState& state, ui::WindowViewModel& vm);
bool ExtensionStoreAction(AppState& state, int action);
void TickExtensionStoreUi(AppState& state);
void ReleaseExtensionStoreOwner(AppState& state);
void StopExtensionStore(AppCore& core);
}
