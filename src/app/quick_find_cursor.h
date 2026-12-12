#pragma once
#include <algorithm>
#include <span>

namespace keel::app {
// Matches are ranked, not necessarily sorted by source index.
inline int QuickFindOrdinal(std::span<const int> matches, int source, int step) {
    if (matches.empty()) return -1;
    const auto it = std::find(matches.begin(), matches.end(), source);
    const int count = static_cast<int>(matches.size());
    if (it == matches.end()) return step < 0 ? count - 1 : step > 0 ? 0 : -1;
    const int next = static_cast<int>(it - matches.begin()) + step;
    return next < 0 ? count - 1 : next == count ? 0 : next;
}
} // namespace keel::app
