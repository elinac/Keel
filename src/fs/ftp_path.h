// ftp_path.h - keel:ftp: locations (FTP / FTPS sessions).
//
//   keel:ftp:<id>\photos\2026\a.jpg
//
// <id> is the connection record's 12-digit hex key. Segments are remote
// names; empty, "." and ".." are rejected. The root is keel:ftp:<id>.
#pragma once
#include <optional>
#include <string>
#include <vector>

namespace keel::fs {

inline constexpr wchar_t kFtpPathPrefix[] = L"keel:ftp:";

struct FtpPath {
    std::wstring id;
    std::vector<std::wstring> parts;
    bool operator==(const FtpPath&) const = default;
    bool IsRoot() const { return parts.empty(); }
};

bool IsFtpPath(const std::wstring& path);
std::optional<FtpPath> ParseFtpPath(const std::wstring& path);
std::wstring FormatFtpPath(const FtpPath& path);
FtpPath FtpChild(const FtpPath& folder, const std::wstring& name);
// Remote absolute path for the FTP server ("/" or "/photos/2026").
std::wstring FtpRemoteAbsolute(const FtpPath& path);
bool IsValidFtpConnectionId(const std::wstring& id);

} // namespace keel::fs
