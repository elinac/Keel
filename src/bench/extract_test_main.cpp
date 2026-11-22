#include "../app/archive_extract.h"
#include "../common/zip_catalog.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

int failed = 0;

void Check(bool ok, const wchar_t* label) {
    std::wcout << (ok ? L"[PASS] " : L"[FAIL] ") << label << L"\n";
    if (!ok) ++failed;
}

void U16(std::vector<unsigned char>& out, unsigned value) {
    out.push_back(static_cast<unsigned char>(value));
    out.push_back(static_cast<unsigned char>(value >> 8));
}
void U32(std::vector<unsigned char>& out, unsigned value) {
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<unsigned char>(value >> (8 * i)));
}

uint32_t Crc32(const std::string& data) {
    uint32_t crc = 0xFFFFFFFFu;
    for (unsigned char c : data) {
        crc ^= c;
        for (int i = 0; i < 8; ++i) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

struct Member { std::string name; std::string data; uint16_t flags = 0; uint32_t external = 0; };

std::vector<unsigned char> StoreZip(const std::vector<Member>& members) {
    std::vector<unsigned char> out;
    std::vector<size_t> local;
    for (const auto& member : members) {
        local.push_back(out.size());
        U32(out, 0x04034b50);
        U16(out, 20);
        U16(out, member.flags);
        U16(out, 0);
        U16(out, 0);
        U16(out, 0);
        U32(out, Crc32(member.data));
        U32(out, static_cast<unsigned>(member.data.size()));
        U32(out, static_cast<unsigned>(member.data.size()));
        U16(out, static_cast<unsigned>(member.name.size()));
        U16(out, 0);
        out.insert(out.end(), member.name.begin(), member.name.end());
        out.insert(out.end(), member.data.begin(), member.data.end());
    }
    const size_t cd = out.size();
    for (size_t i = 0; i < members.size(); ++i) {
        U32(out, 0x02014b50);
        U16(out, 20);
        U16(out, 20);
        U16(out, members[i].flags);
        U16(out, 0);
        U16(out, 0);
        U16(out, 0);
        U32(out, Crc32(members[i].data));
        U32(out, static_cast<unsigned>(members[i].data.size()));
        U32(out, static_cast<unsigned>(members[i].data.size()));
        U16(out, static_cast<unsigned>(members[i].name.size()));
        U16(out, 0);
        U16(out, 0);
        U16(out, 0);
        U16(out, 0);
        U32(out, members[i].external);
        U32(out, static_cast<unsigned>(local[i]));
        out.insert(out.end(), members[i].name.begin(), members[i].name.end());
    }
    const size_t cd_size = out.size() - cd;
    U32(out, 0x06054b50);
    U16(out, 0);
    U16(out, 0);
    U16(out, static_cast<unsigned>(members.size()));
    U16(out, static_cast<unsigned>(members.size()));
    U32(out, static_cast<unsigned>(cd_size));
    U32(out, static_cast<unsigned>(cd));
    U16(out, 0);
    return out;
}

std::wstring TempRoot() {
    wchar_t buffer[MAX_PATH]{};
    GetTempPathW(MAX_PATH, buffer);
    wchar_t dir[MAX_PATH]{};
    GetTempFileNameW(buffer, L"kex", 0, dir);
    DeleteFileW(dir);
    CreateDirectoryW(dir, nullptr);
    return dir;
}

void WriteBytes(const std::wstring& path, const std::vector<unsigned char>& bytes) {
    std::ofstream out(std::filesystem::path(path), std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

bool Exists(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

std::string ReadFileBytes(const std::wstring& path) {
    std::ifstream in(std::filesystem::path(path), std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

bool WorkLeft(const std::wstring& dir) {
    WIN32_FIND_DATAW data{};
    const HANDLE handle = FindFirstFileW((dir + L"\\*").c_str(), &data);
    if (handle == INVALID_HANDLE_VALUE) return false;
    bool left = false;
    do {
        if (wcsstr(data.cFileName, L".keel-extract")) left = true;
    } while (FindNextFileW(handle, &data));
    FindClose(handle);
    return left;
}

std::wstring Fixture(const wchar_t* name) {
    wchar_t exe[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring dir = exe;
    for (int i = 0; i < 5; ++i) {
        const size_t slash = dir.find_last_of(L"\\/");
        if (slash == std::wstring::npos) break;
        dir.resize(slash);
        const std::wstring candidate = dir + L"\\src\\bench\\extract_fixtures\\" + name;
        if (Exists(candidate)) return candidate;
    }
    return {};
}

int CountFiles(const std::wstring& dir) {
    int count = 0;
    const std::wstring pattern = dir + L"\\*";
    WIN32_FIND_DATAW data{};
    const HANDLE found = FindFirstFileW(pattern.c_str(), &data);
    if (found == INVALID_HANDLE_VALUE) return -1;
    do {
        if (wcscmp(data.cFileName, L".") == 0 || wcscmp(data.cFileName, L"..") == 0) continue;
        ++count;
    } while (FindNextFileW(found, &data));
    FindClose(found);
    return count;
}

} // namespace

int wmain() {
    const std::wstring root = TempRoot();
    {
        const auto bytes = StoreZip({{"hello.txt", "hi"}});
        const std::wstring zip = root + L"\\box.zip";
        WriteBytes(zip, bytes);
        std::atomic<bool> cancel{false};
        const auto result = keel::app::ExtractArchive(zip, root, &cancel);
        Check(result.ok && ReadFileBytes(result.output_path + L"\\hello.txt") == "hi", L"stored zip extracts under a new folder");
        Check(Exists(root + L"\\box") && !WorkLeft(root), L"stored zip leaves the stem folder");
    }
    {
        const std::wstring zip = root + L"\\empty.zip";
        WriteBytes(zip, StoreZip({}));
        std::atomic<bool> cancel{false};
        const auto result = keel::app::ExtractArchive(zip, root, &cancel);
        Check(result.ok && Exists(result.output_path) && CountFiles(result.output_path) == 0, L"empty zip leaves an empty folder");
    }
    {
        const std::wstring zip = root + L"\\slip.zip";
        WriteBytes(zip, StoreZip({{"a/../../outside.txt", "no"}}));
        std::atomic<bool> cancel{false};
        const auto result = keel::app::ExtractArchive(zip, root, &cancel);
        Check(!result.ok && result.error == keel::app::ExtractError::Path && !Exists(root + L"\\outside.txt") &&
            !Exists(root + L"\\slip"), L"slash dotdot does not escape the work folder");
    }
    {
        const std::wstring zip = root + L"\\secret.zip";
        WriteBytes(zip, StoreZip({{"a.txt", "x", 1}}));
        std::atomic<bool> cancel{false};
        const auto result = keel::app::ExtractArchive(zip, root, &cancel);
        Check(!result.ok && result.error == keel::app::ExtractError::Password && !Exists(root + L"\\secret"),
            L"encrypted zip fails without a folder");
    }
    {
        const std::wstring zip = root + L"\\dup.zip";
        WriteBytes(zip, StoreZip({{"A.txt", "one"}, {"a.txt", "two"}}));
        std::atomic<bool> cancel{false};
        const auto result = keel::app::ExtractArchive(zip, root, &cancel);
        Check(!result.ok && result.error == keel::app::ExtractError::Path && !Exists(root + L"\\dup"),
            L"windows-colliding names fail the archive");
    }
    {
        const std::wstring zip = root + L"\\CON.zip";
        WriteBytes(zip, StoreZip({{"a.txt", "x"}}));
        std::atomic<bool> cancel{false};
        const auto result = keel::app::ExtractArchive(zip, root, &cancel);
        Check(!result.ok && result.error == keel::app::ExtractError::Name && !Exists(root + L"\\CON"),
            L"reserved stem fails");
    }
    {
        const std::wstring taken = root + L"\\taken";
        WriteBytes(taken, {'x'});
        const std::wstring zip = root + L"\\taken.zip";
        WriteBytes(zip, StoreZip({{"a.txt", "y"}}));
        std::atomic<bool> cancel{false};
        const auto result = keel::app::ExtractArchive(zip, root, &cancel);
        Check(result.ok && result.output_path.size() >= 8 &&
            result.output_path.ends_with(L"taken (2)") && ReadFileBytes(result.output_path + L"\\a.txt") == "y",
            L"an existing file uses the next free name");
    }
    Check(keel::app::ArchiveStem(L"Report.TAR.GZ") == L"Report", L"compound suffix ignores case");
    Check(keel::app::ClassifyArchive(L"notes.txt.gz") == keel::app::ArchiveKind::Gz, L"plain gz stays a single stream");
    {
        const std::string name = "\xE4\xB8\xAD.txt";
        const auto bytes = StoreZip({{name, "z", 0x0800}});
        const std::wstring zip = root + L"\\utf.zip";
        WriteBytes(zip, bytes);
        const HANDLE file = CreateFileW(zip.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        LARGE_INTEGER size{};
        GetFileSizeEx(file, &size);
        std::wstring seen;
        keel::zipcat::Stats stats;
        keel::zipcat::VisitZipCatalog(file, static_cast<uint64_t>(size.QuadPart), {}, [&](const keel::zipcat::Entry& entry) {
            seen = entry.name;
            return false;
        }, stats);
        CloseHandle(file);
        const auto expect = keel::zipcat::DecodeZipName(reinterpret_cast<const unsigned char*>(name.data()), name.size(), true);
        Check(seen == expect && seen == L"中.txt", L"zip names use the shared decoder");
    }
    {
        keel::app::ExtractQueue queue;
        const uint64_t first = keel::app::QueueEnqueue(queue, root + L"\\a.zip");
        const uint64_t again = keel::app::QueueEnqueue(queue, root + L"\\A.zip");
        const uint64_t running = keel::app::QueueTake(queue);
        keel::app::QueueCancelOutstanding(queue);
        const uint64_t later = keel::app::QueueEnqueue(queue, root + L"\\b.zip");
        const uint64_t next = keel::app::QueueTake(queue);
        Check(first != 0 && again == 0 && running == first && !keel::app::QueueIsCancelled(queue, later) && next == later,
            L"cancel covers only ids already queued");
    }
    {
        const std::wstring fixture = Fixture(L"deflate.zip");
        std::atomic<bool> cancel{false};
        const auto result = keel::app::ExtractArchive(fixture, root, &cancel);
        Check(!fixture.empty() && result.ok && ReadFileBytes(result.output_path + L"\\hello.txt") == "deflated" &&
            result.output_path.ends_with(L"deflate"), L"deflate zip extracts under the stem folder");
    }
    {
        const auto bytes = StoreZip({{"/abs.txt", "no"}, {"C:/drive.txt", "no"}});
        const std::wstring zip = root + L"\\abs.zip";
        WriteBytes(zip, bytes);
        std::atomic<bool> cancel{false};
        const auto result = keel::app::ExtractArchive(zip, root, &cancel);
        Check(!result.ok && result.error == keel::app::ExtractError::Path && !Exists(root + L"\\abs") &&
            !Exists(root + L"\\abs.txt") && !Exists(root + L"\\drive.txt"), L"absolute and drive names fail the zip");
    }
    {
        const std::string name = "\xD6\xD0.txt";
        const auto bytes = StoreZip({{name, "z"}});
        const std::wstring zip = root + L"\\oem.zip";
        WriteBytes(zip, bytes);
        const HANDLE file = CreateFileW(zip.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        LARGE_INTEGER size{};
        GetFileSizeEx(file, &size);
        std::wstring seen;
        keel::zipcat::Stats stats;
        keel::zipcat::VisitZipCatalog(file, static_cast<uint64_t>(size.QuadPart), {}, [&](const keel::zipcat::Entry& entry) {
            seen = entry.name;
            return false;
        }, stats);
        CloseHandle(file);
        const auto expect = keel::zipcat::DecodeZipName(reinterpret_cast<const unsigned char*>(name.data()), name.size(), false);
        std::atomic<bool> cancel{false};
        const auto result = keel::app::ExtractArchive(zip, root, &cancel);
        const bool named = result.ok && ReadFileBytes(result.output_path + L"\\" + seen) == "z";
        Check(seen == expect && named, L"zip name without the utf-8 flag matches the shared decoder");
    }
    {
        const std::wstring archive = Fixture(L"inner.tar.gz");
        std::atomic<bool> cancel{false};
        const auto result = keel::app::ExtractArchive(archive, root, &cancel);
        Check(!archive.empty() && result.ok && ReadFileBytes(result.output_path + L"\\inner.txt") == "inside" &&
            !Exists(root + L"\\inner.tar") && !WorkLeft(root), L"tar.gz extracts in one pass");
    }
    {
        const std::wstring archive = Fixture(L"notes.txt.gz");
        std::atomic<bool> cancel{false};
        const auto result = keel::app::ExtractArchive(archive, root, &cancel);
        const bool one = result.ok && CountFiles(result.output_path) == 1 &&
            (ReadFileBytes(result.output_path + L"\\notes.txt") == "plain-gz" ||
             ReadFileBytes(result.output_path + L"\\notes.txt.gz") == "plain-gz");
        Check(!archive.empty() && result.output_path.ends_with(L"notes.txt") && one && !Exists(result.output_path + L"\\inner.txt"),
            L"plain gz stays one file inside the stem folder");
    }
    {
        const std::wstring archive = Fixture(L"looks-like-tar.gz");
        std::atomic<bool> cancel{false};
        const auto result = keel::app::ExtractArchive(archive, root, &cancel);
        Check(!archive.empty() && result.ok && CountFiles(result.output_path) == 1 &&
            !Exists(result.output_path + L"\\inner.txt"), L"gz of a tar is not extracted again");
    }
    {
        const std::wstring archive = Fixture(L"symlink.tar");
        std::atomic<bool> cancel{false};
        const auto result = keel::app::ExtractArchive(archive, root, &cancel);
        Check(!archive.empty() && !result.ok && result.error == keel::app::ExtractError::Path &&
            !Exists(root + L"\\symlink") && !WorkLeft(root), L"symlink tar leaves no folder");
    }
    {
        const std::wstring archive = Fixture(L"hardlink.tar");
        std::atomic<bool> cancel{false};
        const auto result = keel::app::ExtractArchive(archive, root, &cancel);
        Check(!archive.empty() && !result.ok && result.error == keel::app::ExtractError::Path &&
            !Exists(root + L"\\hardlink") && !WorkLeft(root), L"hardlink tar leaves no folder");
    }
    {
        const std::wstring archive = Fixture(L"absolute.tar");
        std::atomic<bool> cancel{false};
        const auto result = keel::app::ExtractArchive(archive, root, &cancel);
        Check(!archive.empty() && !result.ok && result.error == keel::app::ExtractError::Path && !Exists(root + L"\\absolute"),
            L"absolute tar name leaves no folder");
    }
    {
        const std::wstring archive = Fixture(L"drive.tar");
        std::atomic<bool> cancel{false};
        const auto result = keel::app::ExtractArchive(archive, root, &cancel);
        Check(!archive.empty() && !result.ok && result.error == keel::app::ExtractError::Path && !Exists(root + L"\\drive"),
            L"drive tar name leaves no folder");
    }
    {
        const auto bytes = StoreZip({{"a.txt", "later"}});
        const std::wstring zip = root + L"\\later.zip";
        WriteBytes(zip, bytes);
        std::atomic<bool> cancel{true};
        const auto stopped = keel::app::ExtractArchive(zip, root, &cancel);
        const bool cleared = stopped.error == keel::app::ExtractError::Cancelled && !Exists(root + L"\\later") && !WorkLeft(root);
        cancel.store(false);
        const auto again = keel::app::ExtractArchive(zip, root, &cancel);
        Check(cleared && again.ok && ReadFileBytes(again.output_path + L"\\a.txt") == "later",
            L"cancel removes the work folder and a later extract still writes");
    }
    {
        keel::app::ExtractQueue left;
        keel::app::ExtractQueue right;
        const uint64_t running = keel::app::QueueEnqueue(left, root + L"\\left.zip");
        const uint64_t waiting = keel::app::QueueEnqueue(left, root + L"\\left-b.zip");
        keel::app::QueueTake(left);
        keel::app::QueueCancelOutstanding(left);
        const auto dropped = keel::app::QueueDrainCancelled(left);
        const uint64_t after = keel::app::QueueEnqueue(left, root + L"\\left-c.zip");
        const uint64_t other = keel::app::QueueEnqueue(right, root + L"\\left.zip");
        const auto bad = keel::app::ExtractArchive(root + L"\\slip.zip", root, nullptr);
        const auto good = keel::app::ExtractArchive(root + L"\\box.zip", root, nullptr);
        Check(dropped.size() == 1 && dropped[0] == waiting && keel::app::QueueIsCancelled(left, running) &&
            !keel::app::QueueIsCancelled(left, after) && !keel::app::QueueIsCancelled(right, other) &&
            !bad.ok && good.ok, L"two queues stay independent and a failure does not stop the next extract");
    }
    {
        const auto bytes = StoreZip({{"dir/", ""}, {"dir/a.txt", "nested"}});
        const std::wstring zip = root + L"\\nested.zip";
        WriteBytes(zip, bytes);
        std::atomic<bool> cancel{false};
        const auto result = keel::app::ExtractArchive(zip, root, &cancel);
        Check(result.ok && ReadFileBytes(result.output_path + L"\\dir\\a.txt") == "nested",
            L"zip directory entry and its file both extract");
    }
    {
        const auto bytes = StoreZip({{"\xC3\x89.txt", "A", 0x0800}, {"\xC3\xA9.txt", "B", 0x0800}});
        const std::wstring zip = root + L"\\case.zip";
        WriteBytes(zip, bytes);
        std::atomic<bool> cancel{false};
        const auto result = keel::app::ExtractArchive(zip, root, &cancel);
        Check(!result.ok && result.error == keel::app::ExtractError::Path && !Exists(root + L"\\case"),
            L"names that differ only by case fail the archive");
    }
    {
        const auto bytes = StoreZip({{"link", "", 0, 0xA000u << 16}});
        const std::wstring zip = root + L"\\ulink.zip";
        WriteBytes(zip, bytes);
        std::atomic<bool> cancel{false};
        const auto result = keel::app::ExtractArchive(zip, root, &cancel);
        Check(!result.ok && result.error == keel::app::ExtractError::Path && !Exists(root + L"\\ulink"),
            L"unix symlink zip leaves no folder");
    }
    {
        const std::wstring archive = Fixture(L"slip-name.gz");
        std::atomic<bool> cancel{false};
        const auto result = keel::app::ExtractArchive(archive, root, &cancel);
        Check(!archive.empty() && !result.ok && result.error == keel::app::ExtractError::Path &&
            !Exists(root + L"\\slip-name") && !Exists(root + L"\\inside.txt"),
            L"gz original name with a parent segment fails");
    }
    std::filesystem::remove_all(root);
    std::wcout << (failed ? L"extract tests failed\n" : L"extract tests passed\n");
    return failed ? 1 : 0;
}
