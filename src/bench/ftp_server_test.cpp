// ftp_server_test.cpp - Real libcurl FTP session against a loopback fake FTP server
// (design 12.1: logins, MLSD/LIST fallback, UTF-8 / code page, per-op login, host queue,
// progress, cancel, rename/mkdir, undo command order, stale listings).
#include "ftp_fake_server.h"

#include "../app/ftp_connections.h"
#include "../app/ftp_registry.h"
#include "../fs/ftp_path.h"
#include "../net/ftp_encoding.h"
#include "../net/ftp_session.h"
#include "../ops/ftp_transfer.h"

#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using keel::net::FtpError;
using keel::test::FakeFtpServer;

namespace {

int g_failures = 0;
int g_passes = 0;

void Check(bool ok, const char* what) {
    if (ok) ++g_passes;
    else {
        ++g_failures;
        std::printf("FAIL: %s\n", what);
    }
}

const wchar_t* const kConnId = L"a1b2c3d4e5f6";

bool WaitFor(const std::function<bool()>& predicate, int timeout_ms) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
    while (std::chrono::steady_clock::now() < deadline) {
        if (predicate()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return predicate();
}

void SleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

keel::app::FtpConnection MakeConn(const FakeFtpServer& server, const wchar_t* id = kConnId) {
    keel::app::FtpConnection conn;
    conn.id = id;
    conn.host = L"127.0.0.1";
    conn.port = server.port();
    conn.security = keel::app::FtpSecurity::None;
    conn.user = L"keel";
    conn.passive = true;
    return conn;
}

std::unique_ptr<keel::net::FtpSession> MakeSession(const FakeFtpServer& server, const wchar_t* password = L"secret",
                                                    const wchar_t* id = kConnId) {
    return keel::net::MakeCurlFtpSession(MakeConn(server, id), password);
}

std::wstring Pp(std::vector<std::wstring> parts, const wchar_t* id = kConnId) {
    return keel::fs::FormatFtpPath({id, std::move(parts)});
}

std::wstring TempDir() {
    wchar_t base[MAX_PATH]{};
    GetTempPathW(ARRAYSIZE(base), base);
    std::wstring dir = base;
    dir += L"keel_ftp_server_test_" + std::to_wstring(GetTickCount64());
    SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
    return dir;
}

void RemoveTree(const std::wstring& dir) {
    std::wstring from = dir;
    from.push_back(L'\0');
    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_DELETE;
    op.pFrom = from.c_str();
    op.fFlags = FOF_NO_UI;
    SHFileOperationW(&op);
}

void WriteBytes(const std::wstring& path, const std::string& bytes) {
    std::ofstream out(path, std::ios::binary);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}

bool ReadBytes(const std::wstring& path, std::string& bytes) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

bool FileExists(const std::wstring& path) { return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES; }

std::string Pattern(size_t size) {
    std::string bytes(size, '\0');
    for (size_t i = 0; i < size; ++i) bytes[i] = static_cast<char>((i * 131 + 7) & 0xff);
    return bytes;
}

std::string Utf8Of(const std::wstring& wide) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.c_str(), static_cast<int>(wide.size()), out.data(), n, nullptr, nullptr);
    return out;
}

FtpError ListAll(keel::net::FtpSession& session, const std::wstring& folder, std::vector<keel::fs::DirEntry>& rows) {
    std::atomic_bool cancel{false};
    return session.Enumerate(
        folder,
        [&](std::vector<keel::fs::DirEntry>&& batch) {
            for (auto& row : batch) rows.push_back(std::move(row));
            return true;
        },
        cancel);
}

const keel::fs::DirEntry* FindRow(const std::vector<keel::fs::DirEntry>& rows, const std::wstring& name) {
    for (const auto& row : rows)
        if (row.name == name) return &row;
    return nullptr;
}

// ---- login, MLSD, LIST fallback -------------------------------------------------------------

