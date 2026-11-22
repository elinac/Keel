#pragma once
#include <shlobj.h>
#include <objidl.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

namespace keel::ui {

// A drag that carries file bytes (Outlook, a browser, an archive) instead of
// a path. Names stay inside the folder we create for them.
inline bool VirtualRelativePath(std::wstring_view raw, std::wstring& relative) {
    std::wstring name(raw);
    for (wchar_t& ch : name) if (ch == L'/') ch = L'\\';
    while (!name.empty() && name.back() == L'\\') name.pop_back();
    if (name.empty() || name.starts_with(L"\\\\") || (name.size() >= 2 && name[1] == L':')) return false;
    std::wstring out;
    size_t start = 0;
    while (start <= name.size()) {
        const size_t slash = name.find(L'\\', start);
        const std::wstring segment = name.substr(start, slash == std::wstring::npos ? std::wstring::npos : slash - start);
        if (segment.empty() || segment == L"." || segment == L".." || segment.find(L':') != std::wstring::npos)
            return false;
        if (!out.empty()) out.push_back(L'\\');
        out += segment;
        if (out.size() > 240) return false;
        if (slash == std::wstring::npos) break;
        start = slash + 1;
    }
    if (out.empty()) return false;
    relative = std::move(out);
    return true;
}

struct VirtualItem {
    std::wstring relative;
    bool directory = false;
};

// FILEGROUPDESCRIPTORW bytes. One unsafe name refuses the whole descriptor.
inline std::vector<VirtualItem> VirtualDescriptorItems(const void* bytes, size_t size) {
    if (!bytes || size < sizeof(UINT)) return {};
    UINT count = 0;
    memcpy(&count, bytes, sizeof(count));
    if (count == 0 || count > 10000) return {};
    const size_t need = sizeof(UINT) + static_cast<size_t>(count) * sizeof(FILEDESCRIPTORW);
    if (size < need) return {};
    const auto* items = reinterpret_cast<const FILEDESCRIPTORW*>(static_cast<const BYTE*>(bytes) + sizeof(UINT));
    std::vector<VirtualItem> parsed;
    parsed.reserve(count);
    for (UINT i = 0; i < count; ++i) {
        const size_t length = wcsnlen(items[i].cFileName, MAX_PATH);
        VirtualItem item;
        if (!VirtualRelativePath(std::wstring_view(items[i].cFileName, length), item.relative)) return {};
        item.directory = (items[i].dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        parsed.push_back(std::move(item));
    }
    return parsed;
}

inline std::vector<std::wstring> VirtualDescriptorNames(const void* bytes, size_t size) {
    std::vector<std::wstring> names;
    for (const VirtualItem& item : VirtualDescriptorItems(bytes, size)) names.push_back(item.relative);
    return names;
}

inline std::vector<std::wstring> VirtualDragPlaceholders(const std::vector<std::wstring>& names) {
    std::vector<std::wstring> placeholders;
    placeholders.reserve(names.size());
    for (const std::wstring& name : names)
        placeholders.push_back(L"C:\\KeelVirtualPending\\" + name);
    return placeholders;
}

inline void RemoveVirtualTree(const std::wstring& directory) {
    if (directory.empty()) return;
    const std::wstring pattern = directory + L"\\*";
    WIN32_FIND_DATAW data{};
    const HANDLE find = FindFirstFileW(pattern.c_str(), &data);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            if (data.cFileName[0] == L'.' &&
                (data.cFileName[1] == 0 || (data.cFileName[1] == L'.' && data.cFileName[2] == 0)))
                continue;
            const std::wstring child = directory + L"\\" + data.cFileName;
            if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) RemoveVirtualTree(child);
            else DeleteFileW(child.c_str());
        } while (FindNextFileW(find, &data));
        FindClose(find);
    }
    RemoveDirectoryW(directory.c_str());
}

