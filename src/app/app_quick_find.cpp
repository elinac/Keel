#include "app_quick_find.h"
#include "app_hosted_edit.h"
#include "app_input.h"
#include "app_navigation.h"
#include "listing_selection_restore.h"
#include "quick_find_cursor.h"
#include "quick_find_prefs.h"
#include "../common/localization.h"
#include "../ui/edit_host.h"
#include "../ui/typography.h"
#include "../ui/ui_renderer.h"

namespace keel {
namespace {
using Matches = ui::PaneViewModel::FilterMap;

bool Active(const app::Tab* tab) {
    return tab && tab->QuickFindActive();
}

std::wstring CachedSelectionKey(const app::Tab& tab, size_t source) {
    if (!tab.content_results) return app::ListingSelectionKey(tab.EntryAt(source));
    index::ContentResultStore::Row row;
    if (!tab.content_results->TryGetCached(source, row)) return {};
    return app::ListingSelectionKey(row.entry);
}

void RememberOrigin(app::Tab& tab) {
    auto& origin = tab.quick_find.origin;
    origin.x = tab.scroll_x;
    origin.y = tab.scroll_y;
    if (tab.all_selected) {
        if (tab.content_results) {
            origin.all_content = true;
            origin.content_order = tab.content_results->OrderRevision();
        } else {
            origin.all_rows = tab.TreeEntries() ? tab.tree->combined : tab.snapshot;
        }
    }
    const auto remember = [&](int source) {
        if (source < 0 || source >= tab.CountBound()) return;
        const auto key = CachedSelectionKey(tab, static_cast<size_t>(source));
        if (key.empty()) return;
        if (source == tab.selected_index) origin.focus = key;
        if (!tab.all_selected) origin.keys.insert(key);
    };
    if (tab.all_selected) remember(tab.selected_index);
    else for (int source : tab.selected) remember(source);
}

void RestoreOrigin(AppState& s, app::Pane& owner, app::Tab::QuickFind::Origin& origin) {
    auto& tab = *owner.ActiveTab();
    ui::PaneViewModel pane;
    app::FillPaneViewModel(pane, owner, &s.places);
    const auto rows = tab.TreeEntries() ? tab.tree->combined : tab.snapshot;
    const bool all = (origin.all_rows && origin.all_rows == rows) ||
        (origin.all_content && tab.content_results &&
         tab.content_results->OrderRevision() == origin.content_order);
    if (!all && origin.all_rows) {
        for (const auto& entry : *origin.all_rows) origin.keys.insert(app::ListingSelectionKey(entry));
    }
    if (all && !pane.filter_map && pane.EntryCount() == tab.EntryCount()) {
        tab.SelectAll();
    } else {
        std::vector<int> restored;
        if (all || !origin.keys.empty()) {
            const int count = static_cast<int>(pane.EntryCount());
            for (int row = 0; row < count; ++row) {
                const int source = pane.SourceIndex(row);
                if (source < 0) continue;
                const auto key = CachedSelectionKey(tab, static_cast<size_t>(source));
                if (key.empty()) {
                    if (!pane.filter_map) {
                        constexpr int page = static_cast<int>(index::ContentResultStore::kPageSize);
                        row += page - row % page - 1;
                    }
                    continue;
                }
                if (!all && !origin.keys.contains(key)) continue;
                restored.push_back(source);
                if (key == origin.focus) std::swap(restored.front(), restored.back());
            }
        }
        tab.SelectIndices(restored);
    }
    tab.scroll_y = origin.y;
    tab.scroll_x = origin.x;
    if (&owner == s.pane) {
        s.scrollTargetY = tab.scroll_y;
        s.scrollTargetX = tab.scroll_x;
        ClampScroll(s);
    }
}

void ReleaseEditor(AppState& s) {
    auto& host = s.quickFind;
    host.owner = nullptr;
    host.composing = false;
    if (!host.edit) return;
    if (GetFocus() == host.edit) SetFocus(s.hwnd);
    ShowWindow(host.edit, SW_HIDE);
}

void Close(AppState& s, app::Pane& owner) {
    auto& tab = *owner.ActiveTab();
    if (s.quickFind.owner == &tab) ReleaseEditor(s);
    if (&owner == s.pane) CancelScrollAnimation(s);
    ui::PaneViewModel pane;
    app::FillPaneViewModel(pane, owner, &s.places);
    const bool empty = !pane.quick_find_matches || pane.quick_find_matches->empty();
    auto origin = std::move(tab.quick_find.origin);
    tab.quick_find = {};
    if (empty) RestoreOrigin(s, owner, origin);
    else if (&owner == s.pane) {
        ClampScroll(s);
        EnsureRowVisible(s, tab, tab.selected_index);
    }
    InvalidateRect(s.hwnd, nullptr, FALSE);
}

int CurrentOrdinal(app::Tab& tab, const std::shared_ptr<const Matches>& matches) {
    auto& q = tab.quick_find;
    if (!matches) return -1;
    if (q.ranked.lock() != matches || q.cursor_source != tab.selected_index) {
        q.ranked = matches;
        q.cursor_source = tab.selected_index;
        q.ordinal = app::QuickFindOrdinal(*matches, tab.selected_index, 0);
    }
    return q.ordinal;
}

void UpdateResults(AppState& s, app::Tab& tab, int step = 0, bool switching = false) {
    CancelFileClick(s);
    CancelScrollAnimation(s);
    ui::PaneViewModel pane;
    app::FillPaneViewModel(pane, *s.pane, &s.places);
    const auto& matches = pane.quick_find_matches;
    if (matches && !matches->empty()) {
        int ordinal = CurrentOrdinal(tab, matches);
        if (step) ordinal = app::QuickFindOrdinal(*matches, tab.selected_index, step);
        else if (ordinal < 0 || (!switching && !tab.quick_find.filtering)) ordinal = 0;
        // Narrow an existing multi-selection without replacing it by one row.
        if (step || !tab.quick_find.filtering || !tab.SelectedCount())
            tab.SelectOnly((*matches)[static_cast<size_t>(ordinal)]);
        ClampScroll(s);
        EnsureRowVisible(s, tab, tab.selected_index);
    } else if (tab.quick_find.filtering) {
        ClampScroll(s);
    }
    InvalidateRect(s.hwnd, nullptr, FALSE);
}

void Toggle(AppState& s, app::Tab& tab) {
    tab.quick_find.filtering = !tab.quick_find.filtering;
    SetQuickFindMode(s, tab.quick_find.filtering ? 1 : 0);
    UpdateResults(s, tab, 0, true);
}

LRESULT CALLBACK EditProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR data) {
    auto& s = *reinterpret_cast<AppState*>(data);
    auto& host = s.quickFind;
    if (msg == WM_IME_STARTCOMPOSITION) host.composing = true;
    if (msg == WM_KEYDOWN && !host.composing && host.owner == ActiveTab(s)) {
        if (QuickFindKey(s, wp)) return 0;
        const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        if ((ctrl && (wp == 'F' || wp == 'E' || wp == 'L' || wp == 'K')) ||
            wp == VK_F3 || wp == VK_F5 || wp == VK_F6) {
            SetFocus(s.hwnd);
            return SendMessageW(s.hwnd, msg, wp, lp);
        }
    }
    if (msg == WM_CHAR && !host.composing && (wp == VK_ESCAPE || wp == VK_RETURN || wp == VK_TAB))
        return 0;
    LRESULT result = 0;
    if (!HandleHostedEditMessage(s, hwnd, msg, wp, lp, result))
        result = ui::DefPresentedChildEditProc(s.compositor, HostedEditFormat(s, hwnd),
            HostedEditForeground(s), HostedEditBackground(s), hwnd, msg, wp, lp);
    if (msg == WM_IME_ENDCOMPOSITION) {
        host.composing = false;
        SyncQuickFindEdit(s);
    }
    if (msg == WM_KILLFOCUS && host.owner) {
        host.owner = nullptr;
        host.composing = false;
        ShowWindow(hwnd, SW_HIDE);
        InvalidateRect(s.hwnd, nullptr, FALSE);
    }
    if (msg == WM_NCDESTROY) host.edit = nullptr;
    return result;
}

bool FocusEditor(AppState& s, app::Tab& tab) {
    auto& host = s.quickFind;
    if (host.owner == &tab && host.edit && GetFocus() == host.edit) return true;
    if (!host.edit) {
        EnsureEditVisuals(s);
        host.edit = ui::CreateKeelPaintedChildEdit(s.hwnd, L"", 0, true);
        if (!host.edit) return false;
        if (!SetWindowSubclass(host.edit, EditProc, 1, reinterpret_cast<DWORD_PTR>(&s))) {
            DestroyWindow(host.edit);
            host.edit = nullptr;
            return false;
        }
        SendMessageW(host.edit, WM_SETFONT, reinterpret_cast<WPARAM>(s.editFont), FALSE);
        SendMessageW(host.edit, EM_SETLIMITTEXT, 1024, 0);
    }
    host.owner = &tab;
    host.syncing = true;
    SetWindowTextW(host.edit, tab.quick_find.text.c_str());
    const auto end = tab.quick_find.text.size();
    SendMessageW(host.edit, EM_SETSEL, end, static_cast<LPARAM>(end));
    host.syncing = false;
    for (const auto& surface : host.surfaces)
        if (surface.tab == &tab) PlaceHostedEdit(host.edit, s.hwnd, surface.layout.edit, s.scale, 0, 0);
    ShowWindow(host.edit, SW_SHOWNOACTIVATE);
    SetFocus(host.edit);
    InvalidateRect(s.hwnd, nullptr, FALSE);
    return true;
}
} // namespace

