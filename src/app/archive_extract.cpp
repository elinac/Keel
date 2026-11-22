#include "archive_extract.h"

#include "../common/zip_catalog.h"

#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <cstring>
#include <cstdlib>
#include <cwctype>
#include <string>
#include <type_traits>
#include <vector>

namespace keel::app {
thread_local uint64_t t_total = 0;
thread_local uint64_t t_done = 0;
thread_local bool t_data = false;
namespace {

constexpr int kArchiveOk = 0;
constexpr int kArchiveEof = 1;
constexpr unsigned kIfReg = 0100000;
constexpr unsigned kIfDir = 0040000;
constexpr unsigned kIfLnk = 0120000;
constexpr unsigned kIfFifo = 0010000;
constexpr unsigned kIfChr = 0020000;
constexpr unsigned kIfBlk = 0060000;
constexpr unsigned kIfSock = 0140000;
constexpr unsigned kIfMask = 0170000;
constexpr int kFormatTar = 0x30000;
constexpr int kFormat7z = 0xE0000;
constexpr int kFormatMask = 0xff0000;

struct LaArchive;
struct LaEntry;

struct ReadApi {
    HMODULE module = nullptr;
    LaArchive* (*read_new)() = nullptr;
    int (*support_filter_all)(LaArchive*) = nullptr;
    int (*support_filter_gzip)(LaArchive*) = nullptr;
    int (*support_format_zip)(LaArchive*) = nullptr;
    int (*support_format_tar)(LaArchive*) = nullptr;
    int (*support_format_7zip)(LaArchive*) = nullptr;
    int (*support_format_raw)(LaArchive*) = nullptr;
    int (*format)(LaArchive*) = nullptr;
    const char* (*format_name)(LaArchive*) = nullptr;
    int (*open_filename_w)(LaArchive*, const wchar_t*, size_t) = nullptr;
    int (*next_header)(LaArchive*, LaEntry**) = nullptr;
    intptr_t (*read_data)(LaArchive*, void*, size_t) = nullptr;
    int64_t (*filter_bytes)(LaArchive*, int) = nullptr;
    int (*read_free)(LaArchive*) = nullptr;
    const wchar_t* (*pathname_w)(LaEntry*) = nullptr;
    int64_t (*entry_size)(LaEntry*) = nullptr;
    int (*size_is_set)(LaEntry*) = nullptr;
    int64_t (*entry_mtime)(LaEntry*) = nullptr;
    unsigned (*filetype)(LaEntry*) = nullptr;
    int (*is_encrypted)(LaEntry*) = nullptr;
    const wchar_t* (*hardlink_w)(LaEntry*) = nullptr;
    const char* (*hardlink)(LaEntry*) = nullptr;
    bool zip = false;
    bool tar = false;
    bool seven = false;
    bool raw = false;
    bool gzip = false;
    bool hardlink_ready = false;

