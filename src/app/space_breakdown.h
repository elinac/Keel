#pragma once
#include "../fs/device_path.h"
#include "../fs/drive_kind.h"
#include "../fs/fs_enum.h"
#include "../fs/fs_recycle.h"
#include "../fs/ftp_path.h"
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <optional>
#include <string>
#include <thread>
#include <vector>
#include "app_messages.h"
#include <windows.h>

namespace keel {

struct SpaceFacts {
    bool empty = false;
    bool searching = false;
    bool ftp = false;
    bool device = false;
    bool recycle = false;
    bool virtual_place = false;
    bool unc = false;
    bool remote_like = false;
    bool drive_letter = false;
    UINT drive_type = DRIVE_UNKNOWN;
};

// Local disks and UNC folders only. Search, This PC, the Recycle Bin and FTP are not.
inline bool SpaceBreakdownAllowed(const SpaceFacts& facts) {
    if (facts.empty || facts.searching || facts.ftp || facts.device || facts.recycle || facts.virtual_place)
        return false;
    if (facts.unc) return true;
    if (!facts.drive_letter || facts.remote_like) return false;
    return facts.drive_type == DRIVE_FIXED || facts.drive_type == DRIVE_REMOVABLE;
}

inline bool PathHasRecycleBin(std::wstring path) {
    for (wchar_t& ch : path) ch = static_cast<wchar_t>(towlower(ch));
    return path.find(L"\\$recycle.bin\\") != std::wstring::npos || path.ends_with(L"\\$recycle.bin") ||
        path == L"keel:recycle";
}

inline SpaceFacts SpaceFactsFor(const std::wstring& path, bool searching) {
    SpaceFacts facts;
    facts.empty = path.empty();
    facts.searching = searching;
    facts.ftp = fs::IsFtpPath(path);
    facts.device = !path.empty() && fs::IsDevicePath(path);
    facts.recycle = fs::IsRecycleViewPath(path) || PathHasRecycleBin(path);
    facts.virtual_place = fs::IsVirtualPath(path);
    const bool extended_unc = path.starts_with(L"\\\\?\\UNC\\");
    facts.unc = extended_unc || (path.starts_with(L"\\\\") && !path.starts_with(L"\\\\?\\"));
    facts.remote_like = !path.empty() && fs::IsRemoteLikeDrive(path);
    facts.drive_letter = path.size() >= 2 && path[1] == L':';
    if (facts.drive_letter) {
        const wchar_t root[4] = {path[0], L':', L'\\', 0};
        facts.drive_type = GetDriveTypeW(root);
    }
    return facts;
}

struct SpaceChild {
    std::wstring name;
    uint64_t bytes = 0;
    bool unknown = false;
};

inline std::wstring ExtendedSpacePath(const std::wstring& path) {
    if (path.starts_with(L"\\\\?\\")) return path;
    if (path.starts_with(L"\\\\")) return L"\\\\?\\UNC\\" + path.substr(2);
    return L"\\\\?\\" + path;
}

// Directory listings only. A child that cannot be read is unknown and is not counted as zero.
inline std::optional<uint64_t> ListedChildBytes(const std::wstring& path, bool directory) {
    if (!directory) {
        WIN32_FILE_ATTRIBUTE_DATA info{};
        if (!GetFileAttributesExW(ExtendedSpacePath(path).c_str(), GetFileExInfoStandard, &info))
            return std::nullopt;
        return (static_cast<uint64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
    }
    uint64_t total = 0;
    std::vector<std::wstring> pending{path};
    while (!pending.empty()) {
        const std::wstring current = std::move(pending.back());
        pending.pop_back();
        WIN32_FIND_DATAW data{};
        const HANDLE find = FindFirstFileExW(ExtendedSpacePath(current + L"\\*").c_str(), FindExInfoBasic, &data,
                                              FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (find == INVALID_HANDLE_VALUE) return std::nullopt;
        do {
            const wchar_t* name = data.cFileName;
            if (name[0] == L'.' && (name[1] == 0 || (name[1] == L'.' && name[2] == 0))) continue;
            if (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
            if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
                pending.push_back(current + L"\\" + name);
            else
                total += (static_cast<uint64_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
        } while (FindNextFileW(find, &data));
        FindClose(find);
    }
    return total;
}

inline std::vector<SpaceChild> MeasureImmediateChildren(const std::wstring& root) {
    std::vector<SpaceChild> children;
    WIN32_FIND_DATAW data{};
    const HANDLE find = FindFirstFileExW(ExtendedSpacePath(root + L"\\*").c_str(), FindExInfoBasic, &data,
                                          FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (find == INVALID_HANDLE_VALUE) return children;
    do {
        const wchar_t* name = data.cFileName;
        if (name[0] == L'.' && (name[1] == 0 || (name[1] == L'.' && name[2] == 0))) continue;
        SpaceChild child;
        child.name = name;
        const bool directory = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
            child.unknown = true;
        } else if (const auto bytes = ListedChildBytes(root + L"\\" + name, directory)) {
            child.bytes = *bytes;
        } else {
            child.unknown = true;
        }
        children.push_back(std::move(child));
    } while (FindNextFileW(find, &data));
    FindClose(find);
    std::sort(children.begin(), children.end(), [](const SpaceChild& a, const SpaceChild& b) {
        if (a.unknown != b.unknown) return !a.unknown;
        if (a.bytes != b.bytes) return a.bytes > b.bytes;
        return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
    });
    return children;
}

struct SpaceReport {
    std::wstring title;
    std::vector<std::wstring> lines;
};

inline std::wstring FormatSpaceBytes(uint64_t bytes) {
    const wchar_t* units[] = {L"B", L"KB", L"MB", L"GB", L"TB"};
    double value = static_cast<double>(bytes);
    int unit = 0;
    while (value >= 1024.0 && unit < 4) {
        value /= 1024.0;
        ++unit;
    }
    wchar_t buffer[32]{};
    if (unit == 0) swprintf_s(buffer, L"%llu %s", static_cast<unsigned long long>(bytes), units[0]);
    else swprintf_s(buffer, L"%.1f %s", value, units[unit]);
    return buffer;
}

inline std::vector<std::wstring> FormatSpaceLines(const std::vector<SpaceChild>& children, const wchar_t* unknown) {
    uint64_t known = 0;
    for (const SpaceChild& child : children)
        if (!child.unknown) known += child.bytes;
    std::vector<std::wstring> lines;
    for (const SpaceChild& child : children) {
        if (child.unknown) {
            lines.push_back(child.name + L"    " + unknown);
            continue;
        }
        const int percent = known == 0 ? 0 : static_cast<int>((child.bytes * 100 + known / 2) / known);
        lines.push_back(child.name + L"    " + FormatSpaceBytes(child.bytes) + L"    " + std::to_wstring(percent) + L"%");
    }
    return lines;
}

inline void ShowSpaceBreakdownWindow(HWND owner, SpaceReport* report) {
    if (!report) return;
    struct Holder {
        SpaceReport* report = nullptr;
        HWND list = nullptr;
    };
    static bool registered = false;
    if (!registered) {
        WNDCLASSW window{};
        window.lpfnWndProc = [](HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) -> LRESULT {
            if (message == WM_NCCREATE) {
                const auto* created = reinterpret_cast<CREATESTRUCTW*>(lparam);
                auto* holder = static_cast<Holder*>(created->lpCreateParams);
                SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(holder));
                return DefWindowProcW(hwnd, message, wparam, lparam);
            }
            auto* holder = reinterpret_cast<Holder*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            if (message == WM_CREATE && holder && holder->report) {
                holder->list = CreateWindowExW(0, L"LISTBOX", L"",
                    WS_CHILD | WS_VISIBLE | WS_VSCROLL | LBS_NOINTEGRALHEIGHT | LBS_NOTIFY,
                    0, 0, 100, 100, hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
                for (const std::wstring& line : holder->report->lines)
                    SendMessageW(holder->list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(line.c_str()));
                return 0;
            }
            if (message == WM_SIZE && holder && holder->list) {
                RECT rect{};
                GetClientRect(hwnd, &rect);
                MoveWindow(holder->list, 0, 0, rect.right, rect.bottom, TRUE);
                return 0;
            }
            if (message == WM_DESTROY && holder) {
                delete holder->report;
                delete holder;
                SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
                return 0;
            }
            return DefWindowProcW(hwnd, message, wparam, lparam);
        };
        window.hInstance = GetModuleHandleW(nullptr);
        window.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        window.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
        window.lpszClassName = L"KeelSpaceBreakdown";
        registered = RegisterClassW(&window) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS;
    }
    auto* holder = new Holder{report, nullptr};
    const HWND window = CreateWindowExW(WS_EX_TOOLWINDOW, L"KeelSpaceBreakdown", report->title.c_str(),
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME, CW_USEDEFAULT, CW_USEDEFAULT, 420, 360,
        owner, nullptr, GetModuleHandleW(nullptr), holder);
    if (!window) {
        delete report;
        delete holder;
        return;
    }
    ShowWindow(window, SW_SHOWNORMAL);
}

inline void StartSpaceBreakdown(HWND hwnd, std::wstring root, std::wstring title, std::wstring unknown) {
    static std::atomic<uint64_t> generation{0};
    const uint64_t ticket = generation.fetch_add(1) + 1;
    std::thread([hwnd, root = std::move(root), title = std::move(title), unknown = std::move(unknown), ticket] {
        const std::vector<SpaceChild> children = MeasureImmediateChildren(root);
        if (ticket != generation.load()) return;
        auto* report = new SpaceReport{title, FormatSpaceLines(children, unknown.c_str())};
        if (!hwnd || !PostMessageW(hwnd, WM_SPACE_BREAKDOWN, 0, reinterpret_cast<LPARAM>(report))) delete report;
    }).detach();
}

}  // namespace keel
