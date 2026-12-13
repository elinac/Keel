// TEMPORARY dual-monitor minimize/restore probe. Grep [DEBUG-m7r2] to remove.
#pragma once

#include <dwmapi.h>
#include <shlobj.h>
#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>

namespace keel::debug_m7r2 {
inline constexpr const char* kTag = "[DEBUG-m7r2]";

inline void Append(const char* line) noexcept {
    try {
        static std::mutex mutex;
        std::lock_guard lock(mutex);
        PWSTR local = nullptr;
        if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local)) || !local) return;
        const std::wstring directory = std::wstring(local) + L"\\Keel";
        CoTaskMemFree(local);
        CreateDirectoryW(directory.c_str(), nullptr);
        const std::wstring path = directory + L"\\keel_debug_m7r2.log";
        FILE* file = nullptr;
        if (_wfopen_s(&file, path.c_str(), L"a, ccs=UTF-8") != 0 || !file) return;
        SYSTEMTIME st{};
        GetLocalTime(&st);
        fwprintf(file, L"%04u-%02u-%02uT%02u:%02u:%02u.%03u %hs\n",
                 st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, line);
        fclose(file);
        OutputDebugStringA(line);
        OutputDebugStringA("\n");
    } catch (...) {
    }
}

inline void Window(const char* event, HWND hwnd, uint64_t extra = 0, uint64_t extra2 = 0) noexcept {
    char line[512]{};
    if (!hwnd) {
        snprintf(line, sizeof(line), "%s %s hwnd=0 extra=%llu extra2=%llu", kTag, event,
                 static_cast<unsigned long long>(extra), static_cast<unsigned long long>(extra2));
        Append(line);
        return;
    }
    RECT wr{}, cr{};
    WINDOWPLACEMENT wp{sizeof(wp)};
    GetWindowRect(hwnd, &wr);
    GetClientRect(hwnd, &cr);
    GetWindowPlacement(hwnd, &wp);
    DWORD cloaked = 0;
    DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
    const HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(mon, &mi);
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    snprintf(line, sizeof(line),
             "%s %s hwnd=%p pid=%u vis=%d iconic=%d zoomed=%d cloak=%lu fg=%d "
             "rect=(%ld,%ld)-(%ld,%ld) client=%ldx%ld showCmd=%d "
             "normal=(%ld,%ld)-(%ld,%ld) monWork=(%ld,%ld)-(%ld,%ld) extra=%llu extra2=%llu",
             kTag, event, static_cast<void*>(hwnd), pid,
             IsWindowVisible(hwnd) ? 1 : 0, IsIconic(hwnd) ? 1 : 0, IsZoomed(hwnd) ? 1 : 0,
             cloaked, GetForegroundWindow() == hwnd ? 1 : 0,
             wr.left, wr.top, wr.right, wr.bottom,
             cr.right - cr.left, cr.bottom - cr.top, wp.showCmd,
             wp.rcNormalPosition.left, wp.rcNormalPosition.top,
             wp.rcNormalPosition.right, wp.rcNormalPosition.bottom,
             mi.rcWork.left, mi.rcWork.top, mi.rcWork.right, mi.rcWork.bottom,
             static_cast<unsigned long long>(extra), static_cast<unsigned long long>(extra2));
    Append(line);
}

inline void Hr(const char* event, HWND hwnd, HRESULT hr) noexcept {
    Window(event, hwnd, static_cast<uint64_t>(static_cast<uint32_t>(hr)), 0);
}
}  // namespace keel::debug_m7r2