void TestLoginAndMlsd() {
    FakeFtpServer server;
    Check(server.Start(), "server start");
    server.AddDir("/docs");
    server.AddFile("/readme.txt", "alpha");
    server.AddFile("/my file.txt", "x");
    server.AddFile(Utf8Of(L"/\u4e2d\u6587\u540d.txt"), "zz");
    auto session = MakeSession(server);

    std::vector<keel::fs::DirEntry> rows;
    Check(ListAll(*session, Pp({}), rows) == FtpError::None, "mlsd list ok");
    Check(rows.size() == 4, "mlsd row count");
    const auto* readme = FindRow(rows, L"readme.txt");
    Check(readme && !readme->is_dir && readme->size == 5, "mlsd file size");
    const auto* docs = FindRow(rows, L"docs");
    Check(docs && docs->is_dir, "mlsd dir flag");
    Check(FindRow(rows, L"my file.txt") != nullptr, "mlsd name with space");
    Check(FindRow(rows, L"\u4e2d\u6587\u540d.txt") != nullptr, "mlsd utf-8 name");
    Check(readme && readme->full_path == Pp({L"readme.txt"}), "mlsd full_path is keel:ftp:");
    Check(server.Logins() == 1, "list logs in once");
    Check(server.FindCommand("MLSD") >= 0, "MLSD issued");
    Check(server.FindCommand("LIST") < 0, "no LIST when MLSD works");
    Check(server.FindCommand("OPTS UTF8 ON") >= 0, "OPTS UTF8 ON requested");

    rows.clear();
    Check(ListAll(*session, Pp({L"docs"}), rows) == FtpError::None && rows.empty(), "empty subfolder lists no rows");
    rows.clear();
    Check(ListAll(*session, Pp({L"missing"}), rows) != FtpError::None, "missing folder fails");

    // Regression: a subfolder must be listed, not its parent (URL needs a trailing slash).
    server.AddFile("/docs/inner.txt", "i");
    rows.clear();
    Check(ListAll(*session, Pp({L"docs"}), rows) == FtpError::None && rows.size() == 1 && rows[0].name == L"inner.txt",
          "subfolder lists its own entries");
}

void TestAuthFailure() {
    FakeFtpServer server;
    server.Start();
    server.AddFile("/a.txt", "a");
    auto session = MakeSession(server, L"wrong");
    std::vector<keel::fs::DirEntry> rows;
    Check(ListAll(*session, Pp({}), rows) == FtpError::AuthFailed, "bad password maps to AuthFailed");
    Check(rows.empty(), "bad password yields no rows");
    Check(server.Logins() == 0 && server.FailedLogins() >= 1, "server saw rejected login");
}

void TestListFallback() {
    FakeFtpServer server;
    server.Start();
    server.SetMlsdEnabled(false);
    server.AddDir("/docs");
    server.AddFile("/readme.txt", "alpha");
    server.AddFile("/note.md", "0123456789");
    server.AddFile("/my file.txt", "x");
    auto session = MakeSession(server);

    std::vector<keel::fs::DirEntry> rows;
    Check(ListAll(*session, Pp({}), rows) == FtpError::None, "LIST fallback ok");
    const int mlsd = server.FindCommand("MLSD");
    const int list = server.FindCommand("LIST");
    Check(mlsd >= 0 && list > mlsd, "MLSD tried before LIST");
    Check(rows.size() == 4, "LIST row count");
    const auto* note = FindRow(rows, L"note.md");
    Check(note && !note->is_dir && note->size == 10, "LIST file size");
    const auto* docs = FindRow(rows, L"docs");
    Check(docs && docs->is_dir, "LIST dir flag");
    Check(FindRow(rows, L"my file.txt") != nullptr, "UNIX LIST name with space");
    Check(note && note->full_path == Pp({L"note.md"}), "LIST full_path");
}

void TestUnixSymlinkList() {
    FakeFtpServer server;
    server.Start();
    server.SetMlsdEnabled(false);
    server.AddFile("/readme.txt", "alpha");
    server.AddSymlink("/latest", "readme.txt");
    auto session = MakeSession(server);
    std::vector<keel::fs::DirEntry> rows;
    Check(ListAll(*session, Pp({}), rows) == FtpError::None, "symlink LIST ok");
    Check(rows.size() == 2, "symlink LIST row count");
    const auto* link = FindRow(rows, L"latest");
    Check(link && !link->is_dir, "symlink shows as a file row without the target suffix");
}

// Windows FTP Service / IIS: MLSD unsupported, LIST is DOS dated lines.
// User symptom: login/probe succeeds, folder opens empty.
void TestDosListFallback() {
    FakeFtpServer server;
    server.Start();
    server.SetMlsdEnabled(false);
    server.SetDosListEnabled(true);
    server.AddDir("/docs");
    server.AddFile("/readme.txt", "alpha");
    server.AddFile("/note.md", "0123456789");
    server.AddFile("/my file.txt", "x");
    auto session = MakeSession(server);

    std::vector<keel::fs::DirEntry> rows;
    Check(ListAll(*session, Pp({}), rows) == FtpError::None, "DOS LIST fallback ok");
    Check(server.FindCommand("MLSD") >= 0 && server.FindCommand("LIST") > server.FindCommand("MLSD"),
          "DOS path still tries MLSD then LIST");
    Check(rows.size() == 4, "DOS LIST row count");
    const auto* note = FindRow(rows, L"note.md");
    Check(note && !note->is_dir && note->size == 10, "DOS LIST file size");
    const auto* docs = FindRow(rows, L"docs");
    Check(docs && docs->is_dir, "DOS LIST dir flag");
    Check(FindRow(rows, L"my file.txt") != nullptr, "DOS LIST name with space");
    Check(note && note->full_path == Pp({L"note.md"}), "DOS LIST full_path");
}

// ---- UTF-8 and code page ----------------------------------------------------------------------