    ReadApi() {
        module = LoadLibraryExW(L"archiveint.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!module) return;
        auto load = [&](auto& fn, const char* name) {
            fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(GetProcAddress(module, name));
            return fn != nullptr;
        };
        const bool common = load(read_new, "archive_read_new") &&
            load(open_filename_w, "archive_read_open_filename_w") &&
            load(next_header, "archive_read_next_header") &&
            load(read_data, "archive_read_data") &&
            load(read_free, "archive_read_free") &&
            load(pathname_w, "archive_entry_pathname_w") &&
            load(entry_size, "archive_entry_size") &&
            load(size_is_set, "archive_entry_size_is_set") &&
            load(entry_mtime, "archive_entry_mtime") &&
            load(filetype, "archive_entry_filetype") &&
            load(is_encrypted, "archive_entry_is_encrypted") &&
            load(format, "archive_format");
        load(format_name, "archive_format_name");
        load(filter_bytes, "archive_filter_bytes");
        load(support_filter_all, "archive_read_support_filter_all");
        zip = common && load(support_format_zip, "archive_read_support_format_zip");
        tar = common && load(support_format_tar, "archive_read_support_format_tar");
        seven = common && load(support_format_7zip, "archive_read_support_format_7zip");
        raw = common && load(support_format_raw, "archive_read_support_format_raw");
        gzip = load(support_filter_gzip, "archive_read_support_filter_gzip");
        hardlink_ready = load(hardlink_w, "archive_entry_hardlink_w") || load(hardlink, "archive_entry_hardlink");
    }
};

const ReadApi& Api() {
    static const ReadApi api;
    return api;
}

bool Cancelled(const std::atomic<bool>* cancel) { return cancel && cancel->load(); }

thread_local const std::function<void()>* t_busy = nullptr;
thread_local ULONGLONG t_busy_at = 0;
thread_local ULONGLONG t_busy_last = 0;
thread_local bool t_busy_sent = false;

void NoteBusy() {
    if (!t_busy || !*t_busy) return;
    const ULONGLONG now = GetTickCount64();
    if (!t_busy_sent) {
        if (now - t_busy_at < 400) return;
        t_busy_sent = true;
    } else if (now - t_busy_last < 2000) {
        return;
    }
    t_busy_last = now;
    (*t_busy)();
}

std::wstring FullPath(const std::wstring& path) {
    const DWORD need = GetFullPathNameW(path.c_str(), 0, nullptr, nullptr);
    if (!need) return {};
    std::wstring out(need, L'\0');
    const DWORD got = GetFullPathNameW(path.c_str(), need, out.data(), nullptr);
    if (!got || got >= need) return {};
    out.resize(got);
    while (out.size() > 3 && (out.back() == L'\\' || out.back() == L'/')) out.pop_back();
    return out;
}

bool SamePath(const std::wstring& a, const std::wstring& b) {
    const std::wstring fa = FullPath(a), fb = FullPath(b);
    if (!fa.empty() && !fb.empty()) return _wcsicmp(fa.c_str(), fb.c_str()) == 0;
    return _wcsicmp(a.c_str(), b.c_str()) == 0;
}

bool InsideWork(const std::wstring& work, const std::wstring& candidate) {
    const std::wstring root = FullPath(work);
    const std::wstring full = FullPath(candidate);
    if (root.empty() || full.empty()) return false;
    if (_wcsicmp(root.c_str(), full.c_str()) == 0) return true;
    if (full.size() <= root.size()) return false;
    if (_wcsnicmp(full.c_str(), root.c_str(), root.size()) != 0) return false;
    return full[root.size()] == L'\\';
}

bool SameName(const std::wstring& a, const std::wstring& b) {
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}

bool Collides(const std::vector<std::wstring>& have, const std::wstring& name) {
    for (const auto& item : have) if (SameName(item, name)) return true;
    return false;
}

bool CreatedName(const std::wstring& path, const std::wstring& segment) {
    WIN32_FIND_DATAW data{};
    const HANDLE found = FindFirstFileW(path.c_str(), &data);
    if (found == INVALID_HANDLE_VALUE) return false;
    FindClose(found);
    return SameName(data.cFileName, segment);
}

bool ReservedDevice(std::wstring name) {
    while (!name.empty() && (name.back() == L' ' || name.back() == L'.')) name.pop_back();
    if (name.empty()) return true;
    for (wchar_t& c : name) c = static_cast<wchar_t>(towupper(c));
    if (name == L"CON" || name == L"PRN" || name == L"AUX" || name == L"NUL") return true;
    if (name.size() == 4 && (name.rfind(L"COM", 0) == 0 || name.rfind(L"LPT", 0) == 0) &&
        name[3] >= L'1' && name[3] <= L'9') return true;
    return false;
}

bool SegmentOk(const std::wstring& segment) {
    if (segment.empty() || segment == L"." || segment == L"..") return false;
    if (ReservedDevice(segment)) return false;
    for (wchar_t c : segment) {
        if (c < 32 || c == L'<' || c == L'>' || c == L':' || c == L'"' || c == L'|' || c == L'?' || c == L'*')
            return false;
    }
    if (segment.back() == L' ' || segment.back() == L'.') return false;
    return true;
}

bool SplitEntry(const std::wstring& name, std::vector<std::wstring>& parts) {
    parts.clear();
    if (name.empty()) return false;
    if (name[0] == L'/' || name[0] == L'\\' || name[0] == L':') return false;
    if (name.size() >= 2 && name[1] == L':') return false;
    if (name.rfind(L"\\\\", 0) == 0 || name.rfind(L"//", 0) == 0) return false;
    std::wstring current;
    for (wchar_t c : name) {
        if (c == L'/' || c == L'\\') {
            if (!SegmentOk(current)) return false;
            parts.push_back(current);
            current.clear();
        } else {
            current.push_back(c);
        }
    }
    if (!current.empty()) {
        if (!SegmentOk(current)) return false;
        parts.push_back(current);
    }
    return !parts.empty();
}

std::wstring JoinUnder(const std::wstring& work, const std::vector<std::wstring>& parts) {
    std::wstring path = work;
    for (const auto& part : parts) {
        path += L'\\';
        path += part;
    }
    if (!InsideWork(work, path)) return {};
    return path;
}

bool DeleteTree(const std::wstring& work, const std::wstring& dir) {
    if (!InsideWork(work, dir)) return false;
    const std::wstring pattern = dir + L"\\*";
    WIN32_FIND_DATAW data{};
    const HANDLE found = FindFirstFileW(pattern.c_str(), &data);
    if (found != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(data.cFileName, L".") == 0 || wcscmp(data.cFileName, L"..") == 0) continue;
            const std::wstring child = dir + L'\\' + data.cFileName;
            if (!InsideWork(work, child)) { FindClose(found); return false; }
            const bool directory = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            const bool link = (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
            if (directory && !link) {
                if (!DeleteTree(work, child)) { FindClose(found); return false; }
            } else {
                SetFileAttributesW(child.c_str(), FILE_ATTRIBUTE_NORMAL);
                if (directory) { if (!RemoveDirectoryW(child.c_str())) { FindClose(found); return false; } }
                else if (!DeleteFileW(child.c_str())) { FindClose(found); return false; }
            }
        } while (FindNextFileW(found, &data));
        FindClose(found);
    }
    SetFileAttributesW(dir.c_str(), FILE_ATTRIBUTE_NORMAL);
    return RemoveDirectoryW(dir.c_str()) != FALSE;
}

std::wstring MakeWork(const std::wstring& dest) {
    for (int attempt = 0; attempt < 8; ++attempt) {
        unsigned char bytes[16]{};
        if (BCryptGenRandom(nullptr, bytes, sizeof(bytes), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) return {};
        wchar_t hex[33]{};
        for (int i = 0; i < 16; ++i) swprintf(hex + i * 2, 3, L"%02x", bytes[i]);
        const std::wstring path = dest + L"\\." + hex + L".keel-extract";
        if (CreateDirectoryW(path.c_str(), nullptr)) {
            SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM);
            return path;
        }
    }
    return {};
}

bool NameFree(const std::wstring& path) {
    const DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES) return false;
    const DWORD err = GetLastError();
    return err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND;
}

std::wstring PickFinal(const std::wstring& dest, const std::wstring& stem) {
    if (stem.empty() || ReservedDevice(stem)) return {};
    for (int n = 0; n < 999; ++n) {
        std::wstring name = stem;
        if (n > 0) name += L" (" + std::to_wstring(n + 1) + L")";
        const std::wstring path = dest + L'\\' + name;
        if (NameFree(path)) return path;
    }
    return {};
}

FILETIME FromSystem(const SYSTEMTIME& local_time) {
    FILETIME local{}, utc{};
    if (!SystemTimeToFileTime(&local_time, &local)) return {};
    if (!LocalFileTimeToFileTime(&local, &utc)) return {};
    return utc;
}

FILETIME FromUnix(int64_t mtime) {
    if (mtime <= 0) return {};
    ULARGE_INTEGER t{};
    t.QuadPart = static_cast<ULONGLONG>(mtime) * 10000000ull + 116444736000000000ull;
    return FILETIME{t.LowPart, t.HighPart};
}

bool Stamp(const std::wstring& path, const FILETIME& time, bool directory) {
    if (time.dwLowDateTime == 0 && time.dwHighDateTime == 0) return true;
    const DWORD flags = directory ? FILE_FLAG_BACKUP_SEMANTICS : 0;
    const HANDLE handle = CreateFileW(path.c_str(), FILE_WRITE_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, flags, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return false;
    const BOOL ok = SetFileTime(handle, nullptr, nullptr, &time);
    CloseHandle(handle);
    return ok != FALSE;
}

struct DirStamp { std::wstring path; FILETIME time; };

ExtractResult Fail(ExtractError error, const std::wstring& work, std::wstring detail = {}) {
    ExtractResult result;
    result.error = error;
    if (!work.empty() && !DeleteTree(work, work)) {
        result.error = ExtractError::DeleteFailed;
        result.detail = work;
    } else if (!detail.empty()) {
        result.detail = std::move(detail);
    }
    return result;
}

bool EnsureDir(const std::wstring& work, const std::wstring& path) {
    if (InsideWork(work, path) && GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) return true;
    const size_t slash = path.find_last_of(L'\\');
    if (slash == std::wstring::npos) return false;
    const std::wstring parent = path.substr(0, slash);
    if (!InsideWork(work, parent) && !SamePath(work, parent)) return false;
    if (GetFileAttributesW(parent.c_str()) == INVALID_FILE_ATTRIBUTES && !EnsureDir(work, parent)) return false;
    if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) return InsideWork(work, path);
    return CreateDirectoryW(path.c_str(), nullptr) && InsideWork(work, path);
}

struct Reader {
    const ReadApi& api;
    LaArchive* a = nullptr;
    explicit Reader(const ReadApi& api) : api(api) {}
    ~Reader() { if (a) api.read_free(a); }
    Reader(const Reader&) = delete;
    Reader& operator=(const Reader&) = delete;
};

template <class Enable>
bool OpenReader(Reader& reader, const std::wstring& path, Enable enable) {
    reader.a = reader.api.read_new();
    if (!reader.a || !enable(reader.api, reader.a)) return false;
    return reader.api.open_filename_w(reader.a, path.c_str(), 64 * 1024) == kArchiveOk;
}

void NoteRead(const ReadApi& api, LaArchive* a) {
    if (api.filter_bytes && a && t_total) {
        const int64_t consumed = api.filter_bytes(a, -1);
        if (consumed > 0) {
            const uint64_t pos = static_cast<uint64_t>(consumed);
            // 7z reads its end header first, so the cursor sits on the last
            // bytes until it rewinds into the packed data.
            const bool end_header = !t_data && pos + 4096 >= t_total;
            if (!end_header && pos <= t_total && pos >= t_done) {
                t_data = true;
                t_done = pos;
            }
        }
    }
    NoteBusy();
}

bool ReadAll(const ReadApi& api, LaArchive* a, HANDLE out, uint64_t& written, const std::atomic<bool>* cancel) {
    unsigned char buffer[64 * 1024];
    for (;;) {
        if (Cancelled(cancel)) return false;
        NoteRead(api, a);
        const intptr_t got = api.read_data(a, buffer, sizeof(buffer));
        if (got < 0) return false;
        if (got == 0) return true;
        DWORD put = 0;
        if (out != INVALID_HANDLE_VALUE &&
            (!WriteFile(out, buffer, static_cast<DWORD>(got), &put, nullptr) || put != static_cast<DWORD>(got)))
            return false;
        written += static_cast<uint64_t>(got);
    }
}

bool RejectKind(unsigned kind, bool hardlink) {
    const unsigned type = kind & kIfMask;
    if (hardlink) return true;
    if (type == kIfLnk || type == kIfFifo || type == kIfChr || type == kIfBlk || type == kIfSock) return true;
    return type != 0 && type != kIfReg && type != kIfDir;
}

bool HasHardlink(const ReadApi& api, LaEntry* entry) {
    if (api.hardlink_w) {
        const wchar_t* link = api.hardlink_w(entry);
        return link && link[0];
    }
    if (api.hardlink) {
        const char* link = api.hardlink(entry);
        return link && link[0];
    }
    return false;
}

ExtractResult ExtractZip(const std::wstring& archive, const std::wstring& work, const std::atomic<bool>* cancel) {
    const ReadApi& api = Api();
    if (!api.zip) return Fail(ExtractError::Library, work);
    const HANDLE file = CreateFileW(archive.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return Fail(ExtractError::Io, work);
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size)) { CloseHandle(file); return Fail(ExtractError::Io, work); }
    std::vector<zipcat::Entry> entries;
    std::vector<std::wstring> folded;
    zipcat::Limits limits;
    zipcat::Stats stats;
    const bool listed = zipcat::VisitZipCatalog(file, static_cast<uint64_t>(size.QuadPart), limits,
        [&](const zipcat::Entry& entry) {
            entries.push_back(entry);
            return !Cancelled(cancel);
        }, stats);
    CloseHandle(file);
    if (Cancelled(cancel)) return Fail(ExtractError::Cancelled, work);
    if (!listed || stats.incomplete) return Fail(ExtractError::Format, work);
    for (const auto& entry : entries) if (entry.encrypted) return Fail(ExtractError::Password, work);
    std::vector<DirStamp> dirs;
    for (const auto& entry : entries) {
        if (entry.special) return Fail(ExtractError::Path, work);
        if (entry.name.empty() && entry.dir) continue;
        std::vector<std::wstring> parts;
        if (!SplitEntry(entry.name, parts)) return Fail(ExtractError::Path, work);
        std::wstring folded_name;
        for (const auto& part : parts) {
            if (!folded_name.empty()) folded_name += L'\\';
            folded_name += part;
        }
        if (Collides(folded, folded_name)) return Fail(ExtractError::Path, work);
        folded.push_back(folded_name);
        const std::wstring path = JoinUnder(work, parts);
        if (path.empty()) return Fail(ExtractError::Path, work);
        if (entry.dir) {
            if (!EnsureDir(work, path)) return Fail(ExtractError::Io, work);
            if (!CreatedName(path, parts.back())) return Fail(ExtractError::Path, work);
            if (entry.has_time) dirs.push_back({path, FromSystem(entry.time)});
        }
    }
    if (entries.empty()) {
        ExtractResult ok;
        ok.ok = true;
        return ok;
    }
    Reader reader(api);
    auto enable = [](const ReadApi& api, LaArchive* a) { return api.support_format_zip(a) >= -20; };
    if (!OpenReader(reader, archive, enable)) return Fail(ExtractError::Format, work);
    for (size_t i = 0; i < entries.size(); ++i) {
        if (Cancelled(cancel)) return Fail(ExtractError::Cancelled, work);
        LaEntry* header = nullptr;
        const int next = api.next_header(reader.a, &header);
        if (next == kArchiveEof || next < -20 || !header) return Fail(ExtractError::Format, work);
        if (api.is_encrypted(header)) return Fail(ExtractError::Password, work);
        std::vector<std::wstring> parts;
        if (!SplitEntry(entries[i].name, parts) && !(entries[i].name.empty() && entries[i].dir))
            return Fail(ExtractError::Path, work);
        if (entries[i].dir || (entries[i].name.empty() && entries[i].dir)) {
            uint64_t ignored = 0;
            if (!ReadAll(api, reader.a, INVALID_HANDLE_VALUE, ignored, cancel)) {
                return Fail(Cancelled(cancel) ? ExtractError::Cancelled : ExtractError::Io, work);
            }
            continue;
        }
        const std::wstring path = JoinUnder(work, parts);
        if (path.empty() || !EnsureDir(work, path.substr(0, path.find_last_of(L'\\')))) return Fail(ExtractError::Io, work);
        const HANDLE out = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (out == INVALID_HANDLE_VALUE)
            return Fail(GetLastError() == ERROR_FILE_EXISTS ? ExtractError::Path : ExtractError::Io, work);
        if (!CreatedName(path, parts.back())) { CloseHandle(out); return Fail(ExtractError::Path, work); }
        uint64_t written = 0;
        const bool read = ReadAll(api, reader.a, out, written, cancel);
        const FILETIME stamp = entries[i].has_time ? FromSystem(entries[i].time) : FILETIME{};
        if (read && (stamp.dwLowDateTime || stamp.dwHighDateTime)) SetFileTime(out, nullptr, nullptr, &stamp);
        CloseHandle(out);
        if (!read || written != entries[i].size) {
            return Fail(Cancelled(cancel) ? ExtractError::Cancelled : ExtractError::Format, work);
        }
    }
    LaEntry* extra = nullptr;
    if (api.next_header(reader.a, &extra) != kArchiveEof) return Fail(ExtractError::Format, work);
    for (auto it = dirs.rbegin(); it != dirs.rend(); ++it) {
        if (!Stamp(it->path, it->time, true)) return Fail(ExtractError::Io, work);
    }
    ExtractResult ok;
    ok.ok = true;
    return ok;
}

