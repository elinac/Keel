// ftp_session_curl_test.cpp - libcurl FTP session smoke (no live server).
#include "../app/ftp_connections.h"
#include "../fs/ftp_path.h"
#include "../net/ftp_session.h"

#include <atomic>
#include <cstdio>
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
} // namespace

int wmain() {
    using pulse::app::FtpConnection;
    using pulse::app::FtpSecurity;
    using pulse::fs::FormatFtpPath;
    using pulse::net::FtpError;
    using pulse::net::MakeCurlFtpSession;

    FtpConnection conn;
    conn.id = L"a1b2c3d4e5f6";
    conn.host = L"192.0.2.1";
    conn.port = 21;
    conn.security = FtpSecurity::None;
    conn.user = L"probe";
    conn.passive = true;

    auto session = MakeCurlFtpSession(conn, L"probe");
    Check(session != nullptr, "MakeCurlFtpSession");

    const std::wstring folder = FormatFtpPath({conn.id, {}});
    std::atomic_bool cancel{false};
    std::vector<pulse::fs::DirEntry> rows;
    const FtpError error = session->Enumerate(
        folder,
        [&](std::vector<pulse::fs::DirEntry>&& batch) {
            for (auto& row : batch) rows.push_back(std::move(row));
            return true;
        },
        cancel);

    Check(error == FtpError::TimedOut || error == FtpError::Failed, "unreachable host returns TimedOut or Failed");
    Check(rows.empty(), "unreachable host yields no rows");

    std::printf("pulse_ftp_curl_session_test: %d passed, %d failed\n", g_passes, g_failures);
    return g_failures == 0 ? 0 : 1;
}