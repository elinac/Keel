#pragma once
// Two-pane sync browsing: the other pane repeats a descent or an ascent,
// and stays put for a sibling, another drive, a refresh, or a missing child.
#include <string>
#include <string_view>
#include <vector>
#include <wchar.h>

namespace keel::app {

struct SyncRelation {
    int up_levels = 0;
    std::wstring child;
    bool follows() const { return up_levels > 0 || !child.empty(); }
};

inline bool SyncSamePath(const std::wstring& a, const std::wstring& b) {
    return _wcsicmp(a.c_str(), b.c_str()) == 0;
}

// Drop the extended-length prefix so parent walking sees C:\ and \\server\share.
inline std::wstring SyncPlainPath(std::wstring path) {
    if (path.starts_with(L"\\\\?\\UNC\\")) return L"\\\\" + path.substr(8);
    if (path.starts_with(L"\\\\?\\")) return path.substr(4);
    return path;
}

inline bool SyncUncServerRoot(std::wstring_view path) {
    if (path.starts_with(L"\\\\?\\UNC\\")) path.remove_prefix(8);
    else if (path.starts_with(L"\\\\") && !path.starts_with(L"\\\\?\\")) path.remove_prefix(2);
    else return false;
    while (!path.empty() && (path.back() == L'\\' || path.back() == L'/')) path.remove_suffix(1);
    return !path.empty() && path.find_first_of(L"\\/") == std::wstring_view::npos;
}

// Parent of a plain path. A drive root and a UNC server stay themselves.
inline std::wstring SyncParent(const std::wstring& path) {
    if (path.size() < 2) return path;
    std::wstring temp = path;
    if (temp.size() > 3 && (temp.back() == L'\\' || temp.back() == L'/')) temp.pop_back();
    const size_t pos = temp.find_last_of(L"\\/");
    if (pos == std::wstring::npos || pos == 0) return path;
    if (temp[0] == L'\\' && temp.size() > 1 && temp[1] == L'\\' && pos == 1) return path;
    temp.resize(pos);
    if (temp.size() == 2 && temp[1] == L':') temp += L'\\';
    return temp;
}

inline SyncRelation RelateSyncPaths(const std::wstring& from_in, const std::wstring& to_in) {
    const std::wstring from = SyncPlainPath(from_in);
    const std::wstring to = SyncPlainPath(to_in);
    SyncRelation none;
    if (from.empty() || to.empty() || SyncSamePath(from, to)) return none;
    std::wstring walk = from;
    for (int level = 1; level <= 48; ++level) {
        const std::wstring parent = SyncParent(walk);
        if (SyncSamePath(parent, walk)) break;
        if (SyncSamePath(parent, to)) {
            SyncRelation up;
            up.up_levels = level;
            return up;
        }
        walk = parent;
    }
    const std::wstring parent = SyncParent(to);
    if (!SyncSamePath(parent, from)) return none;
    const size_t slash = to.find_last_of(L"\\/");
    if (slash == std::wstring::npos || slash + 1 >= to.size()) return none;
    SyncRelation down;
    down.child = to.substr(slash + 1);
    return down;
}

// `names` are the other pane's directory names. Empty means the step cannot
// be repeated (missing child, or not enough parents) and the other pane stays.
inline std::wstring ApplySyncPath(const std::wstring& other_in, const SyncRelation& rel,
                                  const std::vector<std::wstring>& names) {
    const std::wstring other = SyncPlainPath(other_in);
    if (other.empty() || !rel.follows()) return {};
    if (rel.up_levels > 0) {
        std::wstring walk = other;
        for (int i = 0; i < rel.up_levels; ++i) {
            const std::wstring parent = SyncParent(walk);
            if (SyncSamePath(parent, walk) || SyncUncServerRoot(parent)) return {};
            walk = parent;
        }
        return walk;
    }
    std::wstring spelled;
    for (const auto& name : names) {
        if (SyncSamePath(name, rel.child)) {
            spelled = name;
            break;
        }
    }
    if (spelled.empty()) return {};
    if (!other.empty() && other.back() == L'\\') return other + spelled;
    return other + L'\\' + spelled;
}

} // namespace keel::app