void TestUtf8AndCodePage() {
    const std::wstring dir = TempDir();
    {
        FakeFtpServer server;
        server.Start();
        const std::wstring name = L"\u4e2d\u6587.txt";
        server.AddFile("/" + Utf8Of(name), "utf8-body");
        auto session = MakeSession(server);
        std::atomic_bool cancel{false};
        const std::wstring local = dir + L"\\dl.txt";
        Check(session->Download(Pp({name}), local, cancel) == FtpError::None, "download utf-8 name");
        std::string body;
        Check(ReadBytes(local, body) && body == "utf8-body", "download utf-8 bytes");
        Check(server.FindCommand("RETR " + Utf8Of(name)) >= 0, "RETR path is UTF-8 on the wire");

        const std::wstring up = dir + L"\\up.txt";
        WriteBytes(up, "from-pc");
        const std::wstring up_name = L"\u4e0a\u4f20.txt";
        Check(session->Upload(up, Pp({up_name}), cancel) == FtpError::None, "upload utf-8 name");
        std::string stored;
        Check(server.GetFile("/" + Utf8Of(up_name), stored) && stored == "from-pc", "server stored utf-8 name");
    }
    {
        // Server without UTF-8: OPTS fails (501) but the '*' prefix keeps the session usable.
        FakeFtpServer server;
        server.Start();
        server.SetUtf8Enabled(false);
        server.AddFile("/plain.txt", "p");
        auto session = MakeSession(server);
        std::vector<keel::fs::DirEntry> rows;
        Check(ListAll(*session, Pp({}), rows) == FtpError::None && rows.size() == 1,
              "list works when OPTS UTF8 is refused");
    }
    {
        // Names in the ANSI code page: strict UTF-8 fails, fall back to CP_ACP.
        const std::wstring name = L"caf\u00e9.txt";
        BOOL lossy = FALSE;
        char ansi[64]{};
        const int len = WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, name.c_str(), static_cast<int>(name.size()), ansi,
                                            sizeof(ansi), nullptr, &lossy);
        if (len > 0 && !lossy) {
            FakeFtpServer server;
            server.Start();
            server.SetUtf8Enabled(false);
            const std::string ansi_name(ansi, static_cast<size_t>(len));
            server.AddFile("/" + ansi_name, "c");
            auto session = MakeSession(server);
            std::vector<keel::fs::DirEntry> rows;
            Check(ListAll(*session, Pp({}), rows) == FtpError::None, "code page list ok");
            Check(rows.size() == 1 && rows[0].name == name, "code page name decoded via CP_ACP");
            std::wstring learned;
            const bool learned_ansi = session->TakeEncodingLearned(learned);
            // On a UTF-8 system ACP, café bytes are also valid UTF-8 so learning may not fire.
            if (learned_ansi) {
                Check(learned == keel::net::kFtpEncodingAnsi, "learned encoding is ansi");
                Check(session->WireEncoding() == keel::net::kFtpEncodingAnsi, "session keeps ansi encoding");
            }
            // Force ansi wire encoding and assert RETR uses ACP bytes (not UTF-8).
            auto ansi_conn = MakeConn(server);
            ansi_conn.encoding = keel::net::kFtpEncodingAnsi;
            auto ansi_session = keel::net::MakeCurlFtpSession(ansi_conn, L"secret");
            std::atomic_bool cancel{false};
            const std::wstring local = dir + L"\\ansi-dl.txt";
            Check(ansi_session->Download(Pp({name}), local, cancel) == FtpError::None,
                  "download ACP-named file with ansi wire encoding");
            std::string body;
            Check(ReadBytes(local, body) && body == "c", "ACP download bytes");
            Check(server.FindCommand("RETR " + ansi_name) >= 0, "RETR path uses ACP bytes on the wire");
            const std::string utf8_name = keel::net::EncodeFtpWide(name, keel::net::kFtpEncodingUtf8);
            if (utf8_name != ansi_name)
                Check(server.FindCommand("RETR " + utf8_name) < 0, "RETR did not use UTF-8 for ansi connection");
        } else {
            std::printf("note: ANSI code page cannot represent test name; code page case skipped\n");
        }
        // Invalid UTF-8 single byte must fall back to ACP and mark ansi.
        {
            bool used = false;
            const char raw[] = {'\xE9'};
            const std::wstring decoded =
                keel::net::DecodeFtpBytes(std::string_view(raw, 1), keel::net::kFtpEncodingUtf8, &used);
            Check(used && !decoded.empty(), "invalid UTF-8 name falls back to ACP and marks ansi");
            const std::string again = keel::net::EncodeFtpWide(decoded, keel::net::kFtpEncodingAnsi);
            Check(!again.empty(), "ansi encode of ACP-decoded name is non-empty");
        }
    }
    RemoveTree(dir);
}

// ---- one login per operation ----------------------------------------------------------------

