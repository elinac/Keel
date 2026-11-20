// ftp_transfer.cpp - FTP transfers via FtpRegistry (ftp_transfer.h).
#include "ftp_transfer.h"

#include "../app/ftp_registry.h"
#include "../fs/ftp_path.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <shlobj.h>
#include <vector>

namespace pulse::ops {
namespace {

std::wstring FileNameOf(const std::wstring& path) {
    std::wstring p = path;
    while (p.size() > 1 && (p.back() == L'\\' || p.back() == L'/')) p.pop_back();
    const auto pos = p.find_last_of(L"\\/");
    if (pos == std::wstring::npos) return p;
    return p.substr(pos + 1);
}

std::wstring ParentOfPath(const std::wstring& path) {
    if (fs::IsFtpPath(path)) {
        const auto parsed = fs::ParseFtpPath(path);
        if (!parsed) return L"";
        if (parsed->parts.empty()) return fs::FormatFtpPath(*parsed);
        fs::FtpPath parent = *parsed;
        parent.parts.pop_back();
        return fs::FormatFtpPath(parent);
    }
    std::wstring p = path;
    while (p.size() > 1 && (p.back() == L'\\' || p.back() == L'/')) p.pop_back();
    const auto pos = p.find_last_of(L"\\/");
    if (pos == std::wstring::npos) return L"";
    p.resize(pos);
    if (p.size() == 2 && p[1] == L':') p += L'\\';
    return p;
}

std::wstring Join(const std::wstring& dir, const std::wstring& name) {
    if (dir.empty()) return name;
    if (dir.back() == L'\\') return dir + name;
    return dir + L"\\" + name;
}

std::function<bool()> CancelAdapter(const std::atomic_bool& cancel) {
    return [&]() { return cancel.load(); };
}

DWORD FromFtpError(pulse::net::FtpError error) {
    using pulse::net::FtpError;
    switch (error) {
    case FtpError::None:
        return ERROR_SUCCESS;
    case FtpError::Cancelled:
        return ERROR_CANCELLED;
    case FtpError::NotFound:
        return ERROR_FILE_NOT_FOUND;
    case FtpError::AuthFailed:
        return ERROR_LOGON_FAILURE;
    case FtpError::TimedOut:
        return ERROR_TIMEOUT;
    default:
        return ERROR_GEN_FAILURE;
    }
}

std::wstring PulseStorageSubfolder(const wchar_t* leaf) {
    PWSTR local = nullptr;
    std::wstring path;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local)) && local) {
        path = local;
        CoTaskMemFree(local);
        path += L"\\Pulse\\";
        path += leaf;
        path += L"\\";
    }
    return path;
}

std::wstring UniqueTempFile(const std::wstring& base, const std::wstring& hint) {
    std::error_code ec;
    std::filesystem::create_directories(base, ec);
    const std::wstring stem = hint.empty() ? L"xfer" : hint;
    for (unsigned index = 0; index < 10000; ++index) {
        std::wstring candidate = base + stem;
        if (index) candidate += L"_" + std::to_wstring(index);
        if (!std::filesystem::exists(candidate, ec)) return candidate;
    }
    return base + stem + L"_" + std::to_wstring(GetTickCount64());
}

bool RemotePathExists(const std::wstring& pulse_path, bool* is_dir) {
    const auto parent = ParentOfPath(pulse_path);
    const std::wstring leaf = FileNameOf(pulse_path);
    if (parent.empty() || leaf.empty()) return false;
    std::vector<pulse::fs::DirEntry> rows;
    const auto error = pulse::app::FtpRegistry::Instance().ListFolder(parent, rows, nullptr);
    if (error != pulse::net::FtpError::None) return false;
    for (const auto& row : rows) {
        if (_wcsicmp(row.name.c_str(), leaf.c_str()) == 0) {
            if (is_dir) *is_dir = row.is_dir;
            return true;
        }
    }
    return false;
}