bool GzipNameAllowed(const std::wstring& path) {
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    unsigned char header[10]{};
    DWORD got = 0;
    BOOL read = ReadFile(file, header, sizeof(header), &got, nullptr);
    if (!read || got < sizeof(header) || header[0] != 31 || header[1] != 139) {
        CloseHandle(file);
        return true;
    }
    const unsigned flags = header[3];
    if (flags & 4) {
        unsigned char lenb[2]{};
        if (!ReadFile(file, lenb, 2, &got, nullptr) || got < 2) { CloseHandle(file); return false; }
        const unsigned extra = lenb[0] | (lenb[1] << 8);
        if (SetFilePointer(file, extra, nullptr, FILE_CURRENT) == INVALID_SET_FILE_POINTER) { CloseHandle(file); return false; }
    }
    if ((flags & 8) == 0) { CloseHandle(file); return true; }
    std::string name;
    for (;;) {
        unsigned char c = 0;
        if (!ReadFile(file, &c, 1, &got, nullptr) || got != 1) { CloseHandle(file); return false; }
        if (c == 0) break;
        name.push_back(static_cast<char>(c));
    }
    CloseHandle(file);
    if (name.find('/') != std::string::npos || name.find('\\') != std::string::npos) return false;
    std::wstring wide(name.begin(), name.end());
    std::vector<std::wstring> parts;
    return SplitEntry(wide, parts) && parts.size() == 1;
}

