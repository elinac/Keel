#include "zip_catalog.h"

#include <algorithm>
#include <vector>

namespace keel::zipcat {
namespace {

uint16_t U16(const unsigned char* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
uint32_t U32(const unsigned char* p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
uint64_t U64(const unsigned char* p) { return uint64_t(U32(p)) | (uint64_t(U32(p + 4)) << 32); }

bool ReadAt(HANDLE file, uint64_t offset, void* data, DWORD bytes) {
    LARGE_INTEGER at{};
    at.QuadPart = static_cast<LONGLONG>(offset);
    if (!SetFilePointerEx(file, at, nullptr, FILE_BEGIN)) return false;
    DWORD got = 0;
    return ReadFile(file, data, bytes, &got, nullptr) && got == bytes;
}

struct CatalogLoc {
    uint64_t count = 0;
    uint64_t cd_size = 0;
    uint64_t cd_start = 0;
};

bool Locate(HANDLE file, uint64_t file_size, CatalogLoc& loc, uint64_t& bytes_read) {
    const DWORD tail_size = static_cast<DWORD>((std::min<uint64_t>)(file_size, 65535 + 22));
    std::vector<unsigned char> tail(tail_size);
    if (tail_size < 22 || !ReadAt(file, file_size - tail_size, tail.data(), tail_size)) return false;
    bytes_read = tail_size;
    for (size_t i = 0; i + 22 <= tail.size(); ++i) {
        const unsigned char* h = tail.data() + i;
        if (U32(h) != 0x06054b50 || i + 22 + U16(h + 20) != tail.size() ||
            U16(h + 4) != 0 || U16(h + 6) != 0 || U16(h + 8) != U16(h + 10)) continue;
        uint64_t candidate_count = U16(h + 10), candidate_size = U32(h + 12);
        uint64_t candidate_offset = U32(h + 16), candidate_end = file_size - tail_size + i;
        if (candidate_count == 0xFFFF || candidate_size == 0xFFFFFFFFull || candidate_offset == 0xFFFFFFFFull) {
            if (i < 20 || U32(h - 20) != 0x07064b50 || U32(h - 16) != 0 || U32(h - 4) != 1) continue;
            const uint64_t locator_pos = candidate_end - 20;
            uint64_t z64_pos = U64(h - 12);
            unsigned char z64[56]{};
            auto read_zip64 = [&](uint64_t pos) {
                return pos <= locator_pos && locator_pos - pos >= sizeof(z64) &&
                    ReadAt(file, pos, z64, sizeof(z64)) && U32(z64) == 0x06064b50 &&
                    U64(z64 + 4) >= 44 && U64(z64 + 4) == locator_pos - pos - 12;
            };
            if (!read_zip64(z64_pos)) {
                if (locator_pos < sizeof(z64)) continue;
                const uint64_t shifted = locator_pos - sizeof(z64);
                if (shifted < z64_pos || !read_zip64(shifted)) continue;
                z64_pos = shifted;
            }
            if (U32(z64 + 16) != 0 || U32(z64 + 20) != 0 || U64(z64 + 24) != U64(z64 + 32)) continue;
            candidate_count = U64(z64 + 32);
            candidate_size = U64(z64 + 40);
            candidate_offset = U64(z64 + 48);
            candidate_end = z64_pos;
        }
        if (candidate_size > candidate_end || candidate_offset > candidate_end - candidate_size ||
            candidate_count > candidate_size / 46) continue;
        if (candidate_count == 0) {
            if (candidate_size != 0) continue;
            if (candidate_end != 0) {
                unsigned char stub[2]{};
                if (!ReadAt(file, 0, stub, sizeof(stub)) || stub[0] != 'M' || stub[1] != 'Z') continue;
            }
        } else {
            unsigned char signature[4]{};
            if (!ReadAt(file, candidate_end - candidate_size, signature, sizeof(signature)) ||
                U32(signature) != 0x02014b50) continue;
        }
        loc.count = candidate_count;
        loc.cd_size = candidate_size;
        loc.cd_start = candidate_end - candidate_size;
        (void)candidate_offset;
        return true;
    }
    return false;
}

} // namespace

std::wstring DecodeZipName(const unsigned char* data, size_t size, bool utf8_flag) {
    if (!size || !data) return {};
    const int n = static_cast<int>(size);
    bool ascii = true;
    for (size_t i = 0; i < size; ++i) if (data[i] & 0x80) { ascii = false; break; }
    const char* text = reinterpret_cast<const char*>(data);
    auto convert = [&](UINT cp, DWORD flags) -> std::wstring {
        const int chars = MultiByteToWideChar(cp, flags, text, n, nullptr, 0);
        if (chars <= 0) return {};
        std::wstring out(static_cast<size_t>(chars), L'\0');
        MultiByteToWideChar(cp, flags, text, n, out.data(), chars);
        return out;
    };
    if (ascii || utf8_flag) return convert(CP_UTF8, 0);
    if (std::wstring utf8 = convert(CP_UTF8, MB_ERR_INVALID_CHARS); !utf8.empty()) return utf8;
    return convert(CP_OEMCP, 0);
}

bool VisitZipCatalog(HANDLE file, uint64_t file_size, const Limits& limits,
                      const std::function<bool(const Entry&)>& visit, Stats& stats) {
    stats = {};
    CatalogLoc loc;
    if (!Locate(file, file_size, loc, stats.bytes_read)) return false;
    uint64_t cd_budget = loc.cd_size;
    if (cd_budget > limits.max_cd_bytes) {
        stats.incomplete = true;
        cd_budget = limits.max_cd_bytes;
    }
    std::vector<unsigned char> pending;
    uint64_t file_at = loc.cd_start;
    uint64_t left = cd_budget;
    while (stats.entry_count < loc.count) {
        if (pending.size() < 46) {
            if (!left) break;
            const DWORD chunk = static_cast<DWORD>((std::min<uint64_t>)(left, 128 * 1024));
            const size_t base = pending.size();
            pending.resize(base + chunk);
            if (!ReadAt(file, file_at, pending.data() + base, chunk)) return false;
            file_at += chunk;
            left -= chunk;
            stats.bytes_read += chunk;
        }
        if (pending.size() < 46 || U32(pending.data()) != 0x02014b50) break;
        const unsigned char* h = pending.data();
        const size_t name_len = U16(h + 28), extra_len = U16(h + 30), comment_len = U16(h + 32);
        const size_t record = 46 + name_len + extra_len + comment_len;
        if (pending.size() < record) {
            if (!left) break;
            const DWORD chunk = static_cast<DWORD>((std::min<uint64_t>)(left, (std::max<uint64_t>)(record - pending.size(), 128 * 1024)));
            const size_t base = pending.size();
            pending.resize(base + chunk);
            if (!ReadAt(file, file_at, pending.data() + base, chunk)) return false;
            file_at += chunk;
            left -= chunk;
            stats.bytes_read += chunk;
            if (pending.size() < record) continue;
            h = pending.data();
        }
        const uint16_t flags = U16(h + 8);
        const uint16_t dos_time = U16(h + 12), dos_date = U16(h + 14);
        uint64_t packed = U32(h + 20), size = U32(h + 24), local = U32(h + 42);
        const uint16_t disk = U16(h + 34);
        const uint32_t external = U32(h + 38);
        if (disk != 0 && disk != 0xFFFF) return false;
        const unsigned char* name = h + 46;
        const unsigned char* extra = name + name_len;
        std::wstring unicode_name;
        for (size_t e = 0; e + 4 <= extra_len;) {
            const uint16_t id = U16(extra + e), len = U16(extra + e + 2);
            if (e + 4 + len > extra_len) break;
            const unsigned char* field = extra + e + 4;
            if (id == 0x0001) {
                size_t k = 0;
                if (size == 0xFFFFFFFFull && k + 8 <= len) { size = U64(field + k); k += 8; }
                if (packed == 0xFFFFFFFFull && k + 8 <= len) { packed = U64(field + k); k += 8; }
                if (local == 0xFFFFFFFFull && k + 8 <= len) { local = U64(field + k); k += 8; }
            } else if (id == 0x7075 && len > 5 && field[0] == 1) {
                unicode_name = DecodeZipName(field + 5, len - 5, true);
            }
            e += 4 + len;
        }
        ++stats.entry_count;
        const bool capped = stats.entry_count > limits.max_entries;
        if (!capped && visit) {
            Entry entry;
            entry.name = unicode_name.empty()
                ? DecodeZipName(name, name_len, (flags & 0x0800) != 0) : unicode_name;
            entry.size = size;
            entry.packed = packed;
            entry.local_offset = local;
            entry.method = U16(h + 10);
            entry.flags = flags;
            entry.dir = (name_len && name[name_len - 1] == '/') || (external & 0x10);
            const unsigned unix_type = (external >> 16) & 0xF000;
            entry.special = unix_type == 0xA000 || unix_type == 0x1000 || unix_type == 0x2000 ||
                unix_type == 0x6000 || unix_type == 0xC000;
            entry.encrypted = (flags & 1) != 0;
            if (dos_date) {
                entry.time.wYear = static_cast<WORD>(1980 + (dos_date >> 9));
                entry.time.wMonth = static_cast<WORD>((dos_date >> 5) & 15);
                entry.time.wDay = static_cast<WORD>(dos_date & 31);
                entry.time.wHour = static_cast<WORD>(dos_time >> 11);
                entry.time.wMinute = static_cast<WORD>((dos_time >> 5) & 63);
                entry.has_time = entry.time.wMonth >= 1 && entry.time.wMonth <= 12;
            }
            if (!visit(entry)) return true;
        } else if (capped) {
            stats.incomplete = true;
        }
        pending.erase(pending.begin(), pending.begin() + static_cast<std::ptrdiff_t>(record));
    }
    if (stats.entry_count != loc.count) stats.incomplete = true;
    return stats.entry_count > 0 || loc.count == 0;
}

} // namespace keel::zipcat