std::wstring KeepBothRemoteName(const std::wstring& folder, const std::wstring& name, bool is_dir) {
    std::wstring stem = name;
    std::wstring extension;
    if (!is_dir) {
        const size_t dot = name.find_last_of(L'.');
        if (dot != std::wstring::npos && dot > 0) {
            stem = name.substr(0, dot);
            extension = name.substr(dot);
        }
    }
    for (unsigned index = 2; index < 10000; ++index) {
        const std::wstring candidate = stem + L" (" + std::to_wstring(index) + L")" + extension;
        if (!RemotePathExists(Join(folder, candidate), nullptr)) return candidate;
    }
    return stem + L" (" + std::to_wstring(GetTickCount64()) + L")" + extension;
}

std::wstring ResolveDestFile(const std::wstring& src, const std::wstring& dest, CollisionPolicy policy,
                             bool& replaced) {
    replaced = false;
    std::wstring target = dest;
    const std::wstring leaf = FileNameOf(src);
    bool dest_is_dir = false;
    if (fs::IsFtpPath(dest)) {
        const auto parsed = fs::ParseFtpPath(dest);
        if (parsed && (parsed->IsRoot() || RemotePathExists(dest, &dest_is_dir) && dest_is_dir))
            target = Join(dest, leaf);
        else if (!RemotePathExists(dest, nullptr) && policy != CollisionPolicy::Replace) {
            const auto parent = ParentOfPath(dest);
            if (!parent.empty() && parent != dest && RemotePathExists(parent, nullptr))
                target = dest;
            else if (parsed && !parsed->parts.empty())
                target = dest;
            else
                target = Join(dest, leaf);
        }
    } else {
        std::error_code ec;
        if (std::filesystem::is_directory(dest, ec)) target = Join(dest, leaf);
    }
    std::error_code exists_ec;
    bool exists = fs::IsFtpPath(target) ? RemotePathExists(target, nullptr)
                                       : std::filesystem::exists(target, exists_ec);
    if (!exists) return target;
    if (policy == CollisionPolicy::KeepBoth) {
        const std::wstring folder = fs::IsFtpPath(target) ? ParentOfPath(target) : ParentOfPath(target);
        const bool is_dir = false;
        return Join(folder, KeepBothRemoteName(folder, FileNameOf(target), is_dir));
    }
    replaced = policy == CollisionPolicy::Replace || policy == CollisionPolicy::System;
    return target;
}

std::wstring FtpConnectionId(const std::wstring& pulse_path) {
    const auto parsed = fs::ParseFtpPath(pulse_path);
    return parsed ? parsed->id : std::wstring();
}

std::string RemoteQuotePathUtf8(const std::wstring& pulse_file) {
    const auto parsed = fs::ParseFtpPath(pulse_file);
    if (!parsed) return "/";
    const std::wstring abs = fs::FtpRemoteAbsolute(*parsed);
    if (abs.empty()) return "/";
    const int bytes = WideCharToMultiByte(CP_UTF8, 0, abs.c_str(), static_cast<int>(abs.size()), nullptr, 0, nullptr,
                                          nullptr);
    if (bytes <= 0) return "/";
    std::string out(static_cast<size_t>(bytes), '\0');
    WideCharToMultiByte(CP_UTF8, 0, abs.c_str(), static_cast<int>(abs.size()), out.data(), bytes, nullptr, nullptr);
    return out;
}

} // namespace

