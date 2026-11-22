#pragma once
#include "local_api.h"
#include "app_messages.h"
#include "app_navigation.h"
#include "app_state.h"
#include "../common/current_user_security.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace keel {
struct AppState;
}

namespace keel::app {

struct LocalApiCall {
    std::wstring line;
    std::wstring answer;
    std::mutex mu;
    std::condition_variable cv;
    bool ready = false;
    bool abandoned = false;
};

inline std::atomic<HWND>& LocalApiHostWindow() {
    static std::atomic<HWND> host{nullptr};
    return host;
}

inline void SetLocalApiHost(HWND hwnd) { LocalApiHostWindow().store(hwnd); }

inline std::wstring TokenUserSid(HANDLE token) {
    if (!token) return {};
    DWORD bytes = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &bytes);
    std::vector<BYTE> user(bytes);
    if (!bytes || !GetTokenInformation(token, TokenUser, user.data(), bytes, &bytes)) return {};
    wchar_t* sid = nullptr;
    if (!ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(user.data())->User.Sid, &sid) || !sid) return {};
    const std::wstring text(sid);
    LocalFree(sid);
    return text;
}

inline bool PipeClientIsCurrentUser(HANDLE pipe) {
    if (!ImpersonateNamedPipeClient(pipe)) return false;
    HANDLE token = nullptr;
    std::wstring sid;
    if (OpenThreadToken(GetCurrentThread(), TOKEN_QUERY, TRUE, &token)) {
        sid = TokenUserSid(token);
        CloseHandle(token);
    }
    RevertToSelf();
    const std::wstring current = CurrentUserSidString();
    return !sid.empty() && !current.empty() && _wcsicmp(sid.c_str(), current.c_str()) == 0;
}

inline std::wstring WideFromUtf8(std::string_view bytes) {
    if (bytes.empty()) return {};
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(),
                                           static_cast<int>(bytes.size()), nullptr, 0);
    if (count <= 0) return {};
    std::wstring text(static_cast<size_t>(count), L'\0');
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), static_cast<int>(bytes.size()),
                             text.data(), count))
        return {};
    return text;
}

inline std::string Utf8FromWide(std::wstring_view text) {
    if (text.empty()) return {};
    const int count = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(),
                                           static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (count <= 0) return {};
    std::string bytes(static_cast<size_t>(count), '\0');
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()),
                             bytes.data(), count, nullptr, nullptr))
        return {};
    return bytes;
}

inline bool ReadPipe(HANDLE pipe, void* data, DWORD bytes) {
    DWORD got = 0;
    return ReadFile(pipe, data, bytes, &got, nullptr) && got == bytes;
}

inline bool ReadFrame(HANDLE pipe, std::string& bytes) {
    uint32_t length = 0;
    if (!ReadPipe(pipe, &length, sizeof(length)) || length > 65536) return false;
    bytes.assign(length, '\0');
    return length == 0 || ReadPipe(pipe, bytes.data(), length);
}

inline bool WriteFrame(HANDLE pipe, const std::string& bytes) {
    if (bytes.size() > 1024 * 1024) return false;
    const uint32_t length = static_cast<uint32_t>(bytes.size());
    DWORD wrote = 0;
    return WriteFile(pipe, &length, sizeof(length), &wrote, nullptr) && wrote == sizeof(length) &&
        (length == 0 || (WriteFile(pipe, bytes.data(), length, &wrote, nullptr) && wrote == length));
}

inline std::wstring AskLocalApi(const std::wstring& line) {
    const HWND host = LocalApiHostWindow().load();
    auto call = std::make_shared<LocalApiCall>();
    call->line = line;
    auto* posted = new std::shared_ptr<LocalApiCall>(call);
    if (!host || !PostMessageW(host, WM_LOCAL_API, 0, reinterpret_cast<LPARAM>(posted))) {
        delete posted;
        return L"error\tbusy";
    }
    std::unique_lock lock(call->mu);
    if (!call->cv.wait_for(lock, std::chrono::seconds(3), [&] { return call->ready; })) {
        call->abandoned = true;
        return L"error\tbusy";
    }
    return call->answer;
}

