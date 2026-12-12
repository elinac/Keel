#include "../app/app_internal.h"
#include "../app/quick_find_prefs.h"
#include "../ui/ui_renderer.h"
#include <cstdio>

LRESULT CALLBACK WndProcImpl(HWND, UINT, WPARAM, LPARAM);

namespace {
LRESULT CALLBACK TestProc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
    if (message == WM_COMMAND || message == WM_CHAR || message == WM_KEYDOWN)
        return WndProcImpl(hwnd, message, wp, lp);
    return DefSubclassProc(hwnd, message, wp, lp);
}
}

int main(int argc, char**) {
    using namespace keel;
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    OleInitialize(nullptr);
    l10n::Initialize(GetModuleHandleW(nullptr), L"zh-CN");
    auto state = std::make_unique<AppState>();
    auto& s = *state;
    s.isolatedTest = true;
    s.appPrefs.persist = s.searchHistory.persist = s.places.persist = false;
    s.settings.BindUi(s.appPrefs, s.ctxMenuPrefs, s.index, s.networkIndex, {});
    s.hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"", WS_POPUP,
        -20000, -20000, 940, 540, nullptr, nullptr, nullptr, nullptr);
    if (!s.hwnd || !s.compositor.Init(s.hwnd)) return 2;
    SetWindowLongPtrW(s.hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&s));
    SetWindowSubclass(s.hwnd, TestProc, 1, 0);
    s.accentColor = ui::GetAccentColor();
    s.compositor.RecreateTextFormats(1);
    s.renderer.SetCompositor(&s.compositor);
    s.renderer.SetScale(1);
    s.window_tabs.EnsureDefault();
    s.pane = s.window_tabs.Active()->FocusedPane();
    auto& tab = *ActiveTab(s);
    tab.current_path = L"D:\\Program Files (x86)\\Dearmo Gaming Mouse\\Dearmo F35 Gaming Mouse\\skins\\Test";
    auto entries = std::make_shared<std::vector<fs::DirEntry>>();
    for (auto name : {L"Alpha", L"aa-2026.jpg", L"Beta-aa.jpg", L"aa.txt", L"其他.jpg"}) {
        auto& e = entries->emplace_back();
        e.name = name;
        e.is_dir = entries->size() == 1;
        e.full_path = tab.current_path + L"\\" + name;
    }
    tab.SetSnapshot(entries);
    tab.loading = false;
    int failures = 0;
    const auto check = [&](bool ok, const char* name) {
        std::printf("[%s] %s\n", ok ? "PASS" : "FAIL", name);
        failures += !ok;
    };
    const auto frame = [&](bool dark, const wchar_t* output) {
        s.darkMode = dark;
        auto vm = BuildVm(s, false);
        if (ActiveTab(s)->QuickFiltering()) {
            wchar_t expected[128]{};
            swprintf_s(expected, l10n::Get(l10n::StringId::StatusItemsFormat).c_str(), vm.pane.EntryCount());
            check(vm.status.status_text == expected, "status count reflects only visible filtered items");
        }
        auto* dc = s.compositor.Dc();
        dc->BeginDraw();
        const auto theme = ui::MakeTheme(dark, s.accentColor);
        dc->Clear(theme.bg);
        s.renderer.Render(vm, {0, 0, 940, 540}, theme);
        DrawQuickFind(s, vm, theme);
        check(SUCCEEDED(dc->EndDraw()), "compositor frame");
        if (argc > 1 && output) check(s.compositor.SaveSnapshot(output), "save verification frame");
    };
    ShowWindow(s.hwnd, SW_SHOWNOACTIVATE);
    SetFocus(s.hwnd);
    const auto key = [](UINT vk) { SendMessageW(GetFocus(), WM_KEYDOWN, vk, 1); };
    const auto type = [](wchar_t ch) { SendMessageW(GetFocus(), WM_CHAR, ch, 1); };
    tab.filter_text = L".jpg";
    tab.SelectOnly(4);
    type(L'a');
    type(L'a');
    check(tab.quick_find.text == L"aa" && !tab.quick_find.filtering && tab.selected_index == 1 &&
          s.quickFind.edit && GetFocus() == s.quickFind.edit, "typing aa opens persistent editor and locates prefix");
    frame(false, L"quick-find-light.png");
    check(!s.quickFind.surfaces.empty(), "bar drawn over active list");
    key(VK_UP);
    check(tab.selected_index == 2, "up wraps to the last matching visible file");
    key(VK_TAB);
    check(tab.QuickFiltering() && QuickFindMode(s) == 1 && BuildVm(s, false).pane.EntryCount() == 2 &&
          tab.selected_index == 2 && tab.filter_text == L".jpg", "Tab preserves query, selection and Ctrl+F filter");
    frame(true, L"quick-find-dark.png");
    SendMessageW(s.quickFind.edit, WM_IME_STARTCOMPOSITION, 0, 0);
    SetWindowTextW(s.quickFind.edit, L"不存在");
    check(tab.quick_find.text == L"aa", "IME composition does not change matches");
    SendMessageW(s.quickFind.edit, WM_IME_ENDCOMPOSITION, 0, 0);
    check(tab.quick_find.text == L"不存在" && !tab.SelectedCount() &&
          !BuildVm(s, false).pane.EntryCount(), "committed text with no matches clears selection");
    frame(true, L"quick-find-empty.png");
    key(VK_RETURN);
    check(tab.QuickFiltering() && GetFocus() == s.quickFind.edit, "Enter with zero matches does not open anything");
    key(VK_ESCAPE);
    check(!tab.QuickFindActive() && tab.selected_index == 4 && GetFocus() == s.hwnd &&
          BuildVm(s, false).pane.EntryCount() == 3, "Escape restores initial selection and original filter");
    tab.filter_text.clear();
    tab.SelectAll();
    type(L'a');
    type(L'a');
    check(tab.QuickFiltering() && tab.SelectedIndices() == std::vector<int>{1, 2, 3},
          "next query uses saved mode and removes hidden selections");
    QuickFindPointer(s, WM_LBUTTONDOWN, 450, 230);
    check(GetFocus() == s.hwnd && tab.QuickFiltering(), "click hands focus to filtered list");
    type(L'-');
    check(tab.quick_find.text == L"aa-" && tab.selected_index == 1, "resume typing at the end of the query");
    SendMessageW(s.quickFind.edit, EM_SETSEL, 0, -1);
    SendMessageW(s.quickFind.edit, WM_CLEAR, 0, 0);
    check(!tab.QuickFindActive() && tab.selected_index == 1 && GetFocus() == s.hwnd,
          "clearing query closes overlay and keeps the match");
    type(L'z');
    auto reordered = std::make_shared<std::vector<fs::DirEntry>>(*entries);
    std::swap((*reordered)[1], (*reordered)[3]);
    tab.SetSnapshot(reordered);
    key(VK_ESCAPE);
    check(tab.selected_index == 3, "no-match restoration follows identity after a refresh");
    tab.SetSnapshot(entries);
    type(L'a');
    type(L'a');
    const auto saved = s.appPrefs.ToJson();
    app::AppPrefs roundtrip;
    roundtrip.persist = false;
    check(roundtrip.FromJson(saved) && roundtrip.quick_find_mode == 1 &&
          saved.find(L"\"aa\"") == std::wstring::npos, "preferences retain mode but no query");
    key(VK_TAB);
    QuickFindPointer(s, WM_LBUTTONDOWN, 450, 230);
    check(!tab.QuickFindActive(), "clicking the list dismisses locate mode");
    type(L'a');
    frame(false, nullptr);
    const auto click = [&](D2D1_RECT_F rect) {
        return QuickFindPointer(s, WM_LBUTTONDOWN, static_cast<int>((rect.left + rect.right) / 2),
                                static_cast<int>((rect.top + rect.bottom) / 2));
    };
    check(!s.quickFind.surfaces.empty() && click(s.quickFind.surfaces.front().layout.toggle) &&
          tab.QuickFiltering() && tab.quick_find.text == L"a", "filter button keeps query");
    SetFocus(s.hwnd);
    s.pane = s.window_tabs.NewTab(tab.current_path).FocusedPane();
    auto& other = *ActiveTab(s);
    other.SetSnapshot(entries);
    other.loading = false;
    type(L'b');
    check(other.QuickFiltering() && other.quick_find.text == L"b" && tab.quick_find.text == L"a",
          "different tabs keep independent queries for the same path");
    frame(false, nullptr);
    check(!s.quickFind.surfaces.empty() && click(s.quickFind.surfaces.front().layout.close) &&
          !other.QuickFindActive() && GetFocus() == s.hwnd, "close button dismisses only its own editor");
    s.window_tabs.SwitchTab(0);
    s.pane = s.window_tabs.Active()->FocusedPane();
    check(ActiveTab(s) == &tab && tab.QuickFiltering() && tab.quick_find.text == L"a",
          "returning to the first tab retains its filter");
    type(L'a');
    SetQuickFindMode(s, 2);
    check(!tab.QuickFindActive() && GetFocus() == s.hwnd, "legacy setting closes an existing quick find editor");
    tab.ClearSelection();
    type(L'a');
    type(L'a');
    check(!tab.QuickFindActive() && tab.selected_index == 1, "legacy setting still cycles repeated letters");
    const auto origin = tab.current_path;
    tab.quick_find.text = L"aa";
    tab.quick_find.path = origin;
    tab.NavigateTo(origin + L"\\Alpha");
    tab.GoBack();
    check(!tab.QuickFindActive(), "going back does not revive a previous query");
    s.settings.ResetUi();
    DestroyWindow(s.hwnd);
    s.hwnd = nullptr;
    state.reset();
    OleUninitialize();
    return failures ? 1 : 0;
}