void DisableQuickFind(AppState& s) {
    ForEachPane(s, [&](app::Pane& owner) {
        if (Active(owner.ActiveTab())) Close(s, owner);
    });
    s.listTypeAhead = {};
}

bool TypeQuickFind(AppState& s, wchar_t ch) {
    auto& tab = *ActiveTab(s);
    if (!Active(&tab)) {
        tab.quick_find = {};
        tab.quick_find.path = tab.current_path;
        tab.quick_find.filtering = QuickFindMode(s) == 1;
        RememberOrigin(tab);
    }
    if (!FocusEditor(s, tab)) return false;
    SendMessageW(s.quickFind.edit, WM_CHAR, ch, 1);
    return true;
}

void SyncQuickFindEdit(AppState& s) {
    auto& host = s.quickFind;
    auto* tab = ActiveTab(s);
    if (host.syncing || host.composing || !tab || host.owner != tab ||
        tab->quick_find.path != tab->current_path) return;
    wchar_t text[1025]{};
    GetWindowTextW(host.edit, text, ARRAYSIZE(text));
    if (tab->quick_find.text == text) return;
    if (!text[0]) {
        Close(s, *s.pane);
        return;
    }
    tab->quick_find.text = text;
    UpdateResults(s, *tab);
}

bool QuickFindKey(AppState& s, WPARAM key) {
    auto* tab = ActiveTab(s);
    if (!Active(tab) || s.quickFind.composing || (GetKeyState(VK_CONTROL) & 0x8000) ||
        (GetKeyState(VK_MENU) & 0x8000) || (GetKeyState(VK_SHIFT) & 0x8000)) return false;
    const bool editing = s.quickFind.owner == tab;
    if (!editing && GetFocus() != s.hwnd) return false;
    if (key == VK_ESCAPE) {
        Close(s, *s.pane);
    } else if (!editing && (key == VK_SPACE || key == VK_BACK)) {
        // WM_CHAR for this key has already been queued to the list window.
        FocusEditor(s, *tab);
    } else if (key == VK_TAB) {
        Toggle(s, *tab);
        FocusEditor(s, *tab);
    } else if (key == VK_RETURN) {
        ui::PaneViewModel pane;
        app::FillPaneViewModel(pane, *s.pane, &s.places);
        if (!tab->loading && CurrentOrdinal(*tab, pane.quick_find_matches) >= 0) {
            ReleaseEditor(s);
            OpenSelected(s, false, true);
        }
    } else if (!editing) {
        return false;
    } else if (key == VK_UP || key == VK_DOWN) {
        UpdateResults(s, *tab, key == VK_UP ? -1 : 1);
    } else return false;
    return true;
}

