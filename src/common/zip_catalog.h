// zip_catalog.h — streaming ZIP central directory shared by preview and extract.
#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>
#include <string>

namespace keel::zipcat {

struct Entry {
    std::wstring name;
    uint64_t size = 0;
    uint64_t packed = 0;
    uint64_t local_offset = 0;
    uint16_t method = 0;
    uint16_t flags = 0;
    bool dir = false;
    bool special = false;
    bool encrypted = false;
    bool has_time = false;
    SYSTEMTIME time{};
};

struct Limits {
    uint64_t max_cd_bytes = ~uint64_t{0};
    size_t max_entries = static_cast<size_t>(-1);
};

struct Stats {
    bool incomplete = false;
    uint64_t bytes_read = 0;
    uint64_t entry_count = 0;
};

// Same name rules as the preview listing: UTF-8 flag, then strict UTF-8, then OEM.
std::wstring DecodeZipName(const unsigned char* data, size_t size, bool utf8_flag);

// Walks the central directory of an open file. `visit` returning false stops early.
// False when the file is not a readable ZIP. A limit stop sets incomplete and still
// returns true when the directory itself was valid.
bool VisitZipCatalog(HANDLE file, uint64_t file_size, const Limits& limits,
                      const std::function<bool(const Entry&)>& visit, Stats& stats);

} // namespace keel::zipcat