ExtractResult ExtractLibarchive(ArchiveKind kind, const std::wstring& archive, const std::wstring& work,
                                const std::wstring& gz_name, const std::atomic<bool>* cancel) {
    if (kind == ArchiveKind::Gz && !GzipNameAllowed(archive)) return Fail(ExtractError::Path, work);
    const ReadApi& api = Api();
    const bool need_tar = kind == ArchiveKind::Tar || kind == ArchiveKind::TarGz;
    if ((kind == ArchiveKind::Zip) ||
        (need_tar && (!api.tar || !api.hardlink_ready || (kind == ArchiveKind::TarGz && !api.gzip))) ||
        (kind == ArchiveKind::SevenZip && (!api.seven || !api.hardlink_ready)) ||
        (kind == ArchiveKind::Gz && (!api.raw || !api.gzip || !api.hardlink_ready)))
        return Fail(ExtractError::Library, work);
    Reader reader(api);
    auto enable = [&](const ReadApi& api, LaArchive* a) {
        if (kind == ArchiveKind::Tar || kind == ArchiveKind::TarGz) {
            if (kind == ArchiveKind::TarGz && api.support_filter_gzip(a) < -20) return false;
            return api.support_format_tar(a) >= -20;
        }
        if (kind == ArchiveKind::SevenZip) return api.support_format_7zip(a) >= -20;
        if (api.support_filter_gzip(a) < -20) return false;
        return api.support_format_raw(a) == kArchiveOk;
    };
    if (!OpenReader(reader, archive, enable)) {
        if (kind == ArchiveKind::TarGz) {
            ExtractResult pending;
            pending.error = ExtractError::Format;
            return pending;
        }
        return Fail(ExtractError::Format, work);
    }
    std::vector<std::wstring> folded;
    std::vector<DirStamp> dirs;
    int seen = 0;
    bool saw_tar = false;
    for (;;) {
        if (Cancelled(cancel)) return Fail(ExtractError::Cancelled, work);
        NoteRead(api, reader.a);
        LaEntry* header = nullptr;
        const int next = api.next_header(reader.a, &header);
        if (next == kArchiveEof) break;
        if (next < -20 || !header) return Fail(ExtractError::Format, work);
        ++seen;
        const int format = api.format(reader.a) & kFormatMask;
        if (kind == ArchiveKind::TarGz && seen == 1 && format != kFormatTar) {
            return Fail(ExtractError::Format, {});
        }
        if (kind == ArchiveKind::Tar && format != kFormatTar) return Fail(ExtractError::Format, work);
        if (kind == ArchiveKind::SevenZip && format != kFormat7z) {
            const char* name = api.format_name ? api.format_name(reader.a) : nullptr;
            if (!name || (!strstr(name, "7-Zip") && !strstr(name, "7zip"))) return Fail(ExtractError::Format, work);
        }
        if (format == kFormatTar) saw_tar = true;
        if (api.is_encrypted(header)) return Fail(ExtractError::Password, work);
        if (RejectKind(api.filetype(header), HasHardlink(api, header))) return Fail(ExtractError::Path, work);
        const unsigned type = api.filetype(header) & kIfMask;
        const bool directory = type == kIfDir;
        std::wstring entry_name;
        if (kind == ArchiveKind::Gz) {
            if (seen > 1) return Fail(ExtractError::Format, work);
            if (const wchar_t* w = api.pathname_w(header)) entry_name = w;
            if (entry_name.empty()) entry_name = gz_name;
            std::vector<std::wstring> gz_parts;
            if (!SplitEntry(entry_name, gz_parts) || gz_parts.size() != 1) return Fail(ExtractError::Path, work);
            entry_name = gz_parts[0];
        } else {
            const wchar_t* w = api.pathname_w(header);
            if (!w || !w[0]) return Fail(ExtractError::Path, work);
            entry_name = w;
        }
        std::vector<std::wstring> parts;
        if (!SplitEntry(entry_name, parts)) return Fail(ExtractError::Path, work);
        std::wstring key;
        for (const auto& part : parts) {
            if (!key.empty()) key += L'\\';
            key += part;
        }
        if (Collides(folded, key)) return Fail(ExtractError::Path, work);
        folded.push_back(key);
        const std::wstring path = JoinUnder(work, parts);
        if (path.empty()) return Fail(ExtractError::Path, work);
        if (directory) {
            if (!EnsureDir(work, path)) return Fail(ExtractError::Io, work);
            if (!CreatedName(path, parts.back())) return Fail(ExtractError::Path, work);
            const FILETIME stamp = FromUnix(api.entry_mtime(header));
            if (stamp.dwLowDateTime || stamp.dwHighDateTime) dirs.push_back({path, stamp});
            uint64_t ignored = 0;
            if (!ReadAll(api, reader.a, INVALID_HANDLE_VALUE, ignored, cancel))
                return Fail(Cancelled(cancel) ? ExtractError::Cancelled : ExtractError::Io, work);
            continue;
        }
        const size_t slash = path.find_last_of(L'\\');
        if (!EnsureDir(work, path.substr(0, slash))) return Fail(ExtractError::Io, work);
        const HANDLE out = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (out == INVALID_HANDLE_VALUE)
            return Fail(GetLastError() == ERROR_FILE_EXISTS ? ExtractError::Path : ExtractError::Io, work);
        if (!CreatedName(path, parts.back())) { CloseHandle(out); return Fail(ExtractError::Path, work); }
        uint64_t written = 0;
        const bool read = ReadAll(api, reader.a, out, written, cancel);
        const FILETIME stamp = FromUnix(api.entry_mtime(header));
        if (read && (stamp.dwLowDateTime || stamp.dwHighDateTime)) SetFileTime(out, nullptr, nullptr, &stamp);
        CloseHandle(out);
        if (!read) return Fail(Cancelled(cancel) ? ExtractError::Cancelled : ExtractError::Io, work);
        if (api.size_is_set(header)) {
            const int64_t expect = api.entry_size(header);
            if (expect >= 0 && static_cast<uint64_t>(expect) != written) return Fail(ExtractError::Format, work);
        }
    }
    if (kind == ArchiveKind::TarGz && !saw_tar) return Fail(ExtractError::Format, {});
    if (kind == ArchiveKind::Gz && seen != 1) return Fail(ExtractError::Format, work);
    for (auto it = dirs.rbegin(); it != dirs.rend(); ++it)
        if (!Stamp(it->path, it->time, true)) return Fail(ExtractError::Io, work);
    ExtractResult ok;
    ok.ok = true;
    return ok;
}

