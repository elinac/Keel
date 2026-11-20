// ftp_path.cpp - pulse:ftp: path parsing (ftp_path.h).
#include "ftp_path.h"

#include <cwctype>

namespace pulse::fs {
namespace {

bool ValidSegment(const std::wstring& segment) {
    if (segment.empty() || segment == L"." || segment == L"..") return false;
    for (const wchar_t c : segment)
        if (c < 0x20 || c == L'/') return false;
    return true;
}

} // namespace

bool IsFtpPath(const std::wstring& path) {
    return path.size() >= std::size(kFtpPathPrefix) - 1 &&
           _wcsnicmp(path.c_str(), kFtpPathPrefix, std::size(kFtpPathPrefix) - 1) == 0;
}

bool IsValidFtpConnectionId(const std::wstring& id) {
    if (id.size() != 12) return false;
    for (const wchar_t c : id)
        if (!((c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'f'))) return false;
    return true;
}

std::optional<FtpPath> ParseFtpPath(const std::wstring& path) {
    if (!IsFtpPath(path)) return std::nullopt;
    std::wstring rest = path.substr(std::size(kFtpPathPrefix) - 1);
    if (!rest.empty() && rest.back() == L'\\') rest.pop_back();
    std::vector<std::wstring> segments;
    size_t start = 0;
    for (;;) {
        const size_t slash = rest.find(L'\\', start);
        segments.push_back(rest.substr(start, slash == std::wstring::npos ? std::wstring::npos : slash - start));
        if (slash == std::wstring::npos) break;
        start = slash + 1;
    }
    if (segments.empty()) return std::nullopt;
    FtpPath parsed;
    parsed.id = segments.front();
    for (auto& c : parsed.id) c = static_cast<wchar_t>(towlower(c));
    if (!IsValidFtpConnectionId(parsed.id)) return std::nullopt;
    for (size_t i = 1; i < segments.size(); ++i) {
        if (!ValidSegment(segments[i])) return std::nullopt;
        parsed.parts.push_back(std::move(segments[i]));
    }
    return parsed;
}

std::wstring FormatFtpPath(const FtpPath& path) {
    std::wstring out = kFtpPathPrefix + path.id;
    for (const auto& part : path.parts) {
        out += L'\\';
        out += part;
    }
    return out;
}

FtpPath FtpChild(const FtpPath& folder, const std::wstring& name) {
    FtpPath child = folder;
    child.parts.push_back(name);
    return child;
}

std::wstring FtpRemoteAbsolute(const FtpPath& path) {
    if (path.parts.empty()) return L"/";
    std::wstring out = L"/";
    for (size_t i = 0; i < path.parts.size(); ++i) {
        if (i) out += L'/';
        out += path.parts[i];
    }
    return out;
}

} // namespace pulse::fs
