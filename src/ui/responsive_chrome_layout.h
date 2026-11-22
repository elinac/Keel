#pragma once
#include <d2d1.h>
#include <algorithm>
#include <array>

namespace keel::ui {
enum class NavigationTier { Full, Compact, Narrow, Merged };
struct ResponsiveNavigation {
    std::array<D2D1_RECT_F, 4> navigation{};
    D2D1_RECT_F address{}, search{}, address_text{};
    NavigationTier tier = NavigationTier::Full;
    bool refresh_inside = false, merged = false;
    int breadcrumb_limit = 99;
};
inline ResponsiveNavigation MakeResponsiveNavigation(float width, float left, float top,
    float margin, float scale, bool can_forward, float search_min_dip) {
    ResponsiveNavigation out;
    const float available = (width - left) / scale;
    out.tier = available >= 760 ? NavigationTier::Full : available >= 600 ? NavigationTier::Compact :
        available >= 460 ? NavigationTier::Narrow : NavigationTier::Merged;
    out.refresh_inside = out.tier != NavigationTier::Full;
    out.merged = out.tier == NavigationTier::Merged;
    out.breadcrumb_limit = out.merged ? 1 : out.tier == NavigationTier::Narrow ? 2 : 99;
    const bool hidden = search_min_dip < 0, editing = search_min_dip >= 500;
    const float step = (available < 500 ? 26.0f : 34.0f) * scale;
    float x = left + margin;
    for (int i = 0; i < 3; ++i) {
        if (i == 1 && !can_forward && available < 600) continue;
        out.navigation[i] = {x, top + 6 * scale, x + step - 4 * scale, top + 38 * scale};
        x += step;
    }
    // The path lives on each pane. Refresh stays with the other navigation
    // buttons; the toolbar address rect is empty so nothing draws a second path.
    const float after_nav = x, right = width - margin;
    const float y = top + 4 * scale, bottom = top + 40 * scale;
    out.address = {after_nav, y, after_nav, bottom};
    out.address_text = out.address;
    out.navigation[3] = {after_nav, top + 6 * scale, after_nav + step - 4 * scale, top + 38 * scale};
    const float after_refresh = after_nav + step;
    out.search = {right, y, right, bottom};
    if (out.merged && editing && !hidden) {
        out.search = {after_nav, y, right, bottom};
        out.navigation[3] = {};
        return out;
    }
    if (!hidden && !out.merged) {
        float search_width = out.tier == NavigationTier::Narrow ? 112 * scale :
            out.tier == NavigationTier::Compact ? std::clamp(available * 0.27f, 180.0f, 260.0f) * scale :
            std::clamp(available * 0.27f, 140.0f, 360.0f) * scale;
        if (search_min_dip > 0)
            search_width = (std::max)(search_width, (std::min)(search_min_dip * scale,
                right - after_refresh - margin));
        out.search.left = right - search_width;
        if (out.search.left < after_refresh + margin) out.search.left = after_refresh + margin;
    } else if (!hidden) {
        out.search.left = right - 32 * scale;
        if (out.search.left < after_refresh) out.search.left = after_refresh;
    }
    return out;
}

// Completion list under a pane path field. A zero-width toolbar address used
// to leave only the folder glyph visible, one per row, over the file list.
inline D2D1_RECT_F SuggestionCardRect(const D2D1_RECT_F& anchor, float scale, size_t count) {
    const float width = (std::max)(anchor.right - anchor.left, 280.0f * scale);
    const float top = anchor.bottom + 4.0f * scale;
    const float height = (10.0f + 24.0f + 36.0f * static_cast<float>(count)) * scale;
    return {anchor.left, top, anchor.left + width, top + height};
}
}