bool LooksLikeTar(const std::wstring& path) {
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    unsigned char header[512]{};
    DWORD got = 0;
    const BOOL read = ReadFile(file, header, sizeof(header), &got, nullptr);
    CloseHandle(file);
    if (!read || got < sizeof(header)) return false;
    if (memcmp(header + 257, "ustar", 5) == 0) return true;
    unsigned sum = 0;
    for (int i = 0; i < 512; ++i) sum += (i >= 148 && i < 156) ? static_cast<unsigned char>(' ') : header[i];
    char field[9]{};
    memcpy(field, header + 148, 8);
    char* end = nullptr;
    const unsigned recorded = strtoul(field, &end, 8);
    return end != field && recorded == sum;
}

ExtractResult ExtractTarGz(const std::wstring& archive, const std::wstring& work, const std::atomic<bool>* cancel) {
    ExtractResult direct = ExtractLibarchive(ArchiveKind::TarGz, archive, work, {}, cancel);
    const bool work_left = GetFileAttributesW(work.c_str()) != INVALID_FILE_ATTRIBUTES;
    if (direct.ok || direct.error != ExtractError::Format || !work_left || !Api().raw || !Api().gzip) return direct;
    const std::wstring inner = work + L"\\inner.tar";
    Reader reader(Api());
    auto enable = [](const ReadApi& api, LaArchive* a) {
        return api.support_filter_gzip(a) >= -20 && api.support_format_raw(a) >= -20;
    };
    if (!OpenReader(reader, archive, enable)) return Fail(ExtractError::Format, work);
    const HANDLE out = CreateFileW(inner.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
        FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM, nullptr);
    if (out == INVALID_HANDLE_VALUE) return Fail(ExtractError::Io, work);
    LaEntry* header = nullptr;
    const int next = Api().next_header(reader.a, &header);
    uint64_t written = 0;
    const bool read = next == kArchiveOk && header && ReadAll(Api(), reader.a, out, written, cancel);
    CloseHandle(out);
    if (!read) {
        DeleteFileW(inner.c_str());
        return Fail(Cancelled(cancel) ? ExtractError::Cancelled : ExtractError::Format, work);
    }
    const bool tar = LooksLikeTar(inner);
    ExtractResult inner_result;
    if (tar) inner_result = ExtractLibarchive(ArchiveKind::Tar, inner, work, {}, cancel);
    DeleteFileW(inner.c_str());
    if (!tar) return Fail(ExtractError::Format, work);
    if (!inner_result.ok && GetFileAttributesW(inner.c_str()) != INVALID_FILE_ATTRIBUTES) {
        inner_result.error = ExtractError::DeleteFailed;
        inner_result.detail = inner;
        inner_result.ok = false;
    }
    return inner_result;
}