void TestLoginPerOperation() {
    const std::wstring dir = TempDir();
    FakeFtpServer server;
    server.Start();
    server.AddFile("/data.bin", Pattern(2048));
    auto session = MakeSession(server);
    std::atomic_bool cancel{false};

    std::vector<keel::fs::DirEntry> rows;
    int before = server.Logins();
    Check(ListAll(*session, Pp({}), rows) == FtpError::None, "op login: list");
    Check(server.Logins() == before + 1, "LIST is one login");

    before = server.Logins();
    Check(session->Download(Pp({L"data.bin"}), dir + L"\\d.bin", cancel) == FtpError::None, "op login: RETR");
    Check(server.Logins() == before + 1, "RETR is one login");

    WriteBytes(dir + L"\\u.bin", "up");
    before = server.Logins();
    Check(session->Upload(dir + L"\\u.bin", Pp({L"u.bin"}), cancel) == FtpError::None, "op login: STOR");
    Check(server.Logins() == before + 1, "STOR is one login");

    const auto log = server.Log();
    const int mlsd = server.FindCommand("MLSD");
    const int retr = server.FindCommand("RETR");
    const int stor = server.FindCommand("STOR");
    Check(mlsd >= 0 && retr >= 0 && stor >= 0, "commands logged");
    if (mlsd >= 0 && retr >= 0 && stor >= 0) {
        Check(log[mlsd].conn != log[retr].conn && log[retr].conn != log[stor].conn && log[mlsd].conn != log[stor].conn,
              "LIST/RETR/STOR use distinct control connections");
    }
    RemoveTree(dir);
}

// ---- progress ------------------------------------------------------------------------------

void TestProgress() {
    const std::wstring dir = TempDir();
    FakeFtpServer server;
    server.Start();
    const std::string payload = Pattern(1500 * 1024);
    server.AddFile("/big.bin", payload);
    auto session = MakeSession(server);
    std::atomic_bool cancel{false};

    {
        std::vector<uint64_t> done;
        uint64_t last_total = 0;
        const std::wstring local = dir + L"\\big.bin";
        const auto error = session->DownloadWithProgress(Pp({L"big.bin"}), local, cancel,
                                                        [&](uint64_t d, uint64_t t) {
                                                            done.push_back(d);
                                                            last_total = t;
                                                        });
        Check(error == FtpError::None, "download with progress ok");
        std::string got;
        Check(ReadBytes(local, got) && got == payload, "download progress payload intact");
        Check(!done.empty(), "download progress callback fired");
        Check(std::is_sorted(done.begin(), done.end()), "download progress never goes backwards");
        Check(!done.empty() && done.back() == payload.size() && last_total == payload.size(),
              "download progress ends at full size");
    }
    {
        std::vector<uint64_t> done;
        uint64_t last_total = 0;
        const std::wstring local = dir + L"\\up.bin";
        WriteBytes(local, payload);
        const auto error = session->UploadWithProgress(local, Pp({L"up.bin"}), cancel, [&](uint64_t d, uint64_t t) {
            done.push_back(d);
            last_total = t;
        });
        Check(error == FtpError::None, "upload with progress ok");
        std::string stored;
        Check(server.GetFile("/up.bin", stored) && stored == payload, "upload progress payload intact");
        Check(!done.empty() && std::is_sorted(done.begin(), done.end()), "upload progress monotonic");
        Check(!done.empty() && done.back() == payload.size() && last_total == payload.size(),
              "upload progress ends at full size");
    }
    RemoveTree(dir);
}

// ---- RNFR/RNTO, MKD, DELE ---------------------------------------------------------------------

void TestQuoteCommands() {
    FakeFtpServer server;
    server.Start();
    server.AddFile("/old.txt", "o");
    server.AddFile("/gone.txt", "g");
    auto session = MakeSession(server);
    std::atomic_bool cancel{false};
    std::string reply;

    Check(session->Quote({"RNFR /old.txt", "RNTO /new.txt"}, reply, cancel) == FtpError::None, "rename quote ok");
    Check(server.Exists("/new.txt") && !server.Exists("/old.txt"), "rename applied");
    const int rnfr = server.FindCommand("RNFR");
    const int rnto = server.FindCommand("RNTO");
    const auto log = server.Log();
    Check(rnfr >= 0 && rnto > rnfr && log[rnfr].conn == log[rnto].conn, "RNFR then RNTO on one connection");

    Check(session->Quote({"MKD /made"}, reply, cancel) == FtpError::None, "mkdir quote ok");
    Check(server.Exists("/made"), "mkdir applied");
    Check(session->Quote({"DELE /gone.txt"}, reply, cancel) == FtpError::None, "dele quote ok");
    Check(!server.Exists("/gone.txt"), "dele applied");
    Check(session->Quote({"RNFR /nope.txt", "RNTO /x.txt"}, reply, cancel) != FtpError::None, "rename of missing file fails");
}

