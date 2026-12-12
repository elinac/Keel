#pragma once
#include <d2d1.h>
#include <algorithm>

namespace keel::ui {
struct QuickFindLayout {
    D2D1_RECT_F card{}, search{}, edit{}, count{}, toggle{}, close{};
};

inline QuickFindLayout LayoutQuickFind(D2D1_RECT_F list, D2D1_RECT_F selected,
                                       float scale, float count_width) {
    QuickFindLayout bar;
    const float width = list.right - list.left, height = list.bottom - list.top;
    if (width < 84 * scale || height < 26 * scale) return bar;
    const float inset = std::clamp((width - 132 * scale) / 2, 0.f, 12 * scale);
    const float h = (std::min)(height, 36 * scale);
    const float gap = (std::min)(12 * scale, (height - h) / 2);
    const float right = list.right - inset;
    const float left = (std::max)(list.left + inset, right - 280 * scale);
    float bottom = list.bottom - gap;
    if (selected.right > left && selected.left < right &&
        selected.bottom > bottom - h && selected.top < bottom &&
        selected.top >= list.top + gap + h) bottom = list.top + gap + h;
    const float top = bottom - h;
    bar.card = {left, top, right, bottom};
    const float button = (std::min)({28 * scale, h, (right - left - 50 * scale) / 2});
    const float y = top + (h - button) / 2;
    const float end = right - 2 * scale;
    bar.close = {end - button, y, end, y + button};
    bar.toggle = {end - 2 * button, y, bar.close.left, y + button};
    bar.edit = {left + 4 * scale, top, bar.toggle.left - 4 * scale, bottom};
    if (bar.edit.right - bar.edit.left >= count_width + 56 * scale) {
        bar.count = {bar.edit.right - count_width, top, bar.edit.right, bottom};
        bar.edit.right = bar.count.left - 6 * scale;
    }
    if (bar.edit.right - bar.edit.left >= 88 * scale) {
        bar.search = {left + 4 * scale, top, left + 32 * scale, bottom};
        bar.edit.left = bar.search.right;
    }
    return bar;
}
} // namespace keel::ui