bool QuickFindPointer(AppState& s, UINT message, int x, int y) {
    auto& host = s.quickFind;
    const auto inside = [x, y](D2D1_RECT_F r) {
        return x >= r.left && x < r.right && y >= r.top && y < r.bottom;
    };
    for (const auto& surface : host.surfaces) {
        if (!inside(surface.layout.card)) continue;
        auto* pane = PaneAtSlot(s, surface.slot);
        if (!pane || pane->ActiveTab() != surface.tab || !Active(surface.tab)) continue;
        if (message == WM_MOUSEMOVE || message == WM_SETCURSOR) {
            SetCursor(LoadCursorW(nullptr, inside(surface.layout.edit) ? IDC_IBEAM : IDC_HAND));
            if (message == WM_MOUSEMOVE) {
                using I = l10n::StringId;
                ui::HitTestResult hit;
                hit.region = ui::HitTestResult::QuickFindBar;
                hit.pane_index = surface.slot;
                if (inside(surface.layout.toggle))
                    hit.label = l10n::Get(surface.tab->QuickFiltering() ? I::QuickLocate : I::QuickFilter) + L" (Tab)";
                else if (inside(surface.layout.close)) hit.label = l10n::Get(I::Close) + L" (Esc)";
                if (UpdatePointerHover(s, hit, {x, y})) InvalidateRect(s.hwnd, nullptr, FALSE);
            }
            return true;
        }
        if (message != WM_LBUTTONDOWN) return true;
        const auto bar = surface.layout;
        FocusPane(s, pane);
        auto& tab = *pane->ActiveTab();
        if (inside(bar.close)) Close(s, *pane);
        else {
            if (inside(bar.toggle)) Toggle(s, tab);
            FocusEditor(s, tab);
        }
        return true;
    }
    if (message == WM_LBUTTONDOWN || message == WM_RBUTTONDOWN) {
        if (host.owner) ReleaseEditor(s);
        if (auto* tab = ActiveTab(s); Active(tab) && !tab->quick_find.filtering && PointInList(s, x, y))
            Close(s, *s.pane);
    }
    return false;
}