// ---- per-host queue (max 2) ----------------------------------------------------------------------

struct AsyncOp {
    std::atomic_bool cancel{false};
    std::atomic_bool done{false};
    std::atomic<FtpError> result{FtpError::Failed};
    std::thread thread;
};

void StartDownload(AsyncOp& op, keel::net::FtpSession& session, const std::wstring& remote, const std::wstring& local) {
    op.thread = std::thread([&op, &session, remote, local] {
        op.result = session.Download(remote, local, op.cancel);
        op.done = true;
    });
}

void TestHostQueue() {
    const std::wstring dir = TempDir();
    FakeFtpServer server;
    server.Start();
    server.AddFile("/a.bin", Pattern(200 * 1024));
    server.AddDir("/docs");
    auto session = MakeSession(server);
    server.HoldTransfers(true);

    AsyncOp ops[3];
    StartDownload(ops[0], *session, Pp({L"a.bin"}), dir + L"\\0.bin");
    StartDownload(ops[1], *session, Pp({L"a.bin"}), dir + L"\\1.bin");
    Check(WaitFor([&] { return server.HeldAtGate() == 2; }, 5000), "two transfers reach the server");

    StartDownload(ops[2], *session, Pp({L"a.bin"}), dir + L"\\2.bin");
    // A list also needs a slot and must queue behind the two transfers.
    AsyncOp list_op;
    std::atomic<int> list_rows{0};
    list_op.thread = std::thread([&] {
        list_op.result = session->Enumerate(
            Pp({}),
            [&](std::vector<keel::fs::DirEntry>&& batch) {
                list_rows += static_cast<int>(batch.size());
                return true;
            },
            list_op.cancel);
        list_op.done = true;
    });

    SleepMs(500);
    Check(!ops[2].done && !list_op.done, "third perform and list wait in the queue");
    Check(server.Logins() == 2, "queued operations have not logged in");
    Check(server.ActiveTransfers() == 2, "exactly two transfers in flight");

    // Another host:port is independent while this one is saturated.
    {
        FakeFtpServer other;
        other.Start();
        other.AddFile("/o.txt", "o");
        auto other_session = MakeSession(other);
        const auto start = std::chrono::steady_clock::now();
        std::vector<keel::fs::DirEntry> rows;
        Check(ListAll(*other_session, Pp({}), rows) == FtpError::None && rows.size() == 1,
              "other host lists while first host is saturated");
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
        Check(ms < 3000, "other host is not delayed by the queue");
    }

    server.HoldTransfers(false);
    for (auto& op : ops) op.thread.join();
    list_op.thread.join();
    for (int i = 0; i < 3; ++i) Check(ops[i].result == FtpError::None, "queued download completes");
    Check(list_op.result == FtpError::None && list_rows == 2, "queued list completes");
    Check(server.MaxActiveTransfers() <= 2, "never more than two transfers at once");
    Check(server.Logins() == 4, "all four operations eventually logged in");
    for (int i = 0; i < 3; ++i) {
        std::string body;
        Check(ReadBytes(dir + L"\\" + std::to_wstring(i) + L".bin", body) && body.size() == 200 * 1024,
              "queued download wrote the full file");
    }
    RemoveTree(dir);
}

void TestCancelWhileQueued() {
    const std::wstring dir = TempDir();
    FakeFtpServer server;
    server.Start();
    server.AddFile("/a.bin", Pattern(100 * 1024));
    auto session = MakeSession(server);
    server.HoldTransfers(true);

    AsyncOp ops[3];
    StartDownload(ops[0], *session, Pp({L"a.bin"}), dir + L"\\0.bin");
    StartDownload(ops[1], *session, Pp({L"a.bin"}), dir + L"\\1.bin");
    Check(WaitFor([&] { return server.HeldAtGate() == 2; }, 5000), "queue test: two held");
    StartDownload(ops[2], *session, Pp({L"a.bin"}), dir + L"\\2.bin");
    SleepMs(200);
    const auto start = std::chrono::steady_clock::now();
    ops[2].cancel = true;
    Check(WaitFor([&] { return ops[2].done.load(); }, 2000), "queued op returns after cancel");
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    Check(ms < 1000, "queued cancel is prompt");
    Check(ops[2].result == FtpError::Cancelled, "queued op reports Cancelled");
    Check(server.Logins() == 2, "cancelled queued op never logged in");
    Check(!FileExists(dir + L"\\2.bin"), "cancelled queued op left no local file");

    server.HoldTransfers(false);
    ops[0].thread.join();
    ops[1].thread.join();
    ops[2].thread.join();
    Check(ops[0].result == FtpError::None && ops[1].result == FtpError::None, "running ops finish after release");
    RemoveTree(dir);
}

// ---- cancel mid transfer (curl_multi_remove_handle) -----------------------------------------------