inline void LocalApiServer() {
    CurrentUserSecurityAttributes security;
    const std::wstring sid = CurrentUserSidString();
    if (!security || sid.empty()) return;
    const HANDLE pipe = CreateNamedPipeW((L"\\\\.\\pipe\\keel-local-" + sid).c_str(), PIPE_ACCESS_DUPLEX,
                                          PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | 0x8, 1, 1024 * 1024, 65536, 0,
                                          security.get());
    if (pipe == INVALID_HANDLE_VALUE) return;
    for (;;) {
        const BOOL connected = ConnectNamedPipe(pipe, nullptr);
        if (!connected && GetLastError() != ERROR_PIPE_CONNECTED) break;
        std::string request;
        std::wstring answer = L"error\trefused";
        if (PipeClientIsCurrentUser(pipe) && ReadFrame(pipe, request)) {
            const std::wstring line = WideFromUtf8(request);
            if (!line.empty()) answer = AskLocalApi(line);
        }
        WriteFrame(pipe, Utf8FromWide(answer));
        DisconnectNamedPipe(pipe);
    }
    CloseHandle(pipe);
}

inline void StartLocalApi() {
    static std::once_flag once;
    std::call_once(once, [] { std::thread(LocalApiServer).detach(); });
}

inline std::vector<LocalWindowView> CollectLocalWindows(AppState& any) {
    std::vector<LocalWindowView> windows;
    const HWND foreground = GetForegroundWindow();
    any.core.windows.ForEach([&](HWND hwnd, AppState& window) {
        LocalWindowView view;
        view.hwnd = static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(hwnd));
        view.foreground = hwnd == foreground;
        for (size_t tab_index = 0; tab_index < window.window_tabs.items.size(); ++tab_index) {
            LayoutTab& layout = *window.window_tabs.items[tab_index];
            LocalTabView tab;
            tab.index = static_cast<int>(tab_index);
            tab.active = tab_index == window.window_tabs.active;
            Pane* focused = layout.FocusedPane();
            const std::vector<Pane*> panes = layout.VisiblePanes();
            for (size_t pane_index = 0; pane_index < panes.size(); ++pane_index) {
                LocalPaneView pane;
                pane.index = static_cast<int>(pane_index);
                pane.focused = panes[pane_index] == focused;
                const Tab* folder = panes[pane_index] ? panes[pane_index]->ActiveTab() : nullptr;
                if (folder) {
                    pane.path = folder->current_path;
                    if (folder->snapshot) {
                        for (int index : folder->SelectedIndices()) {
                            if (pane.selected.size() >= 4096) break;
                            if (index < 0 || index >= static_cast<int>(folder->EntryCount())) continue;
                            pane.selected.push_back(folder->EntryAt(static_cast<size_t>(index)).name);
                        }
                    }
                }
                tab.panes.push_back(std::move(pane));
            }
            view.tabs.push_back(std::move(tab));
        }
        windows.push_back(std::move(view));
    });
    return windows;
}

inline std::wstring AnswerLocalApi(AppState& any, const std::wstring& line) {
    const LocalCommand command = ParseLocalCommand(line);
    if (command.verb == LocalVerb::Query) return FormatLocalSnapshot(CollectLocalWindows(any));
    if (command.verb == LocalVerb::Open) {
        const HWND foreground = GetForegroundWindow();
        AppState* target = any.core.windows.Lookup(foreground);
        if (!target) target = any.core.windows.MostRecent();
        if (!target) return L"error\tno-window";
        ::keel::OpenFolderTab(*target, command.path);
        return L"ok";
    }
    return L"error\trefused";
}

}  // namespace keel::app
