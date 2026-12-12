#include "../app/app_internal.h"
#include "../app/address_path_open.h"
#include "../ui/ui_renderer.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <functional>

namespace keel::ui {
struct FluentMenuTestPeer {
    static bool ScrollLast(FluentMenu& menu) {
        menu.ScrollTo(menu.MaxScrollPx());
        return menu.scroll_y_ > 0 && menu.model_.RowTopPx(menu.model_.Count() - 1) - menu.scroll_y_ < menu.ViewportPx();
    }
    static void Click(FluentMenu& menu, int row, UINT message) {
        const int y = FluentMenu::kShadowMargin + static_cast<int>(
            menu.model_.RowTopPx(row) + menu.model_.RowHeightPx(row) * 0.5f - menu.scroll_y_);
        SendMessageW(menu.hwnd_, message, 0, MAKELPARAM(FluentMenu::kShadowMargin + 30, y));
        if (!menu.animating_out_) menu.Dismiss();
    }
    static bool Snapshot(FluentMenu& menu, const std::wstring& path) {
        std::vector<FluentMenuItem> items;
        for (int i = 0; i < menu.model_.Count(); ++i) items.push_back(*menu.model_.At(i));
        return menu.SaveDebugSnapshot(path.c_str(), std::move(items), 0);
    }
    static bool Ready(FluentMenu& menu, int count) { return count > 0 ? menu.model_.Count() == count && menu.model_.At(0)->enabled : menu.model_.Count() == 1 && menu.model_.At(0)->text == l10n::Get(count == 0 ? l10n::StringId::EmptyFolder : l10n::StringId::DirectoryUnavailable); }
    static bool Compact(FluentMenu& menu, bool many) {
        std::cout << "menu width=" << menu.model_.WidthPx() << " body=" << menu.BodyHeightPx()
                  << " surface=" << menu.surf_.w << "x" << menu.surf_.h << " rows=" << menu.model_.Count() << std::endl;
        return menu.model_.WidthPx() >= 180 * menu.scale_ && menu.model_.WidthPx() <= 320 * menu.scale_ + 1 &&
            (!many || (menu.MaxScrollPx() > 0 && menu.BodyHeightPx() <= menu.model_.RowTopPx(10) + 4 * menu.scale_));
    }
    static bool Choose(FluentMenu& menu, const std::wstring& name) {
        for (int i = 0; i < menu.model_.Count(); ++i) {
            const auto* item = menu.model_.At(i);
            if (item->enabled && item->text == name) {
                menu.result_ = menu.InvokeRow(i);
                menu.Dismiss();
                return true;
            }
        }
        return false;
    }
};
}
namespace {
std::function<void()> menu_step;
void CALLBACK MenuTick(HWND, UINT, UINT_PTR, DWORD) { if (menu_step) menu_step(); }
}