void TestCancelMidTransfer() {
    const std::wstring dir = TempDir();
    FakeFtpServer server;
    server.Start();
    server.AddFile("/big.bin", Pattern(4 * 1024 * 1024));
    auto session = MakeSession(server);

    {
        server.HoldTransfers(true);
        AsyncOp op;
        const std::wstring local = dir + L"\\big.bin";
        StartDownload(op, *session, Pp({L"big.bin"}), local);
        Check(WaitFor([&] { return server.HeldAtGate() == 1; }, 5000), "download parked mid-transfer");
        const auto start = std::chrono::steady_clock::now();
        op.cancel = true;
        Check(WaitFor([&] { return op.done.load(); }, 3000), "download returns after cancel");
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
        Check(ms < 1500, "download cancel is prompt");
        op.thread.join();
        Check(op.result == FtpError::Cancelled, "download reports Cancelled");
        Check(!FileExists(local), "cancelled download removes partial local file");
        server.HoldTransfers(false);
        Check(WaitFor([&] { return server.ActiveTransfers() == 0; }, 3000), "server transfer ended after remove_handle");
    }
    {
        server.HoldTransfers(true);
        const std::wstring local = dir + L"\\src.bin";
        WriteBytes(local, Pattern(16 * 1024 * 1024));
        AsyncOp op;
        op.thread = std::thread([&] {
            op.result = session->Upload(local, Pp({L"dst.bin"}), op.cancel);
            op.done = true;
        });
        Check(WaitFor([&] { return server.HeldAtGate() == 1; }, 5000), "upload parked mid-transfer");
        SleepMs(200);
        Check(!op.done, "upload is blocked while the server stalls");
        op.cancel = true;
        Check(WaitFor([&] { return op.done.load(); }, 3000), "upload returns after cancel");
        op.thread.join();
        Check(op.result == FtpError::Cancelled, "upload reports Cancelled");
        Check(FileExists(local), "cancelled upload keeps the local source file");
        server.HoldTransfers(false);
        Check(WaitFor([&] { return server.ActiveTransfers() == 0; }, 3000), "server upload ended after remove_handle");
    }
    {
        // Cancel freed the host slots: new operations start immediately.
        std::vector<keel::fs::DirEntry> rows;
        Check(ListAll(*session, Pp({}), rows) == FtpError::None, "slot released after cancel");
    }
    RemoveTree(dir);
}

// ---- stale generation --------------------------------------------------------------------------

void TestStaleListing() {
    FakeFtpServer server;
    server.Start();
    server.AddDir("/old");
    server.AddFile("/old/stale.txt", "s");
    server.AddDir("/new");
    server.AddFile("/new/fresh.txt", "f");
    auto session = MakeSession(server);

    std::atomic<uint64_t> generation{1};
    std::vector<std::wstring> shown; // what the UI would display
    std::mutex shown_mutex;
    auto make_sink = [&](uint64_t gen) {
        return [&, gen](std::vector<keel::fs::DirEntry>&& batch) {
            if (generation.load() != gen) return false; // stale: drop like the app worker
            std::lock_guard<std::mutex> lock(shown_mutex);
            for (auto& row : batch) shown.push_back(row.name);
            return true;
        };
    };

    server.HoldTransfers(true);
    AsyncOp stale;
    stale.thread = std::thread([&] {
        stale.result = session->Enumerate(Pp({L"old"}), make_sink(1), stale.cancel);
        stale.done = true;
    });
    Check(WaitFor([&] { return server.HeldAtGate() == 1; }, 5000), "stale listing parked on the server");

    generation = 2;
    stale.cancel = true;
    server.HoldTransfers(false);
    Check(WaitFor([&] { return stale.done.load(); }, 3000), "stale listing ends after navigation");
    stale.thread.join();
    Check(stale.result == FtpError::Cancelled, "stale listing is Cancelled");

    std::atomic_bool fresh_cancel{false};
    const FtpError fresh = session->Enumerate(Pp({L"new"}), make_sink(2), fresh_cancel);
    Check(fresh == FtpError::None, "new generation lists");
    std::lock_guard<std::mutex> lock(shown_mutex);
    Check(shown.size() == 1 && shown[0] == L"fresh.txt", "old listing never overwrites the new one");
}

// ---- undo: RETR before DELE, payload under ftp-undo ------------------------------------------------

std::wstring LocalAppDataKeel(const wchar_t* leaf) {
    PWSTR local = nullptr;
    std::wstring path;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local)) && local) {
        path = local;
        CoTaskMemFree(local);
        path += L"\\Keel\\";
        path += leaf;
    }
    return path;
}