DWORD FtpCopyOne(const std::wstring& src, const std::wstring& dest_dir_or_file, bool move, CollisionPolicy policy,
                 const std::atomic_bool& cancel, FtpProgressFn progress, std::wstring* out_dest_path) {
    if (cancel.load()) return ERROR_CANCELLED;
    auto& registry = pulse::app::FtpRegistry::Instance();
    registry.Start();
    const auto cancelled = CancelAdapter(cancel);
    const bool src_ftp = fs::IsFtpPath(src);
    const bool dst_ftp = fs::IsFtpPath(dest_dir_or_file);

    bool replaced = false;
    std::wstring dest = ResolveDestFile(src, dest_dir_or_file, policy, replaced);

    if (src_ftp && dst_ftp) {
        const std::wstring src_id = FtpConnectionId(src);
        const std::wstring dst_id = FtpConnectionId(dest);
        if (src_id == dst_id && !src_id.empty() && move) {
            std::string reply;
            const std::vector<std::string> commands = {"RNFR " + RemoteQuotePathUtf8(src),
                                                         "RNTO " + RemoteQuotePathUtf8(dest)};
            const auto error = registry.Quote(src, commands, reply, cancelled);
            if (out_dest_path) *out_dest_path = dest;
            if (progress) progress({});
            return FromFtpError(error);
        }
        const std::wstring cache_root = PulseStorageSubfolder(L"ftp-cache") + src_id + L"\\";
        const std::wstring temp = UniqueTempFile(cache_root, FileNameOf(src));
        const pulse::net::FtpProgressSink progress_sink = progress ? [&](uint64_t done, uint64_t total) {
            progress({done, total});
        }
                                                                   : pulse::net::FtpProgressSink{};
        const auto download = progress_sink ? registry.Download(src, temp, cancelled, progress_sink)
                                            : registry.Download(src, temp, cancelled);
        if (download != pulse::net::FtpError::None) {
            DeleteFileW(temp.c_str());
            return FromFtpError(download);
        }
        if (cancel.load()) {
            DeleteFileW(temp.c_str());
            return ERROR_CANCELLED;
        }
        const auto upload = progress_sink ? registry.Upload(temp, dest, cancelled, progress_sink)
                                          : registry.Upload(temp, dest, cancelled);
        DeleteFileW(temp.c_str());
        if (upload == pulse::net::FtpError::Cancelled || cancel.load()) {
            if (registry.Delete(dest, cancelled) != pulse::net::FtpError::None && out_dest_path)
                *out_dest_path = dest;
            return ERROR_CANCELLED;
        }
        if (upload != pulse::net::FtpError::None) return FromFtpError(upload);
        if (move) {
            const auto deleted = registry.Delete(src, cancelled);
            if (deleted != pulse::net::FtpError::None) return FromFtpError(deleted);
        }
        if (out_dest_path) *out_dest_path = dest;
        return ERROR_SUCCESS;
    }

    const pulse::net::FtpProgressSink progress_sink = progress ? [&](uint64_t done, uint64_t total) {
        progress({done, total});
    }
                                                               : pulse::net::FtpProgressSink{};

    if (src_ftp && !dst_ftp) {
        const auto error = progress_sink ? registry.Download(src, dest, cancelled, progress_sink)
                                         : registry.Download(src, dest, cancelled);
        if (out_dest_path) *out_dest_path = dest;
        return FromFtpError(error);
    }
    if (!src_ftp && dst_ftp) {
        const auto error = progress_sink ? registry.Upload(src, dest, cancelled, progress_sink)
                                         : registry.Upload(src, dest, cancelled);
        if (error == pulse::net::FtpError::Cancelled || cancel.load()) {
            // Best-effort removal of a partial remote STOR; leave the path in *out on failure.
            if (registry.Delete(dest, cancelled) != pulse::net::FtpError::None && out_dest_path)
                *out_dest_path = dest;
            return ERROR_CANCELLED;
        }
        if (out_dest_path) *out_dest_path = dest;
        return FromFtpError(error);
    }

    // Local-only is not this channel's job.
    (void)replaced;
    (void)move;
    (void)progress;
    return ERROR_INVALID_FUNCTION;
}

