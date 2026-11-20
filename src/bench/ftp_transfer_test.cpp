// ftp_transfer_test.cpp - Fake FTP transfer channel (no network).
#include "../ops/ftp_transfer.h"
#include "../app/ftp_registry.h"
#include "../fs/ftp_path.h"

#include <windows.h>
#include <shlobj.h>
#include <shellapi.h>
#include <atomic>
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

namespace {
int g_failures = 0;
int g_passes = 0;

void Check(bool ok, const char* what) {
    if (ok) ++g_passes;
    else {
        ++g_failures;
        std::printf("FAIL: %s\n", what);
    }
}

void MakeDir(const std::wstring& dir) { SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr); }

void RemoveTree(const std::wstring& dir) {
    std::wstring from = dir;
    from.push_back(L'\0');
    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_DELETE;
    op.pFrom = from.c_str();
    op.fFlags = FOF_NO_UI;
    SHFileOperationW(&op);
}

std::wstring TempRoot() {
    wchar_t base[MAX_PATH]{};
    GetTempPathW(ARRAYSIZE(base), base);
    std::wstring root = base;
    root += L"pulse_fake_ftp_xfer_";
    root += std::to_wstring(GetTickCount64());
    MakeDir(root);
    return root;
}

void WriteFileBytes(const std::wstring& path, const char* bytes, size_t length) {
    std::ofstream out(path, std::ios::binary);
    out.write(bytes, static_cast<std::streamsize>(length));
}
} // namespace

int wmain() {
    using pulse::fs::FormatFtpPath;
    using pulse::ops::CollisionPolicy;
    using pulse::ops::FtpCopyOne;
    using pulse::ops::FtpCreateEmptyFile;
    using pulse::ops::FtpCreateFolder;
    using pulse::ops::FtpDeleteOne;
    using pulse::ops::FtpRenameOne;

    const std::wstring root = TempRoot();
    SetEnvironmentVariableW(L"PULSE_TEST_FAKE_FTP", root.c_str());
    const std::wstring id = L"a1b2c3d4e5f6";
    const std::wstring conn = root + L"\\" + id;
    MakeDir(conn);
    MakeDir(conn + L"\\dest");
    WriteFileBytes(conn + L"\\hello.txt", "alpha", 5);

    const std::wstring ftp_root = FormatFtpPath({id, {}});
    const std::wstring ftp_file = FormatFtpPath({id, {L"hello.txt"}});
    const std::wstring ftp_dest = FormatFtpPath({id, {L"dest"}});

    pulse::app::FtpRegistry& registry = pulse::app::FtpRegistry::Instance();
    registry.Start();

    std::vector<pulse::fs::DirEntry> rows;
    Check(registry.ListFolder(ftp_root, rows, nullptr) == pulse::net::FtpError::None, "list root");
    Check(rows.size() == 2, "root contains file and dest");

    wchar_t local[MAX_PATH]{};
    GetTempPathW(ARRAYSIZE(local), local);
    std::wstring local_file = local;
    local_file += L"pulse_ftp_dl.txt";
    DeleteFileW(local_file.c_str());

    std::atomic_bool cancel{false};
    Check(FtpCopyOne(ftp_file, local_file, false, CollisionPolicy::Replace, cancel, nullptr, nullptr) ==
              ERROR_SUCCESS,
          "download");
    {
        std::ifstream in(local_file, std::ios::binary);
        char buf[8]{};
        in.read(buf, sizeof(buf));
        Check(in.gcount() == 5 && memcmp(buf, "alpha", 5) == 0, "download bytes");
    }

    const std::wstring upload_dest = FormatFtpPath({id, {L"from_local.txt"}});
    std::wstring uploaded;
    WriteFileBytes(local_file, "beta", 4);
    Check(FtpCopyOne(local_file, upload_dest, false, CollisionPolicy::Replace, cancel, nullptr, &uploaded) ==
              ERROR_SUCCESS,
          "upload");
    Check(uploaded == upload_dest, "upload dest path");
    rows.clear();
    Check(registry.ListFolder(ftp_root, rows, nullptr) == pulse::net::FtpError::None, "list after upload");
    Check(std::find_if(rows.begin(), rows.end(), [](const auto& row) { return row.name == L"from_local.txt"; }) !=
              rows.end(),
          "uploaded file listed");

    std::wstring copied;
    Check(FtpCopyOne(ftp_file, ftp_dest, false, CollisionPolicy::Replace, cancel, nullptr, &copied) == ERROR_SUCCESS,
          "same-server copy");
    Check(copied == FormatFtpPath({id, {L"dest", L"hello.txt"}}), "copy destination path");

    std::wstring renamed;
    Check(FtpRenameOne(ftp_file, L"renamed.txt", cancel, &renamed) == ERROR_SUCCESS, "rename");
    Check(renamed == FormatFtpPath({id, {L"renamed.txt"}}), "rename path");

    std::wstring created;
    Check(FtpCreateFolder(ftp_root, L"newdir", cancel, &created) == ERROR_SUCCESS, "mkdir");
    Check(created == FormatFtpPath({id, {L"newdir"}}), "mkdir path");

    const std::wstring delete_target = FormatFtpPath({id, {L"from_local.txt"}});
    std::vector<std::pair<std::wstring, std::wstring>> undo_payloads;
    Check(FtpDeleteOne(delete_target, true, cancel, &undo_payloads) == ERROR_SUCCESS, "delete");
    Check(undo_payloads.size() == 1 && undo_payloads[0].first == delete_target, "delete undo remote");
    Check(!undo_payloads[0].second.empty(), "delete undo payload");
    DWORD attrs = GetFileAttributesW(undo_payloads[0].second.c_str());
    Check(attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY), "undo payload is file");

    std::wstring empty_created;
    Check(FtpCreateEmptyFile(ftp_root, L"empty.txt", cancel, &empty_created) == ERROR_SUCCESS, "create empty");
    Check(empty_created == FormatFtpPath({id, {L"empty.txt"}}), "empty path");

    RemoveTree(root);
    DeleteFileW(local_file.c_str());
    std::printf("pulse_ftp_transfer_test: %d passed, %d failed\n", g_passes, g_failures);
    return g_failures == 0 ? 0 : 1;
}