inline bool EnsureVirtualDirectory(const std::wstring& directory) {
    if (CreateDirectoryW(directory.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS) return true;
    const size_t slash = directory.find_last_of(L'\\');
    if (slash == std::wstring::npos || slash < 3) return false;
    return EnsureVirtualDirectory(directory.substr(0, slash)) &&
        (CreateDirectoryW(directory.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS);
}

struct VirtualMaterialized {
    std::wstring stage;
    std::vector<std::wstring> sources;
};

// Writes the descriptor's streams under `stage_root` and returns the
// top-level items a copy should take. Failure leaves nothing behind.
inline bool MaterializeVirtualDrop(IDataObject* object, const std::wstring& stage_root,
                                    VirtualMaterialized& out, DWORD* error) {
    out = {};
    const auto fail = [&](DWORD code) {
        if (!out.stage.empty()) RemoveVirtualTree(out.stage);
        out = {};
        if (error) *error = code;
        return false;
    };
    if (!object || stage_root.empty()) return fail(ERROR_INVALID_PARAMETER);
    const CLIPFORMAT descriptor_format = static_cast<CLIPFORMAT>(RegisterClipboardFormatW(CFSTR_FILEDESCRIPTORW));
    const CLIPFORMAT contents_format = static_cast<CLIPFORMAT>(RegisterClipboardFormatW(CFSTR_FILECONTENTS));
    FORMATETC descriptor_fmt{descriptor_format, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    STGMEDIUM descriptor{};
    if (FAILED(object->GetData(&descriptor_fmt, &descriptor)) || !descriptor.hGlobal) return fail(ERROR_INVALID_DATA);
    const void* bytes = GlobalLock(descriptor.hGlobal);
    const std::vector<VirtualItem> items = bytes
        ? VirtualDescriptorItems(bytes, GlobalSize(descriptor.hGlobal)) : std::vector<VirtualItem>{};
    if (bytes) GlobalUnlock(descriptor.hGlobal);
    ReleaseStgMedium(&descriptor);
    if (items.empty()) return fail(ERROR_INVALID_DATA);
    static unsigned counter = 0;
    out.stage = stage_root + L"\\" + std::to_wstring(GetCurrentProcessId()) + L"-v-" +
        std::to_wstring(++counter) + L"-" + std::to_wstring(GetTickCount64());
    if (!EnsureVirtualDirectory(out.stage)) return fail(GetLastError());
    for (UINT index = 0; index < items.size(); ++index) {
        const std::wstring path = out.stage + L"\\" + items[index].relative;
        const size_t slash = path.find_last_of(L'\\');
        if (slash == std::wstring::npos || !EnsureVirtualDirectory(path.substr(0, slash))) return fail(GetLastError());
        if (items[index].directory) {
            if (!EnsureVirtualDirectory(path)) return fail(GetLastError());
            continue;
        }
        FORMATETC contents{contents_format, nullptr, DVASPECT_CONTENT, static_cast<LONG>(index),
                           TYMED_ISTREAM | TYMED_HGLOBAL};
        STGMEDIUM medium{};
        if (FAILED(object->GetData(&contents, &medium))) return fail(ERROR_INVALID_DATA);
        bool wrote = false;
        if (medium.tymed == TYMED_ISTREAM && medium.pstm) {
            const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file == INVALID_HANDLE_VALUE) {
                ReleaseStgMedium(&medium);
                return fail(GetLastError());
            }
            wrote = true;
            BYTE buffer[64 * 1024];
            for (;;) {
                ULONG got = 0;
                const HRESULT read = medium.pstm->Read(buffer, sizeof(buffer), &got);
                if (FAILED(read)) { wrote = false; break; }
                DWORD stored = 0;
                if (got && !WriteFile(file, buffer, got, &stored, nullptr)) { wrote = false; break; }
                if (read == S_FALSE || got == 0) break;
            }
            CloseHandle(file);
        } else if (medium.tymed == TYMED_HGLOBAL && medium.hGlobal) {
            const void* data = GlobalLock(medium.hGlobal);
            const SIZE_T bytes_available = data ? GlobalSize(medium.hGlobal) : 0;
            const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
            DWORD stored = 0;
            wrote = data && file != INVALID_HANDLE_VALUE &&
                (bytes_available == 0 || (WriteFile(file, data, static_cast<DWORD>(bytes_available), &stored, nullptr) &&
                                          stored == bytes_available));
            if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
            if (data) GlobalUnlock(medium.hGlobal);
        }
        ReleaseStgMedium(&medium);
        if (!wrote) return fail(ERROR_WRITE_FAULT);
    }
    for (const VirtualItem& item : items) {
        const std::wstring& name = item.relative;
        const std::wstring top = name.substr(0, name.find(L'\\'));
        const std::wstring source = out.stage + L"\\" + top;
        if (std::find(out.sources.begin(), out.sources.end(), source) == out.sources.end())
            out.sources.push_back(source);
    }
    if (error) *error = ERROR_SUCCESS;
    return !out.sources.empty();
}

}  // namespace keel::ui
