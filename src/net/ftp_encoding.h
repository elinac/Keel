// ftp_encoding.h — Wire bytes for FTP names (UTF-8 or system ANSI).
// Listing decode may learn "ansi"; subsequent RETR/STOR/QUOTE must match.
#pragma once

#include <string>
#include <string_view>

#include <windows.h>

namespace keel::net {

inline constexpr wchar_t kFtpEncodingUtf8[] = L"utf8";
inline constexpr wchar_t kFtpEncodingAnsi[] = L"ansi";

inline bool FtpUsesAnsiEncoding(std::wstring_view encoding) {
    return encoding == kFtpEncodingAnsi || encoding == L"acp" || encoding == L"cp_acp";
}

inline std::string EncodeFtpWide(std::wstring_view wide, std::wstring_view encoding) {
    if (wide.empty()) return {};
    const UINT cp = FtpUsesAnsiEncoding(encoding) ? CP_ACP : CP_UTF8;
    const int bytes = WideCharToMultiByte(cp, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0,
                                          nullptr, nullptr);
    if (bytes <= 0) return {};
    std::string out(static_cast<size_t>(bytes), '\0');
    WideCharToMultiByte(cp, 0, wide.data(), static_cast<int>(wide.size()), out.data(), bytes, nullptr, nullptr);
    return out;
}

// preferred: connection encoding. used_ansi: set when ACP was required (or preferred).
inline std::wstring DecodeFtpBytes(std::string_view raw, std::wstring_view preferred, bool* used_ansi = nullptr) {
    if (raw.empty()) return {};
    auto decode = [&](UINT cp, DWORD flags) -> std::wstring {
        const int chars = MultiByteToWideChar(cp, flags, raw.data(), static_cast<int>(raw.size()), nullptr, 0);
        if (chars <= 0) return {};
        std::wstring out(static_cast<size_t>(chars), L'\0');
        MultiByteToWideChar(cp, flags, raw.data(), static_cast<int>(raw.size()), out.data(), chars);
        return out;
    };
    if (FtpUsesAnsiEncoding(preferred)) {
        if (used_ansi) *used_ansi = true;
        return decode(CP_ACP, 0);
    }
    std::wstring utf8 = decode(CP_UTF8, MB_ERR_INVALID_CHARS);
    if (!utf8.empty()) return utf8;
    if (used_ansi) *used_ansi = true;
    return decode(CP_ACP, 0);
}

// Absolute remote path "/a/b": encode each segment; keep '/' separators.
inline std::string EncodeFtpAbsolutePath(std::wstring_view abs, std::wstring_view encoding) {
    if (abs.empty() || abs == L"/") return "/";
    std::string out;
    size_t i = abs.front() == L'/' ? 1 : 0;
    out.push_back('/');
    while (i < abs.size()) {
        const size_t next = abs.find(L'/', i);
        const std::wstring_view part = abs.substr(i, (next == std::wstring_view::npos ? abs.size() : next) - i);
        if (!part.empty()) {
            if (out.back() != '/') out.push_back('/');
            out += EncodeFtpWide(part, encoding);
        }
        if (next == std::wstring_view::npos) break;
        i = next + 1;
    }
    return out.empty() ? std::string("/") : out;
}

} // namespace keel::net