bool ClearHidden(const std::wstring& path) {
    SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_DIRECTORY);
    DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)))
        SetFileAttributesW(path.c_str(), FILE_ATTRIBUTE_NORMAL);
    attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) == 0;
}

std::wstring Lower(std::wstring text) {
    for (wchar_t& c : text) c = static_cast<wchar_t>(towlower(c));
    return text;
}

} // namespace

ArchiveKind ClassifyArchive(const std::wstring& filename) {
    const std::wstring name = Lower(filename);
    if (name.size() >= 7 && name.ends_with(L".tar.gz")) return ArchiveKind::TarGz;
    if (name.size() >= 4 && name.ends_with(L".tgz")) return ArchiveKind::TarGz;
    if (name.size() >= 4 && name.ends_with(L".zip")) return ArchiveKind::Zip;
    if (name.size() >= 3 && name.ends_with(L".7z")) return ArchiveKind::SevenZip;
    if (name.size() >= 4 && name.ends_with(L".tar")) return ArchiveKind::Tar;
    if (name.size() >= 3 && name.ends_with(L".gz")) return ArchiveKind::Gz;
    return ArchiveKind::None;
}

std::wstring ArchiveStem(const std::wstring& filename) {
    std::wstring name = filename;
    const size_t slash = name.find_last_of(L"\\/");
    if (slash != std::wstring::npos) name = name.substr(slash + 1);
    const std::wstring lower = Lower(name);
    if (lower.size() >= 7 && lower.ends_with(L".tar.gz")) name.resize(name.size() - 7);
    else if (lower.size() >= 4 && (lower.ends_with(L".tgz") || lower.ends_with(L".zip") || lower.ends_with(L".tar")))
        name.resize(name.size() - 4);
    else if (lower.size() >= 3 && (lower.ends_with(L".7z") || lower.ends_with(L".gz")))
        name.resize(name.size() - 3);
    else return {};
    if (name.empty() || ReservedDevice(name)) return {};
    return name;
}