void TestUndoCommandOrder() {
    const wchar_t* undo_id = L"feedfacecafe";
    FakeFtpServer server;
    server.Start();
    const std::string body = "undo-me-payload";
    server.AddFile("/victim.txt", body);
    auto session = MakeSession(server, L"secret", undo_id);

    auto& registry = keel::app::FtpRegistry::Instance();
    registry.Start();
    registry.SetSessionForTest(session.get());

    std::atomic_bool cancel{false};
    std::vector<std::pair<std::wstring, std::wstring>> payloads;
    const DWORD rc = keel::ops::FtpDeleteOne(Pp({L"victim.txt"}, undo_id), true, cancel, &payloads);
    registry.SetSessionForTest(nullptr);

    Check(rc == ERROR_SUCCESS, "undoable delete succeeds");
    Check(!server.Exists("/victim.txt"), "file deleted on the server");
    const int retr = server.FindCommand("RETR victim.txt");
    const int dele = server.FindCommand("DELE");
    Check(retr >= 0 && dele >= 0, "RETR and DELE both issued");
    Check(retr >= 0 && dele > retr, "RETR comes before DELE");
    Check(server.FindCommand("DELE", 0) == server.FindCommand("DELE", std::max(retr, 0)), "no DELE before the backup RETR");
    const auto log = server.Log();
    if (retr >= 0 && dele >= 0) Check(log[retr].conn != log[dele].conn, "RETR and DELE are separate logins");

    Check(payloads.size() == 1, "one undo payload");
    const std::wstring& payload = payloads.empty() ? std::wstring{} : payloads[0].second;
    Check(payload.find(L"\\ftp-undo\\") != std::wstring::npos, "payload lives under ftp-undo");
    Check(payload.find(L"\\ftp-cache\\") == std::wstring::npos, "payload is not under ftp-cache");
    std::string saved;
    Check(ReadBytes(payload, saved) && saved == body, "undo payload holds the original bytes");

    // Test-only fixture id: remove what the run created, nothing else.
    const std::wstring undo_dir = LocalAppDataKeel(L"ftp-undo\\feedfacecafe");
    if (!undo_dir.empty()) RemoveTree(undo_dir);
}

// 测试连接 / connect dialog: one login + PWD, the server's reply on failure (design 7.2, 11).
void TestProbeConnection() {
    FakeFtpServer server;
    server.Start();
    std::atomic_bool cancel{false};
    const auto conn = MakeConn(server);

    const auto ok = keel::net::ProbeFtpConnection(conn, L"secret", cancel);
    Check(ok.error == FtpError::None, "probe with the right password succeeds");
    Check(ok.current_dir == L"/", "probe reports the PWD answer");
    Check(!ok.cert_untrusted, "plain FTP never reports an untrusted certificate");
    const int pwd = server.FindCommand("PWD");
    Check(pwd >= 0, "probe sent PWD");

    const auto bad = keel::net::ProbeFtpConnection(conn, L"wrong", cancel);
    Check(bad.error == FtpError::AuthFailed, "probe with a wrong password is AuthFailed");
    Check(bad.server_reply.find(L"530") != std::wstring::npos, "probe shows the server's 530 reply");

    cancel.store(true);
    Check(keel::net::ProbeFtpConnection(conn, L"secret", cancel).error == FtpError::Cancelled,
          "probe honours cancel");
}

std::wstring ReadWhole(const std::wstring& path) {
    std::ifstream in(std::filesystem::path(path), std::ios::binary);
    std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return std::wstring(bytes.begin(), bytes.end());  // ASCII is enough to look for ids / passwords
}

