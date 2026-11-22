#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>
#include <windows.h>

namespace keel::ops {

// Whether a recycle may skip the Shell and rename straight into the bin.
// Anything uncertain stays on the existing path. An item larger than the bin
// is TooBig: it is not deleted, because the Shell would remove it for good.
enum class FastRecycleDecision { Take, Engine, TooBig };

struct FastRecycleFacts {
    bool enabled = true;
    bool local_fixed = false;
    bool subst = false;
    bool onedrive = false;
    bool reparse_or_cloud = false;
    bool policy_or_disabled = false;
    bool bin_ready = false;
    uint64_t size = 0;
    uint64_t max_bytes = 0;
};

inline FastRecycleDecision DecideFastRecycle(const FastRecycleFacts& facts) {
    if (!facts.enabled || !facts.local_fixed || facts.subst || facts.onedrive ||
        facts.reparse_or_cloud || facts.policy_or_disabled || !facts.bin_ready ||
        facts.max_bytes == 0)
        return FastRecycleDecision::Engine;
    if (facts.size > facts.max_bytes) return FastRecycleDecision::TooBig;
    return FastRecycleDecision::Take;
}

// SUBST maps a drive letter to `\??\C:\folder`. A real volume is `\Device\...`.
inline bool DeviceIsSubst(std::wstring_view target) {
    return target.size() >= 6 && target[0] == L'\\' && target[1] == L'?' &&
        target[2] == L'?' && target[3] == L'\\' && target[5] == L':';
}

inline bool PathUnderFolder(std::wstring_view path, std::wstring_view root) {
    auto lower = [](wchar_t ch) {
        return (ch >= L'A' && ch <= L'Z') ? static_cast<wchar_t>(ch - L'A' + L'a') : ch;
    };
    while (!root.empty() && (root.back() == L'\\' || root.back() == L'/')) root.remove_suffix(1);
    if (root.empty() || path.size() < root.size()) return false;
    for (size_t i = 0; i < root.size(); ++i)
        if (lower(path[i]) != lower(root[i])) return false;
    return path.size() == root.size() || path[root.size()] == L'\\' || path[root.size()] == L'/';
}

// Version-2 `$I` record: version, size, deletion time, UTF-16 path including NUL.
inline std::vector<uint8_t> BuildRecycleIndexV2(const std::wstring& path, uint64_t size, FILETIME when) {
    auto append = [](std::vector<uint8_t>& out, uint64_t value, int bytes) {
        for (int i = 0; i < bytes; ++i)
            out.push_back(static_cast<uint8_t>(value >> (8 * i)));
    };
    std::vector<uint8_t> out;
    out.reserve(28 + (path.size() + 1) * 2);
    append(out, 2, 8);
    append(out, size, 8);
    append(out, (static_cast<uint64_t>(when.dwHighDateTime) << 32) | when.dwLowDateTime, 8);
    append(out, path.size() + 1, 4);
    for (wchar_t ch : path) append(out, static_cast<uint16_t>(ch), 2);
    append(out, 0, 2);
    return out;
}

enum class FastRecycleOutcome { Recycled, Engine, TooBig };

// Renames one item into this user's bin and writes its `$I` record.
// Recycled: the item has moved. TooBig: left in place, larger than the bin.
// Engine: left in place; the caller uses the existing delete path.
FastRecycleOutcome TryFastRecycle(const std::wstring& path);

}  // namespace keel::ops
