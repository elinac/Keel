#include "ui_renderer_internal.h"
#include "quick_find_layout.h"
#include "edit_host.h"
#include "snack_style.h"

namespace keel::ui {
void MainRenderer::DrawQuickFindBar(const QuickFindLayout& bar, const Theme& theme,
                                   std::wstring_view text, std::wstring_view count,
                                   bool filtering, bool empty, HWND editor, D2D1_POINT_2F pointer) {
    const auto hover = [&](D2D1_RECT_F r) {
        return pointer.x >= r.left && pointer.x < r.right && pointer.y >= r.top && pointer.y < r.bottom;
    };
    const float radius = theme.radius_control * scale_;
    const auto error = !IsHighContrast() && theme.bg.r < .5f
        ? MixColor(theme.danger, theme.text, .48f) : theme.danger;
    if (!IsHighContrast())
        DrawElevationShadow(compositor_->Dc(), bar.card, radius, 4 * scale_, 2 * scale_,
                            D2D1::ColorF(0.f, 0.f, 0.f, .18f));
    painter_.FillRoundedRect(bar.card, radius, theme.surface_flyout);
    painter_.StrokeRoundedRect(bar.card, radius, empty ? WithAlpha(error, .6f) : theme.stroke_card);
    const auto icon = [&](D2D1_RECT_F r, const wchar_t* glyph, D2D1_COLOR_F color) {
        if (r.right > r.left)
            DrawIconText(r.left, r.top, r.right - r.left, r.bottom - r.top, glyph, L"", color, .85f);
    };
    icon(bar.search, kIconSearch, empty ? error : theme.text_secondary);
    if (filtering || hover(bar.toggle))
        painter_.FillRoundedRect(bar.toggle, 5 * scale_,
            filtering ? (hover(bar.toggle) ? theme.accent_hover : theme.accent) : theme.fill_hover);
    icon(bar.toggle, kIconFilter, filtering ? theme.accent_text : theme.text);
    if (hover(bar.close)) painter_.FillRoundedRect(bar.close, 5 * scale_, theme.fill_hover);
    icon(bar.close, kIconCloseSmall, theme.text_secondary);
    if (bar.count.right > bar.count.left)
        painter_.DrawText(count, bar.count, compositor_->SmallFormat(), empty ? error : theme.text_secondary);
    if (editor) {
        RECT r{};
        GetClientRect(editor, &r);
        MapWindowPoints(editor, GetParent(editor), reinterpret_cast<POINT*>(&r), 2);
        const D2D1_RECT_F field{float(r.left), float(r.top), float(r.right), float(r.bottom)};
        painter_.FillRoundedRect({bar.edit.left, bar.card.bottom - 3 * scale_,
            bar.edit.right, bar.card.bottom - scale_}, scale_, empty ? error : theme.accent);
        if (DrawKeelPaintedChildEdit(*compositor_, compositor_->TextFormat(), theme.text,
                                     theme.surface_flyout, editor, field)) return;
    }
    painter_.DrawText(text, bar.edit, compositor_->TextFormat(), theme.text);
}
} // namespace keel::ui
