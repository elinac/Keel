#pragma once
#include "ui_compositor.h"
#include "../index/index_query.h"
#include <memory>
#include <unordered_map>
#include <vector>

namespace keel::ui {
inline constexpr float kNameHighlightPaddingDip = 2.0f;

struct NameMatchRange {
    UINT32 start = 0;
    UINT32 length = 0;
};

class QuickFindNameHighlight {
public:
    void Prepare(std::wstring_view text, const std::shared_ptr<const std::vector<int>>& matches);
    std::vector<NameMatchRange> Ranges(int source, std::wstring_view name) const;

private:
    std::wstring text_;
    std::weak_ptr<const std::vector<int>> matches_;
    std::unordered_map<int, uint64_t> source_bits_;
    std::vector<index::Term> terms_;
};

std::vector<index::Term> NameHighlightTerms(std::wstring_view filter, std::wstring_view search);
std::vector<NameMatchRange> NameMatchRanges(std::wstring_view name, const std::vector<index::Term>& terms);
std::vector<NameMatchRange> VisibleNameMatchRanges(std::wstring_view original, std::wstring_view shown,
                                                const std::vector<NameMatchRange>& ranges);
void ApplyNameHighlightPadding(IDWriteTextLayout* layout,
                               const std::vector<NameMatchRange>& ranges, float scale);
void DrawNameHighlightBackground(Compositor* compositor, IDWriteTextLayout* layout,
                                 D2D1_POINT_2F origin, const D2D1_RECT_F& clip,
                                 const std::vector<NameMatchRange>& ranges, const Theme& theme, float scale);
}
