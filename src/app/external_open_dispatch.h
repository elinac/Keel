#pragma once
namespace keel {
struct AppState;
void DispatchQueuedExternalOpen(AppState& state);
void TickExternalOpen(AppState& state);
}
