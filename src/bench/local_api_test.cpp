#include "../app/local_api.h"
#include "../common/current_user_security.h"
#include <cstdio>
#include <string>
#include <vector>

namespace {
int g_failed = 0;
void Check(bool ok, const char* name) {
    std::printf("%s %s\n", ok ? "[PASS]" : "[FAIL]", name);
    if (!ok) ++g_failed;
}
}

int main() {
    using keel::app::LocalVerb;
    const auto query = keel::app::ParseLocalCommand(L"query");
    Check(query.verb == LocalVerb::Query, "query reads state");
    const auto open = keel::app::ParseLocalCommand(L"open\tC:\\Work\\照片");
    Check(open.verb == LocalVerb::Open && open.path == L"C:\\Work\\照片", "open carries the folder");
    Check(keel::app::ParseLocalCommand(L"open").verb == LocalVerb::Reject, "open needs a folder");
    Check(keel::app::ParseLocalCommand(L"run\tnotepad").verb == LocalVerb::Reject, "a command is refused");
    Check(keel::app::ParseLocalCommand(L"query\textra").verb == LocalVerb::Reject, "query takes no arguments");
    Check(keel::app::ParseLocalCommand(L"open\tC:\\A\nquery").verb == LocalVerb::Reject, "a second line is refused");

    keel::app::LocalWindowView window;
    window.hwnd = 42;
    window.foreground = true;
    keel::app::LocalTabView tab;
    tab.index = 1;
    tab.active = true;
    keel::app::LocalPaneView pane;
    pane.index = 0;
    pane.focused = true;
    pane.path = L"C:\\Work";
    pane.selected = {L"a.txt"};
    tab.panes.push_back(pane);
    window.tabs.push_back(tab);
    const std::wstring text = keel::app::FormatLocalSnapshot({window});
    Check(text.find(L"window\t42\t1\n") != std::wstring::npos, "the snapshot names the window");
    Check(text.find(L"tab\t1\t1\n") != std::wstring::npos, "the snapshot names the tab");
    Check(text.find(L"pane\t0\t1\tC:\\Work\n") != std::wstring::npos, "the snapshot names the pane path");
    Check(text.find(L"selected\ta.txt\n") != std::wstring::npos, "the snapshot names the selection");

    keel::CurrentUserSecurityAttributes security;
    Check(static_cast<bool>(security), "the pipe is limited to the current user");
    const std::wstring name = L"\\\\.\\pipe\\keel-local-test-" + std::to_wstring(GetCurrentProcessId());
    const HANDLE pipe = CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX, PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | 0x8,
                                          1, 1024, 1024, 0, security.get());
    Check(pipe != INVALID_HANDLE_VALUE, "the current user can create the pipe");
    const HANDLE client = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    Check(client != INVALID_HANDLE_VALUE, "the current user can connect");
    if (client != INVALID_HANDLE_VALUE) CloseHandle(client);
    if (pipe != INVALID_HANDLE_VALUE) CloseHandle(pipe);
    if (!g_failed) std::printf("ALL PASS\n");
    return g_failed ? 1 : 0;
}
