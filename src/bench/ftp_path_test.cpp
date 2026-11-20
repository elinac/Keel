// ftp_path_test.cpp - pulse:ftp: path round-trips and segment rejection.
#include "../fs/ftp_path.h"

#include <cstdio>
#include <string>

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
    using pulse::fs::FtpChild;
    using pulse::fs::FormatFtpPath;
    using pulse::fs::FtpPath;
    using pulse::fs::FtpRemoteAbsolute;
    using pulse::fs::IsFtpPath;
    using pulse::fs::IsValidFtpConnectionId;
    using pulse::fs::ParseFtpPath;

    const auto parsed = ParseFtpPath(L"pulse:ftp:a1b2c3d4e5f6\\photos\\2026\\a.jpg");
    Check(parsed && parsed->id == L"a1b2c3d4e5f6" && parsed->parts.size() == 3 && parsed->parts[0] == L"photos" &&
              parsed->parts[2] == L"a.jpg",
          "parse nested");
    Check(parsed && FormatFtpPath(*parsed) == L"pulse:ftp:a1b2c3d4e5f6\\photos\\2026\\a.jpg", "format round trip");
    Check(parsed && FtpRemoteAbsolute(*parsed) == L"/photos/2026/a.jpg", "remote absolute");

    const auto root = ParseFtpPath(L"pulse:ftp:a1b2c3d4e5f6\\");
    Check(root && root->IsRoot() && FormatFtpPath(*root) == L"pulse:ftp:a1b2c3d4e5f6" &&
              FtpRemoteAbsolute(*root) == L"/",
          "root trailing slash");
    Check(ParseFtpPath(L"PULSE:FTP:ABCDEF012345") && ParseFtpPath(L"PULSE:FTP:ABCDEF012345")->id == L"abcdef012345",
          "id lowercased");

    Check(!ParseFtpPath(L"pulse:ftp:short"), "reject short id");
    Check(!ParseFtpPath(L"pulse:ftp:a1b2c3d4e5f6\\..\\x"), "reject dot-dot");
    Check(!ParseFtpPath(L"pulse:ftp:a1b2c3d4e5f6\\\\x"), "reject empty segment");
    Check(!ParseFtpPath(L"pulse:device:a1b2c3d4e5f6"), "not a device path");
    Check(IsFtpPath(L"pulse:ftp:a1b2c3d4e5f6") && !IsFtpPath(L"pulse:ftps") && !IsFtpPath(L"C:\\"), "IsFtpPath");
    Check(IsValidFtpConnectionId(L"a1b2c3d4e5f6") && !IsValidFtpConnectionId(L"A1B2C3D4E5F6"), "id must be lower hex");

    FtpPath folder;
    folder.id = L"a1b2c3d4e5f6";
    folder.parts = {L"photos"};
    const auto child = FtpChild(folder, L"2026");
    Check(FormatFtpPath(child) == L"pulse:ftp:a1b2c3d4e5f6\\photos\\2026", "child");

    std::printf("%d passed, %d failed\n", g_passes, g_failures);
    return g_failures == 0 ? 0 : 1;
}
