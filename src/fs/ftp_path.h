// ftp_path.h - pulse:ftp: locations (FTP / FTPS sessions).
//
//   pulse:ftp:<id>\photos\2026\a.jpg
//
// <id> is the connection record's 12-digit hex key. Segments are remote
// names; empty, "." and ".." are rejected. The root is pulse:ftp:<id>.
#pragma once
#include <optional>
#include <string>
#include <vector>

namespace pulse::fs {

inline constexpr wchar_t kFtpPathPrefix[] = L"pulse:ftp:";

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

} // namespace pulse::fs
