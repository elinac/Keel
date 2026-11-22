#pragma once

namespace keel::app {
// Call once after COM and localization initialize. Failure leaves startup unaffected.
void UpdateWindowJumpList();
} // namespace keel::app