int ExtractBusyPercent() {
    if (!t_total || t_done >= t_total) return t_done ? 99 : 0;
    return static_cast<int>(t_done * 100 / t_total);
}

ExtractResult ExtractArchive(const std::wstring& archive, const std::wstring& dest_dir,
                              const std::atomic<bool>* cancel, const std::function<void()>* busy) {
    t_busy = busy;
    t_busy_at = GetTickCount64();
    t_busy_sent = false;
    t_total = 0;
    t_done = 0;
    t_data = false;
    struct Clear { ~Clear() { t_busy = nullptr; } } clear;
    ExtractResult result;
    const ArchiveKind kind = ClassifyArchive(archive);
    const std::wstring stem = ArchiveStem(archive);
    if (kind == ArchiveKind::None || stem.empty()) {
        result.error = ExtractError::Name;
        return result;
    }
    const std::wstring final_path = PickFinal(dest_dir, stem);
    if (final_path.empty()) {
        result.error = ExtractError::NameTaken;
        return result;
    }
    const std::wstring work = MakeWork(dest_dir);
    if (work.empty()) {
        result.error = ExtractError::Io;
        return result;
    }
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (GetFileAttributesExW(archive.c_str(), GetFileExInfoStandard, &info))
        t_total = static_cast<uint64_t>(info.nFileSizeHigh) << 32 | info.nFileSizeLow;
    ExtractResult wrote;
    if (kind == ArchiveKind::Zip) wrote = ExtractZip(archive, work, cancel);
    else if (kind == ArchiveKind::TarGz) wrote = ExtractTarGz(archive, work, cancel);
    else wrote = ExtractLibarchive(kind, archive, work, stem, cancel);
    if (!wrote.ok) {
        if (wrote.error == ExtractError::None) wrote.error = ExtractError::Io;
        if (GetFileAttributesW(work.c_str()) != INVALID_FILE_ATTRIBUTES && !DeleteTree(work, work)) {
            wrote.ok = false;
            wrote.error = ExtractError::DeleteFailed;
            wrote.detail = work;
        }
        return wrote;
    }
    if (!NameFree(final_path)) return Fail(ExtractError::NameTaken, work);
    if (!MoveFileExW(work.c_str(), final_path.c_str(), MOVEFILE_WRITE_THROUGH)) return Fail(ExtractError::Io, work);
    if (!ClearHidden(final_path)) return Fail(ExtractError::Io, final_path);
    result.ok = true;
    result.output_path = final_path;
    return result;
}