DWORD FtpDeleteOne(const std::wstring& path, bool undoable, const std::atomic_bool& cancel,
                   std::vector<std::pair<std::wstring, std::wstring>>* undo_payloads) {
    if (cancel.load()) return ERROR_CANCELLED;
    if (!fs::IsFtpPath(path)) return ERROR_INVALID_PARAMETER;
    auto& registry = pulse::app::FtpRegistry::Instance();
    registry.Start();
    const auto cancelled = CancelAdapter(cancel);
    const std::wstring id = FtpConnectionId(path);
    bool is_dir = false;
    RemotePathExists(path, &is_dir);

    if (is_dir) {
        std::vector<pulse::fs::DirEntry> children;
        if (registry.ListFolder(path, children, cancelled) != pulse::net::FtpError::None)
            return ERROR_GEN_FAILURE;
        for (const auto& child : children) {
            DWORD nested = FtpDeleteOne(child.full_path, undoable, cancel, undo_payloads);
            if (nested != ERROR_SUCCESS) return nested;
            if (cancel.load()) return ERROR_CANCELLED;
        }
    } else if (undoable) {
        const std::wstring undo_root = PulseStorageSubfolder(L"ftp-undo") + id + L"\\";
        const std::wstring payload = UniqueTempFile(undo_root, FileNameOf(path));
        const auto backup = registry.Download(path, payload, cancelled);
        if (backup != pulse::net::FtpError::None) return FromFtpError(backup);
        if (undo_payloads) undo_payloads->push_back({path, payload});
    }

    const auto error = registry.Delete(path, cancelled);
    return FromFtpError(error);
}

DWORD FtpRenameOne(const std::wstring& path, const std::wstring& new_name, const std::atomic_bool& cancel,
                   std::wstring* out_new_path) {
    if (cancel.load()) return ERROR_CANCELLED;
    if (!fs::IsFtpPath(path) || new_name.empty()) return ERROR_INVALID_PARAMETER;
    auto& registry = pulse::app::FtpRegistry::Instance();
    registry.Start();
    const std::wstring dest = Join(ParentOfPath(path), new_name);
    const std::vector<std::string> commands = {
        "RNFR " + RemoteQuotePathUtf8(path),
        "RNTO " + RemoteQuotePathUtf8(dest),
    };
    std::string reply;
    const auto error = registry.Quote(path, commands, reply, CancelAdapter(cancel));
    if (out_new_path) *out_new_path = dest;
    return FromFtpError(error);
}

DWORD FtpCreateFolder(const std::wstring& dest_dir, const std::wstring& name, const std::atomic_bool& cancel,
                      std::wstring* out_path) {
    if (cancel.load()) return ERROR_CANCELLED;
    if (!fs::IsFtpPath(dest_dir) || name.empty()) return ERROR_INVALID_PARAMETER;
    auto& registry = pulse::app::FtpRegistry::Instance();
    registry.Start();
    const std::wstring folder = Join(dest_dir, name);
    const auto error = registry.MakeDirectory(folder, CancelAdapter(cancel));
    if (out_path) *out_path = folder;
    return FromFtpError(error);
}

DWORD FtpCreateEmptyFile(const std::wstring& dest_dir, const std::wstring& name, const std::atomic_bool& cancel,
                         std::wstring* out_path) {
    if (cancel.load()) return ERROR_CANCELLED;
    if (!fs::IsFtpPath(dest_dir) || name.empty()) return ERROR_INVALID_PARAMETER;
    auto& registry = pulse::app::FtpRegistry::Instance();
    registry.Start();
    const std::wstring remote = Join(dest_dir, name);
    const std::wstring id = FtpConnectionId(dest_dir);
    const std::wstring cache_root = PulseStorageSubfolder(L"ftp-cache") + id + L"\\";
    const std::wstring empty = UniqueTempFile(cache_root, name);
    {
        HANDLE file = CreateFileW(empty.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return GetLastError();
        CloseHandle(file);
    }
    const auto error = registry.Upload(empty, remote, CancelAdapter(cancel));
    DeleteFileW(empty.c_str());
    if (out_path) *out_path = remote;
    return FromFtpError(error);
}

namespace {

constexpr uint64_t kFtpCacheBudgetBytes = 512ull * 1024ull * 1024ull;

std::wstring OpenCacheMetaPath(const std::wstring& local) { return local + L".pulse-open"; }

bool ReadOpenMeta(const std::wstring& meta, uint64_t* size, FILETIME* mtime) {
    std::ifstream in(meta);
    if (!in) return false;
    unsigned long long s = 0, hi = 0, lo = 0;
    in >> s >> hi >> lo;
    if (!in) return false;
    *size = static_cast<uint64_t>(s);
    mtime->dwHighDateTime = static_cast<DWORD>(hi);
    mtime->dwLowDateTime = static_cast<DWORD>(lo);
    return true;
}

void WriteOpenMeta(const std::wstring& meta, uint64_t size, FILETIME mtime) {
    std::ofstream out(meta, std::ios::trunc);
    out << size << ' ' << mtime.dwHighDateTime << ' ' << mtime.dwLowDateTime;
}

void TrimFtpCacheLru(const std::wstring& cache_root) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!fs::exists(cache_root, ec)) return;
    struct Row {
        fs::path path;
        uint64_t bytes = 0;
        FILETIME access{};
    };
    std::vector<Row> rows;
    uint64_t total = 0;
    for (fs::recursive_directory_iterator it(cache_root, ec), end; it != end; it.increment(ec)) {
        if (ec) break;
        if (!it->is_regular_file(ec)) continue;
        const auto path = it->path();
        if (path.extension() == L".pulse-open") continue;
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) continue;
        Row row;
        row.path = path;
        row.bytes = (static_cast<uint64_t>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
        row.access = fad.ftLastAccessTime;
        total += row.bytes;
        rows.push_back(std::move(row));
    }
    if (total <= kFtpCacheBudgetBytes) return;
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
        return CompareFileTime(&a.access, &b.access) < 0;
    });
    for (const auto& row : rows) {
        if (total <= kFtpCacheBudgetBytes) break;
        DeleteFileW(row.path.c_str());
        DeleteFileW((row.path.wstring() + L".pulse-open").c_str());
        total = total > row.bytes ? total - row.bytes : 0;
    }
}

} // namespace

