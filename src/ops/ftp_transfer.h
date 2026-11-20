// ftp_transfer.h - FTP copy/move/delete/rename/create on the ops worker thread.
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include <windows.h>

#include "ops_manager.h"

namespace pulse::ops {

struct FtpTransferProgress {
    uint64_t done = 0;
    uint64_t total = 0; // 0 = unknown
};

using FtpProgressFn = std::function<void(const FtpTransferProgress&)>;

DWORD FtpCopyOne(const std::wstring& src, const std::wstring& dest_dir_or_file, bool move, CollisionPolicy policy,
                 const std::atomic_bool& cancel, FtpProgressFn progress, std::wstring* out_dest_path);
// When undoable, each deleted file appends {remote pulse:ftp: path, local ftp-undo payload}.
DWORD FtpDeleteOne(const std::wstring& path, bool undoable, const std::atomic_bool& cancel,
                   std::vector<std::pair<std::wstring, std::wstring>>* undo_payloads = nullptr);
DWORD FtpRenameOne(const std::wstring& path, const std::wstring& new_name, const std::atomic_bool& cancel,
                   std::wstring* out_new_path);
DWORD FtpCreateFolder(const std::wstring& dest_dir, const std::wstring& name, const std::atomic_bool& cancel,
                      std::wstring* out_path);
DWORD FtpCreateEmptyFile(const std::wstring& dest_dir, const std::wstring& name, const std::atomic_bool& cancel,
                         std::wstring* out_path);

// Download a remote file into %LOCALAPPDATA%\Pulse\ftp-cache\<id>\ for Shell open /
// preview. Reuses the local copy when size and mtime match (no second RETR).
// `downloaded` is set when a network transfer ran. Trims the cache toward 512 MB LRU.
DWORD FtpMaterializeForOpen(const std::wstring& remote_file, uint64_t size, FILETIME mtime,
                            const std::atomic_bool& cancel, std::wstring* local_path, bool* downloaded = nullptr);

} // namespace pulse::ops