void DrawQuickFind(AppState& s, const ui::WindowViewModel& vm, const ui::Theme& theme) {
    auto& host = s.quickFind;
    host.surfaces.clear();
    bool shown = false;
    const auto draw = [&](const ui::PaneViewModel& pane, D2D1_RECT_F bounds, int slot) {
        if (pane.quick_find_text.empty()) return;
        auto* owner = PaneAtSlot(s, slot);
        if (!owner) return;
        auto& tab = *owner->ActiveTab();
        if (!Active(&tab)) return;
        const auto& matches = pane.quick_find_matches;
        const auto total = matches ? matches->size() : 0;
        const auto count = std::to_wstring(CurrentOrdinal(tab, matches) + 1) + L" / " + std::to_wstring(total);
        const float width = ui::typography::MeasureLine(&s.compositor, s.compositor.SmallFormat(), count);
        const int row = pane.ViewIndex(tab.selected_index);
        const auto selected = row < 0 ? D2D1_RECT_F{} : s.renderer.ItemRectInPane(pane, bounds, row);
        const auto bar = ui::LayoutQuickFind(s.renderer.PaneListRect(pane, bounds), selected, s.scale, width);
        if (bar.card.right <= bar.card.left) return;
        host.surfaces.push_back({&tab, slot, bar});
        const bool editing = host.owner == &tab && owner == s.pane && host.edit;
        if (editing) {
            PlaceHostedEdit(host.edit, s.hwnd, bar.edit, s.scale, 0, 0);
            shown = true;
        }
        POINT pt{};
        GetCursorPos(&pt);
        ScreenToClient(s.hwnd, &pt);
        s.renderer.DrawQuickFindBar(bar, theme, pane.quick_find_text, count, tab.quick_find.filtering,
            total == 0, editing ? host.edit : nullptr, {float(pt.x), float(pt.y)});
    };
    if (vm.pane_slots.empty()) draw(vm.pane, FocusedPaneRect(s), -1);
    else for (size_t i = 0; i < vm.pane_slots.size(); ++i)
        draw(vm.pane_slots[i].pane, vm.pane_slots[i].rect, static_cast<int>(i));
    if (!shown && host.owner) ReleaseEditor(s);
}
} // namespace keel
