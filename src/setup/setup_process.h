#pragma once
// Closing running Keel before files are replaced. Port of the
// "closing running Keel" section of installer/KeelSetup.iss.

#include <string>
#include <vector>

namespace keel::setup {

enum class CloseState { Done = 0, Failed = 1, Busy = 2 };

// Asks every Keel (window class KeelMainWindow) whose exe lives in `dirs` to
// exit with the Keel.PrepareUpdateShutdown.v1 handshake. Unattended updates
// never terminate a UI process that did not acknowledge; they keep waiting
// while it reports busy, exactly like the Inno script.
CloseState CloseKeelForUpdate(const std::vector<std::wstring>& dirs, bool unattended_update);

// Stops the KeelIndex service (when it runs from `dirs`) and ends
// Index, preview, Shell, AI and content/document hosts from `dirs`.
void StopKeelHosts(const std::vector<std::wstring>& dirs, bool touch_service);
bool WaitUntilImageGone(const wchar_t* image, const std::vector<std::wstring>& dirs, unsigned timeout_ms);

}  // namespace keel::setup