bool QueueContains(const ExtractQueue& queue, const std::wstring& path) {
    if (!queue.running_path.empty() && SamePath(queue.running_path, path)) return true;
    for (const auto& item : queue.waiting)
        if (SamePath(item.path, path)) return true;
    return false;
}

uint64_t QueueEnqueue(ExtractQueue& queue, const std::wstring& path, const std::wstring& dest_dir, void* pane) {
    if (QueueContains(queue, path)) return 0;
    ExtractQueueItem item;
    item.id = queue.next_id++;
    item.path = path;
    item.dest_dir = dest_dir;
    item.pane = pane;
    queue.waiting.push_back(std::move(item));
    return queue.waiting.back().id;
}

void QueueCancelOutstanding(ExtractQueue& queue) {
    if (queue.running) queue.cancelled.push_back(queue.running);
    for (const auto& item : queue.waiting) queue.cancelled.push_back(item.id);
}

bool QueueIsCancelled(const ExtractQueue& queue, uint64_t id) {
    return std::find(queue.cancelled.begin(), queue.cancelled.end(), id) != queue.cancelled.end();
}

std::vector<uint64_t> QueueDrainCancelled(ExtractQueue& queue) {
    std::vector<uint64_t> dropped;
    for (auto it = queue.waiting.begin(); it != queue.waiting.end();) {
        if (!QueueIsCancelled(queue, it->id)) { ++it; continue; }
        dropped.push_back(it->id);
        it = queue.waiting.erase(it);
    }
    return dropped;
}

uint64_t QueueTake(ExtractQueue& queue) {
    while (!queue.waiting.empty()) {
        const ExtractQueueItem item = queue.waiting.front();
        queue.waiting.erase(queue.waiting.begin());
        if (QueueIsCancelled(queue, item.id)) continue;
        queue.running = item.id;
        queue.running_path = item.path;
        queue.running_dest = item.dest_dir;
        queue.running_pane = item.pane;
        return item.id;
    }
    queue.running = 0;
    queue.running_path.clear();
    queue.running_dest.clear();
    queue.running_pane = nullptr;
    return 0;
}

} // namespace keel::app
