// ftp_path_test.cpp - keel:ftp: path round-trips and segment rejection.
#include "../fs/ftp_path.h"
#include "../fs/fs_enum.h"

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
    using keel::fs::FtpChild;
    using keel::fs::FormatFtpPath;
    using keel::fs::FtpPath;
    using keel::fs::FtpRemoteAbsolute;
    using keel::fs::IsFtpPath;
    using keel::fs::IsValidFtpConnectionId;
    using keel::fs::ParseFtpPath;

    const auto parsed = ParseFtpPath(L"keel:ftp:a1b2c3d4e5f6\\photos\\2026\\a.jpg");
    Check(parsed && parsed->id == L"a1b2c3d4e5f6" && parsed->parts.size() == 3 && parsed->parts[0] == L"photos" &&
              parsed->parts[2] == L"a.jpg",
          "parse nested");
    Check(parsed && FormatFtpPath(*parsed) == L"keel:ftp:a1b2c3d4e5f6\\photos\\2026\\a.jpg", "format round trip");
    Check(parsed && FtpRemoteAbsolute(*parsed) == L"/photos/2026/a.jpg", "remote absolute");

    const auto root = ParseFtpPath(L"keel:ftp:a1b2c3d4e5f6\\");
    Check(root && root->IsRoot() && FormatFtpPath(*root) == L"keel:ftp:a1b2c3d4e5f6" &&
              FtpRemoteAbsolute(*root) == L"/",
          "root trailing slash");
    Check(ParseFtpPath(L"KEEL:FTP:ABCDEF012345") && ParseFtpPath(L"KEEL:FTP:ABCDEF012345")->id == L"abcdef012345",
          "id lowercased");

    Check(!ParseFtpPath(L"keel:ftp:short"), "reject short id");
    Check(!ParseFtpPath(L"keel:ftp:a1b2c3d4e5f6\\..\\x"), "reject dot-dot");
    Check(!ParseFtpPath(L"keel:ftp:a1b2c3d4e5f6\\\\x"), "reject empty segment");
    Check(!ParseFtpPath(L"keel:device:a1b2c3d4e5f6"), "not a device path");
    Check(IsFtpPath(L"keel:ftp:a1b2c3d4e5f6") && !IsFtpPath(L"keel:ftps") && !IsFtpPath(L"C:\\"), "IsFtpPath");
    Check(IsValidFtpConnectionId(L"a1b2c3d4e5f6") && !IsValidFtpConnectionId(L"A1B2C3D4E5F6"), "id must be lower hex");
    Check(keel::fs::IsPlaceablePath(L"C:\\Users") && keel::fs::IsPlaceablePath(L"keel:ftp:a1b2c3d4e5f6\\photos") &&
              !keel::fs::IsPlaceablePath(L"keel:networks") && !keel::fs::IsPlaceablePath(L""),
          "IsPlaceablePath allows FTP locations only among keel:");

    FtpPath folder;
    folder.id = L"a1b2c3d4e5f6";
    folder.parts = {L"photos"};
    const auto child = FtpChild(folder, L"2026");
    Check(FormatFtpPath(child) == L"keel:ftp:a1b2c3d4e5f6\\photos\\2026", "child");

    std::printf("%d passed, %d failed\n", g_passes, g_failures);
    return g_failures == 0 ? 0 : 1;
}
