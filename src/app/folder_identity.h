#pragma once
#include "../fs/fs_enum.h"
#include "../fs/ftp_path.h"
#include <string>

namespace keel {

// FTP and other virtual places. `decided` is false when the caller still has
// to compare the paths as local disks or UNC.
inline bool SameSpecialFolder(const std::wstring& left, const std::wstring& right, bool& decided) {
    decided = true;
    if (left.empty() || right.empty()) return false;
    if (fs::IsFtpPath(left) || fs::IsFtpPath(right)) {
        const auto a = fs::IsFtpPath(left) ? fs::ParseFtpPath(left) : std::nullopt;
        const auto b = fs::IsFtpPath(right) ? fs::ParseFtpPath(right) : std::nullopt;
        if (!a || !b || a->parts.size() != b->parts.size()) return false;
        if (_wcsicmp(a->id.c_str(), b->id.c_str()) != 0) return false;
        for (size_t i = 0; i < a->parts.size(); ++i)
            if (_wcsicmp(a->parts[i].c_str(), b->parts[i].c_str()) != 0) return false;
        return true;
    }
    // keel: places other than FTP (This PC, the Recycle Bin, settings).
    if (left.starts_with(L"keel:") || right.starts_with(L"keel:")) return false;
    decided = false;
    return false;
}

inline bool SameShownFolder(const std::wstring& left, const std::wstring& right) {
    bool decided = false;
    const bool special = SameSpecialFolder(left, right, decided);
    if (decided) return special;
    const std::wstring a = fs::NormalizePath(left);
    const std::wstring b = fs::NormalizePath(right);
    return !a.empty() && !b.empty() && _wcsicmp(a.c_str(), b.c_str()) == 0;
}

}  // namespace keel