int main() {
    std::cout << "[STAGE] main" << std::endl;
    using namespace keel;
    OleInitialize(nullptr);
    std::cout << "[STAGE] OLE ready" << std::endl;
    l10n::Initialize(GetModuleHandleW(nullptr), L"zh-CN");
    auto state = std::make_unique<AppState>();
    auto& s = *state;
    s.isolatedTest = true;
    s.appPrefs.persist = s.searchHistory.persist = s.places.persist = false;
    s.hwnd = CreateWindowExW(0, L"STATIC", L"", WS_OVERLAPPEDWINDOW,
        -20000, -20000, 1100, 720, nullptr, nullptr, nullptr, nullptr);
    std::cout << "[STAGE] initialize compositor" << std::endl;
    if (!s.hwnd || !s.compositor.Init(s.hwnd)) return 2;
    std::cout << "[STAGE] compositor ready" << std::endl;
    s.compositor.RecreateTextFormats(1);
    s.renderer.SetCompositor(&s.compositor);
    s.renderer.SetScale(1);
    s.window_tabs.EnsureDefault();
    s.pane = s.window_tabs.Active()->FocusedPane();
    auto* tab = ActiveTab(s);
    const auto root = std::filesystem::temp_directory_path() /
        (L"Keel-address-test-" + std::to_wstring(GetCurrentProcessId()));
    std::filesystem::create_directories(root / L"Sample Folder");
    const auto file = root / L"Sample File.txt";
    std::ofstream(file) << "address fixture";
    tab->current_path = fs::NormalizePath(root.wstring());
    const auto origin = tab->current_path;
    int failures = 0;
    auto check = [&](bool ok, const char* name) {
        std::cout << (ok ? "[PASS] " : "[FAIL] ") << name << std::endl;
        failures += !ok;
    };
    for (float scale : {1.0f, 1.5f}) {
        s.renderer.SetScale(scale);
        s.compositor.RecreateTextFormats(scale);
        ui::PaneViewModel pane;
        pane.path = L"D:\\projects\\a very long parent folder\\skins\\Test";
        std::vector<ui::MainRenderer::BreadcrumbPlaced> placed;
        auto layout = [&](float width) {
            s.renderer.BreadcrumbLayoutIn(pane, {0, 0, width * scale, 32 * scale}, placed);
        };
        layout(1200);
        const auto count = ui::SplitBreadcrumb(pane.path).size();
        check(placed.size() == count, "roomy address shows all levels");
        const float natural = placed.back().rc.right - placed.back().rc.left;
        bool reserved = true, root_two = false, root_one = false, tail_only = false, truncated = false;
        for (int width = 800; width >= 100; width -= 2) {
            layout(static_cast<float>(width));
            if (placed.empty()) { reserved = false; break; }
            const auto& last = placed.back();
            reserved &= last.text == L"Test" && last.rc.right + (14 + 32) * scale <= width * scale + 0.01f;
            const bool full_name = last.rc.right - last.rc.left >= natural - 0.01f;
            if (!root_two && placed.size() == 4 && placed[0].text == L"D:" && placed[1].text == L"\u2026" &&
                placed[2].text == L"skins" && full_name) {
                root_two = true;
                const D2D1_RECT_F addr{0, 0, width * scale, 32 * scale};
                ui::HitTestResult more, arrow, blank;
                check(s.renderer.HitBreadcrumb(pane, addr, placed[1].rc.left + 1, 16 * scale, more) &&
                      more.region == ui::HitTestResult::BreadcrumbOverflow && more.folded.size() == 2 &&
                      more.folded[0].path == L"D:\\projects" &&
                      more.folded[1].path == L"D:\\projects\\a very long parent folder",
                      "overflow contains only hidden directories, ordered from root");
                check(s.renderer.HitBreadcrumb(pane, addr, last.rc.right, 16 * scale, arrow) &&
                      arrow.region == ui::HitTestResult::BreadcrumbArrow && arrow.path == pane.path &&
                      !s.renderer.HitBreadcrumb(pane, addr, last.arrow.right, 16 * scale, blank),
                      "terminal arrow is half-open and followed by edit space");
            }
            if (placed.size() == 3 && placed[0].text == L"D:" && placed[1].text == L"\u2026" &&
                full_name && root_two) root_one = true;
            if (placed.size() == 2 && placed.front().text == L"\u2026" && root_one) {
                if (full_name) tail_only = true;
                else if (tail_only) truncated = true;
            }
        }
        check(reserved, "last arrow ends before a 32 DIP address edit area at every width");
        check(root_two && root_one && tail_only && truncated, "collapse ancestors before shortening the current name");
        layout(1200);
        check(placed.size() == count, "widening restores every breadcrumb");
        pane.path = L"D:\\" + std::wstring(120, L'x');
        layout(200);
        ui::HitTestResult name;
        check(s.renderer.HitBreadcrumb(pane, {0, 0, 200 * scale, 32 * scale}, placed.back().rc.left + 1,
                                       16 * scale, name) && name.label == std::wstring(120, L'x') &&
              name.path == pane.path, "truncated name retains full tooltip and destination");
        ApplyHoverTarget(s, name);
        check(TooltipForHover(s) == std::wstring(120, L'x'), "hover tooltip exposes the complete folder name");
        ApplyHoverTarget(s, {});
        pane.path = L"D:\\\u2026\\Test";
        layout(1200);
        check(placed[placed.size() - 2].folded.empty(), "a real ellipsis directory is not an overflow button");
    }
    s.renderer.SetScale(1);
    s.compositor.RecreateTextFormats(1);
    auto wait_probe = [&] {
        for (int i = 0; i < 300; ++i) {
            if (s.addressPathOpen) {
                std::lock_guard lock(s.addressPathOpen->mutex);
                if (s.addressPathOpen->result) return true;
            }
            Sleep(10);
        }
        return false;
    };
    ShowAddressEditor(s);
    DWORD start_sel = 0, end_sel = 0;
    SendMessageW(s.hwndAddressEdit, EM_GETSEL, reinterpret_cast<WPARAM>(&start_sel), reinterpret_cast<LPARAM>(&end_sel));
    check(start_sel == 0 && end_sel == ClipboardPath(origin).size(), "path editor selects the complete address");
    const std::wstring quoted = L" \t\"" + file.wstring() + L"\"\r\n";
    check(AddressNavigationTarget(quoted) == file.wstring(), "quoted pasted path is cleaned");
    SetWindowTextW(s.hwndAddressEdit, quoted.c_str());
    SendMessageW(s.hwndAddressEdit, WM_KEYDOWN, VK_RETURN, 0);
    check(wait_probe(), "Enter starts background file probe");
    check(!s.addressEditing && tab->current_path == origin, "file Enter leaves folder unchanged");
    PollAddressPathOpen(s);
    check(!s.places.recent_items.empty() &&
        s.places.recent_items.front().path == fs::NormalizePath(file.wstring()),
        "file is dispatched through normal open route");
    ShowAddressEditor(s);
    SetWindowTextW(s.hwndAddressEdit, (root.wstring() + L"\\Sample").c_str());
    UpdateAddressSuggestions(s);
    for (int i = 0; i < 300 && s.addressSuggest.size() < 2; ++i) {
        Sleep(10);
        SendMessageW(s.hwndAddressEdit, WM_TIMER, 0xAC31, 0);
    }
    check(s.addressSuggest.size() == 2 && s.addressSuggestSel == -1,
        "file and directory suggestions do not replace pasted input");
    for (size_t i = 0; i < s.addressSuggest.size(); ++i) {
        if (s.addressSuggest[i].path.ends_with(L"\\")) {
            s.addressSuggestSel = static_cast<int>(i);
            SendMessageW(s.hwndAddressEdit, WM_KEYDOWN, VK_TAB, 0);
            wchar_t text[1024]{};
            GetWindowTextW(s.hwndAddressEdit, text, 1024);
            check(std::wstring(text) == (root / L"Sample Folder").wstring() + L"\\",
                "Tab completes directory with separator");
            break;
        }
    }
    HideAddressEditor(s, false);
    OpenAddressPath(s, file.wstring());
    check(wait_probe(), "second probe completed");
    const auto recent_count = s.places.recent_items.size();
    ++tab->view_generation;
    PollAddressPathOpen(s);
    check(s.places.recent_items.size() == recent_count && !s.addressPathOpen->result,
        "navigation change discards old open result");
    const auto vm = BuildVm(s, false);
    const auto bar = s.renderer.FocusedPaneAddress(vm);
    bool arrow_hit = false, segment_hit = false;
    for (float x = bar.left; x < bar.right; x += 1) {
        const auto hit = s.renderer.HitTest(vm, D2D1::RectF(0, 0, 1100, 720), x, (bar.top + bar.bottom) / 2);
        arrow_hit |= hit.region == ui::HitTestResult::BreadcrumbArrow && fs::NormalizePath(hit.path) == origin;
        segment_hit |= hit.region == ui::HitTestResult::BreadcrumbSegment && fs::NormalizePath(hit.path) == origin;
    }
    check(arrow_hit && segment_hit, "current folder arrow and name have separate hit targets");
    const auto blank = s.renderer.HitTest(vm, D2D1::RectF(0, 0, 1100, 720),
                                         bar.right - 32, (bar.top + bar.bottom) / 2);
    check(blank.region == ui::HitTestResult::AddressBar, "reserved edit space is not a breadcrumb");
    auto badged = vm;
    for (auto& slot : badged.pane_slots) {
        slot.pane.header_text = L"Test";
        slot.pane.title_change_badge = {L"Today", L"", 6, true, 0};
    }
    const auto field = s.renderer.FocusedPaneAddress(badged);
    bool badge_clear = true;
    for (float x = field.left; x < field.right; ++x)
        badge_clear &= s.renderer.HitTest(badged, D2D1::RectF(0, 0, 1100, 720), x,
            (field.top + field.bottom) / 2).region != ui::HitTestResult::ChangeBadge;
    check(badge_clear && field.right < bar.right, "change badge does not steal the address hit area");
    ui::HitTestResult more;
    more.region = ui::HitTestResult::BreadcrumbOverflow;
    more.control_bounds = {50, 50, 90, 80};
    more.pane_index = 0;
    for (int i = 0; i < 15; ++i)
        more.folded.push_back({std::to_wstring(i), origin + L"\\" + std::to_wstring(i)});
    auto drag = more;
    check(UpdateBreadcrumbDrag(s, drag, {60, 60}, 100) && !s.breadcrumbDropMenu.rows,
          "dragging across overflow does not drop into the current pane");
    drag = more;
    check(UpdateBreadcrumbDrag(s, drag, {60, 60}, 1100) && s.breadcrumbDropMenu.rows == 10,
          "hover opens bounded non-modal ancestor targets");
    drag = {};
    const auto& menu = s.breadcrumbDropMenu;
    check(!UpdateBreadcrumbDrag(s, drag, {60, static_cast<LONG>(menu.bounds.top + 1.5f * menu.row_height)}, 1200) &&
          drag.region == ui::HitTestResult::BreadcrumbSegment && drag.path == more.folded[1].path &&
          drag.pane_index == 0, "drag resolves the menu row instead of the list underneath");
    const POINT bottom{60, static_cast<LONG>(menu.bounds.bottom - 1)};
    s.breadcrumbDropMenu.scroll_tick = GetTickCount64() - 200;
    check(TickDropEdgeScroll(s, bottom) && !UpdateBreadcrumbDrag(s, drag, bottom, GetTickCount64()) &&
          drag.path == more.folded[10].path, "hovering the drag menu edge scrolls to the next hidden level");
    check(ResolveDropTarget(s, {file.wstring()}, bottom, MK_CONTROL, DROPEFFECT_COPY, 0) == DROPEFFECT_COPY &&
          s.dropDestDir == more.folded[10].path, "drop resolution uses the scrolled ancestor row");
    ClearDropFeedback(s);
    check(s.breadcrumbDropMenu.items.empty(), "drag cancellation clears the menu");
    for (UINT message : {WM_LBUTTONUP, WM_MBUTTONUP, WM_RBUTTONUP}) {
        if (!EnsureMenu(s)) return 2;
        ui::FluentMenuItem item{1, L"Test"};
        item.middle_command = 2;
        item.context_command = 3;
        bool clicked = false;
        menu_step = [&] {
            if (!s.menu->IsOpen() || clicked) return;
            clicked = true;
            ui::FluentMenuTestPeer::Click(*s.menu, 0, message);
        };
        const auto click_timer = SetTimer(nullptr, 0, 100, MenuTick);
        if (!click_timer) return 2;
        const int command = s.menu->TrackPopup({100, 100}, {item});
        KillTimer(nullptr, click_timer);
        menu_step = {};
        check(command == (message == WM_LBUTTONUP ? 1 : message == WM_MBUTTONUP ? 2 : 3),
              "left, middle and right clicks select distinct menu actions");
    }
    bool selected = false;
    const auto deadline = GetTickCount64() + 4000;
    menu_step = [&] {
        if (selected) return;
        if (s.menu && s.menu->IsOpen()) {
            selected |= ui::FluentMenuTestPeer::Choose(*s.menu, L"Sample Folder");
            if (!selected && GetTickCount64() > deadline) {
                s.menu->Dismiss();
                menu_step = {};
            }
        }
    };
    const auto timer = SetTimer(nullptr, 0, 50, MenuTick);
    ShowBreadcrumbChildren(s, origin, {100, 100});
    KillTimer(nullptr, timer);
    menu_step = {};
    check(selected && tab->current_path == fs::NormalizePath((root / L"Sample Folder").wstring()),
        "async breadcrumb menu selects and navigates to child directory");
    for (float scale : {1.0f, 1.5f}) {
    s.menu.reset();
    s.scale = scale;
    s.compositor.RecreateTextFormats(scale);
    for (int count : {1, 80, 0, -1}) {
        const auto fixture = root / (L"menu-" + std::to_wstring(count));
        if (count >= 0) std::filesystem::create_directories(fixture);
        for (int i = 0; i < count; ++i)
            std::filesystem::create_directory(fixture / (std::to_wstring(i) + std::wstring(count == 80 ? 120 : 3, L'x')));
        bool ready = false, compact = false;
        const auto start = GetTickCount64();
        menu_step = [&] {
            if (ready || !s.menu || !s.menu->IsOpen()) return;
            if (ui::FluentMenuTestPeer::Ready(*s.menu, count)) {
                ready = true;
                compact = ui::FluentMenuTestPeer::Compact(*s.menu, count > 10);
                std::cout << "data ready ms=" << GetTickCount64() - start << std::endl;
                check(ui::FluentMenuTestPeer::Snapshot(*s.menu, L"build/address-menu-" + std::to_wstring(count) + L"-" + std::to_wstring(static_cast<int>(scale * 100)) + L".png"), "save bounded directory menu image");
                if (count > 10) check(ui::FluentMenuTestPeer::ScrollLast(*s.menu), "last directory reachable by scrolling");
                s.menu->Dismiss();
            } else if (GetTickCount64() - start > 4000) { ready = true; s.menu->Dismiss(); }
        };
        const auto sizing_timer = SetTimer(nullptr, 0, 15, MenuTick);
        ShowBreadcrumbChildren(s, fixture.wstring(), {100, 100});
        KillTimer(nullptr, sizing_timer);
        menu_step = {};
        check(ready && compact, count == 1 ? "small directory menu compact" : count == 80 ? "80 long directory names bounded and scrollable" : count == 0 ? "empty menu compact" : "unavailable menu compact");
    }
    }
    if (s.menu) {
        std::vector<ui::FluentMenuItem> items{{1, L"Sample Folder"}, {2, L"Other Folder"}};
        check(s.menu->SaveDebugSnapshot(L"build/address-folders-menu.png", items, 0), "save directory menu image");
    }
    DestroyWindow(s.hwndAddressEdit);
    s.hwndAddressEdit = nullptr;
    s.compositor.Shutdown();
    DestroyWindow(s.hwnd);
    s.hwnd = nullptr;
    std::filesystem::remove_all(root);
    state.reset();
    OleUninitialize();
    return failures ? 1 : 0;
}
