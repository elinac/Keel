#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace keel::app {

// The local API accepts two requests and nothing else.
enum class LocalVerb { Query, Open, Reject };

struct LocalCommand {
    LocalVerb verb = LocalVerb::Reject;
    std::wstring path;
};

inline LocalCommand ParseLocalCommand(std::wstring_view line) {
    while (!line.empty() && (line.back() == L'\r' || line.back() == L'\n')) line.remove_suffix(1);
    LocalCommand command;
    if (line == L"query") {
        command.verb = LocalVerb::Query;
        return command;
    }
    constexpr std::wstring_view prefix = L"open\t";
    if (line.starts_with(prefix)) {
        const std::wstring_view path = line.substr(prefix.size());
        if (!path.empty() && path.find(L'\n') == std::wstring_view::npos &&
            path.find(L'\r') == std::wstring_view::npos && path.find(L'\0') == std::wstring_view::npos) {
            command.verb = LocalVerb::Open;
            command.path.assign(path);
        }
    }
    return command;
}

struct LocalPaneView {
    int index = 0;
    bool focused = false;
    std::wstring path;
    std::vector<std::wstring> selected;
};
struct LocalTabView {
    int index = 0;
    bool active = false;
    std::vector<LocalPaneView> panes;
};
struct LocalWindowView {
    unsigned long long hwnd = 0;
    bool foreground = false;
    std::vector<LocalTabView> tabs;
};

// One text snapshot. Records are lines; fields are separated by tabs.
inline std::wstring FormatLocalSnapshot(const std::vector<LocalWindowView>& windows) {
    std::wstring text;
    for (const LocalWindowView& window : windows) {
        text += L"window\t" + std::to_wstring(window.hwnd) + L"\t" + (window.foreground ? L"1" : L"0") + L"\n";
        for (const LocalTabView& tab : window.tabs) {
            text += L"tab\t" + std::to_wstring(tab.index) + L"\t" + (tab.active ? L"1" : L"0") + L"\n";
            for (const LocalPaneView& pane : tab.panes) {
                text += L"pane\t" + std::to_wstring(pane.index) + L"\t" + (pane.focused ? L"1" : L"0") +
                    L"\t" + pane.path + L"\n";
                for (const std::wstring& name : pane.selected)
                    text += L"selected\t" + name + L"\n";
            }
        }
    }
    return text;
}

}  // namespace keel::app