DWORD FtpMaterializeForOpen(const std::wstring& remote_file, uint64_t size, FILETIME mtime,
                            const std::atomic_bool& cancel, std::wstring* local_path, bool* downloaded) {
    if (downloaded) *downloaded = false;
    if (cancel.load()) return ERROR_CANCELLED;
    if (!fs::IsFtpPath(remote_file) || !local_path) return ERROR_INVALID_PARAMETER;
    const auto parsed = fs::ParseFtpPath(remote_file);
    if (!parsed || parsed->parts.empty()) return ERROR_INVALID_PARAMETER;

    auto& registry = pulse::app::FtpRegistry::Instance();
    registry.Start();
    const std::wstring cache_root = PulseStorageSubfolder(L"ftp-cache") + parsed->id + L"\\";
    const std::wstring leaf = FileNameOf(remote_file);
    // Stable leaf path so a second open with the same size+mtime reuses the file.
    const std::wstring preferred = cache_root + leaf;
    std::error_code ec;
    std::filesystem::create_directories(cache_root, ec);
    const std::wstring meta = OpenCacheMetaPath(preferred);
    uint64_t cached_size = 0;
    FILETIME cached_mtime{};
    if (GetFileAttributesW(preferred.c_str()) != INVALID_FILE_ATTRIBUTES &&
        ReadOpenMeta(meta, &cached_size, &cached_mtime) && cached_size == size &&
        cached_mtime.dwHighDateTime == mtime.dwHighDateTime &&
        cached_mtime.dwLowDateTime == mtime.dwLowDateTime) {
        *local_path = preferred;
        // Touch access time for LRU.
        FILETIME now{};
        GetSystemTimeAsFileTime(&now);
        HANDLE file = CreateFileW(preferred.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                  nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            SetFileTime(file, nullptr, &now, nullptr);
            CloseHandle(file);
        }
        return ERROR_SUCCESS;
    }

    const auto error = registry.Download(remote_file, preferred, CancelAdapter(cancel));
    if (error != pulse::net::FtpError::None) {
        DeleteFileW(preferred.c_str());
        DeleteFileW(meta.c_str());
        return FromFtpError(error);
    }
    WriteOpenMeta(meta, size, mtime);
    TrimFtpCacheLru(PulseStorageSubfolder(L"ftp-cache"));
    if (downloaded) *downloaded = true;
    *local_path = preferred;
    return ERROR_SUCCESS;
}

} // namespace pulse::ops