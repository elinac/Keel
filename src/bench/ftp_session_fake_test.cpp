// ftp_session_fake_test.cpp - Fake FTP session maps local trees to pulse:ftp: rows.
#include "../net/ftp_session.h"
#include "../fs/ftp_path.h"

#include <windows.h>
#include <shlobj.h>
#include <shellapi.h>
#include <atomic>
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
    root += L"pulse_fake_ftp_";
    root += std::to_wstring(GetTickCount64());
    MakeDir(root);
    return root;
}

struct Collected {
    std::vector<pulse::fs::DirEntry> rows;
};

pulse::net::FtpError Collect(pulse::net::FtpSession& session, const std::wstring& folder, Collected& out) {
    std::atomic_bool cancel{false};
    return session.Enumerate(
        folder,
        [&](std::vector<pulse::fs::DirEntry>&& batch) {
            for (auto& row : batch) out.rows.push_back(std::move(row));
            return true;
        },
        cancel);
}
} // namespace

int wmain() {
    using pulse::fs::FormatFtpPath;
    using pulse::net::FtpError;
    using pulse::net::MakeFakeFtpSession;

    const std::wstring root = TempRoot();
    const std::wstring id = L"a1b2c3d4e5f6";
    const std::wstring conn = root + L"\\" + id;
    MakeDir(conn);
    MakeDir(conn + L"\\photos");
    {
        std::ofstream file(conn + L"\\readme.txt");
        file << "hi";
    }
    {
        std::ofstream file(conn + L"\\photos\\shot.jpg");
        file << "jpeg";
    }

    auto session = MakeFakeFtpSession(root);
    const std::wstring ftp_root = FormatFtpPath({id, {}});
    Collected root_rows;
    Check(Collect(*session, ftp_root, root_rows) == FtpError::None, "root lists");
    Check(root_rows.rows.size() == 2, "root row count");
    bool saw_photos = false;
    bool saw_readme = false;
    for (const auto& row : root_rows.rows) {
        if (row.name == L"photos" && row.is_dir &&
            row.full_path == FormatFtpPath({id, {L"photos"}}))
            saw_photos = true;
        if (row.name == L"readme.txt" && !row.is_dir &&
            row.full_path == FormatFtpPath({id, {L"readme.txt"}}))
            saw_readme = true;
    }
    Check(saw_photos && saw_readme, "root names and full_path");

    Collected nested;
    Check(Collect(*session, FormatFtpPath({id, {L"photos"}}), nested) == FtpError::None, "nested lists");
    Check(nested.rows.size() == 1 && nested.rows[0].name == L"shot.jpg" &&
              nested.rows[0].full_path == FormatFtpPath({id, {L"photos", L"shot.jpg"}}),
          "nested full_path");

    Collected cancelled;
    std::atomic_bool precancel{true};
    Check(session->Enumerate(
              ftp_root,
              [&](std::vector<pulse::fs::DirEntry>&& batch) {
                  for (auto& row : batch) cancelled.rows.push_back(std::move(row));
                  return true;
              },
              precancel) == FtpError::Cancelled,
          "cancel before enumerate");

    Collected missing;
    Check(Collect(*session, FormatFtpPath({L"000000000001", {}}), missing) == FtpError::NotFound,
          "missing connection id");

    RemoveTree(root);
    std::printf("%d passed, %d failed\n", g_passes, g_failures);
    return g_failures == 0 ? 0 : 1;
}