// Saved connections: record + credential + session password lifecycle (design 7.1, 7.2).
void TestRegistryConnections() {
    using keel::app::FtpOpenState;
    using keel::app::FtpRegistry;
    using keel::app::FtpSaveRequest;
    using keel::app::FtpStatus;

    FakeFtpServer server;
    server.Start();
    server.AddFile("/a.txt", "a");
    const std::wstring dir = TempDir();
    const std::wstring json_path = dir + L"\\ftp_connections.json";
    auto& registry = FtpRegistry::Instance();
    registry.SetSessionForTest(nullptr);
    registry.SetConfigPathForTest(json_path);

    FtpSaveRequest request;
    request.connection = MakeConn(server);
    request.connection.name = L"Local test";
    request.password = L"secret";
    request.remember_password = false;
    const std::wstring id = registry.SaveConnection(request);
    Check(id.size() == 12, "SaveConnection returns a 12 digit id");
    Check(registry.List().size() == 1, "record listed");
    Check(registry.Status(id) == FtpStatus::NotConnected, "fresh connection is 未连接");
    Check(!registry.HasSavedPassword(id), "password not remembered: nothing in the credential store");
    Check(registry.OpenState(Pp({}, id.c_str())) == FtpOpenState::Ready, "session password makes it ready");
    Check(ReadWhole(json_path).find(L"secret") == std::wstring::npos, "JSON has no password");

    std::vector<keel::fs::DirEntry> rows;
    Check(registry.ListFolder(Pp({}, id.c_str()), rows, nullptr) == FtpError::None && rows.size() == 1,
          "list through the session password");
    Check(registry.Status(id) == FtpStatus::Online, "successful list marks 在线");

    registry.Disconnect(id);
    Check(registry.Status(id) == FtpStatus::NotConnected, "断开 returns to 未连接");
    Check(registry.OpenState(Pp({}, id.c_str())) == FtpOpenState::NeedsConnect,
          "unremembered password is gone after 断开");
    Check(registry.OpenState(Pp({}, L"ffffffffffff")) == FtpOpenState::Missing, "unknown id is Missing");

    // Wrong password: 失败.
    request.password = L"wrong";
    request.replace_id = id;
    registry.SaveConnection(request);
    rows.clear();
    Check(registry.ListFolder(Pp({}, id.c_str()), rows, nullptr) == FtpError::AuthFailed, "wrong password lists as AuthFailed");
    Check(registry.Status(id) == FtpStatus::Failed, "failed login marks 失败");

    // Remember the password, then edit the user: a new identity, the old record and credential go.
    request.password = L"secret";
    request.remember_password = true;
    request.replace_id = id;
    Check(registry.SaveConnection(request) == id, "same identity keeps the id");
    Check(registry.HasSavedPassword(id), "remember password writes the credential");
    registry.Disconnect(id);
    Check(registry.OpenState(Pp({}, id.c_str())) == FtpOpenState::Ready, "saved credential keeps it ready after 断开");
    Check(ReadWhole(json_path).find(L"secret") == std::wstring::npos, "JSON still has no password");

    request.connection.user = L"other";
    request.password = L"secret";
    request.replace_id = id;
    const std::wstring renamed = registry.SaveConnection(request);
    Check(renamed != id && renamed.size() == 12, "changing the user is a new connection id");
    Check(!registry.Find(id).has_value() && registry.Find(renamed).has_value(), "old record replaced");
    Check(!registry.HasSavedPassword(id), "old credential deleted");

    request.connection.pin_sha256 = L"AbCdEfGhIjKlMnOpQrStUvWxYz0123456789+/AbCdE=";
    request.replace_id = renamed;
    registry.SaveConnection(request);
    Check(ReadWhole(json_path).find(L"AbCdEfGhIjKlMnOpQrStUvWxYz0123456789+/AbCdE=") != std::wstring::npos,
          "pin_sha256 is written to the JSON");

    Check(registry.Remove(renamed), "Remove deletes the record");
    Check(!registry.HasSavedPassword(renamed), "Remove deletes the credential");
    const std::wstring after = ReadWhole(json_path);
    Check(after.find(renamed) == std::wstring::npos && after.find(L"AbCdEf") == std::wstring::npos,
          "Remove deletes the id and the pin from the JSON");
    Check(registry.List().empty(), "nothing left");

    // Anonymous: never a credential.
    FtpSaveRequest anon;
    anon.connection = MakeConn(server);
    anon.connection.anonymous = true;
    anon.connection.user = L"whatever";
    anon.password = L"ignored";
    anon.remember_password = true;
    const std::wstring anon_id = registry.SaveConnection(anon);
    Check(!registry.HasSavedPassword(anon_id), "anonymous connection stores no credential");
    Check(registry.Find(anon_id) && registry.Find(anon_id)->user == L"anonymous", "anonymous user name is fixed");
    Check(registry.OpenState(Pp({}, anon_id.c_str())) == FtpOpenState::Ready, "anonymous is always ready");
    registry.Remove(anon_id);

    // 测试连接 through the registry uses the session / saved password when the field is empty.
    FtpSaveRequest saved;
    saved.connection = MakeConn(server);
    saved.password = L"secret";
    saved.remember_password = false;
    const std::wstring saved_id = registry.SaveConnection(saved);
    std::atomic_bool cancel{false};
    Check(registry.TestConnection(MakeConn(server), L"", cancel).error == FtpError::None,
          "empty password field reuses the session password");
    registry.Disconnect(saved_id);
    Check(registry.TestConnection(MakeConn(server), L"", cancel).error == FtpError::AuthFailed,
          "no known password: the login is rejected, not guessed");
    Check(registry.TestConnection(MakeConn(server), L"secret", cancel).error == FtpError::None,
          "typed password works");
    registry.Remove(saved_id);

    registry.SetConfigPathForTest(std::wstring());
    RemoveTree(dir);
}

} // namespace

int wmain() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    TestLoginAndMlsd();
    TestAuthFailure();
    TestListFallback();
    TestUnixSymlinkList();
    TestDosListFallback();
    TestUtf8AndCodePage();
    TestLoginPerOperation();
    TestProgress();
    TestQuoteCommands();
    TestHostQueue();
    TestCancelWhileQueued();
    TestCancelMidTransfer();
    TestStaleListing();
    TestUndoCommandOrder();
    TestProbeConnection();
    TestRegistryConnections();
    CoUninitialize();
    std::printf("keel_ftp_server_test: %d passed, %d failed\n", g_passes, g_failures);
    return g_failures == 0 ? 0 : 1;
}
