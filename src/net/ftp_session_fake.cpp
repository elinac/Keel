// ftp_session_fake.cpp - Local folder stands in for an FTP tree (ftp_session.h).
//
//   <root>\<id>\<remote path segments...>
//
// Tests only: built when KEEL_TEST_FAKE_FTP=<root> is set.
#include "ftp_session.h"

#include "ftp_encoding.h"
#include "../fs/ftp_path.h"

#include <windows.h>
#include <shlobj.h>
#include <string>
#include <string_view>
#include <vector>

namespace keel::net {
namespace {

constexpr size_t kFtpBatchSize = 200;

std::wstring LocalDir(const std::wstring& root, const fs::FtpPath& folder) {
    std::wstring local = root + L"\\" + folder.id;
    for (const auto& part : folder.parts) local += L"\\" + part;
    return local;
}

bool IdRootExists(const std::wstring& root, const std::wstring& id) {
    const std::wstring dir = root + L"\\" + id;
    const DWORD attrs = GetFileAttributesW(dir.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY);
}

std::wstring RemotePartsFromQuote(std::string_view remote) {
    if (remote.empty() || remote.front() != '/') return L"";
    std::wstring wide;
    const int chars = MultiByteToWideChar(CP_UTF8, 0, remote.data(), static_cast<int>(remote.size()), nullptr, 0);
    if (chars <= 0) return L"";
    wide.resize(static_cast<size_t>(chars));
    MultiByteToWideChar(CP_UTF8, 0, remote.data(), static_cast<int>(remote.size()), wide.data(), chars);
    std::vector<std::wstring> parts;
    std::wstring segment;
    for (wchar_t c : wide) {
        if (c == L'/') {
            if (!segment.empty()) {
                parts.push_back(std::move(segment));
                segment.clear();
            }
        } else {
            segment += c;
        }
    }
    if (!segment.empty()) parts.push_back(std::move(segment));
    if (parts.empty()) return L"";
    std::wstring tail = parts.front();
    for (size_t i = 1; i < parts.size(); ++i) tail += L"\\" + parts[i];
    return tail;
}

class FakeFtpSession final : public FtpSession {
public:
    explicit FakeFtpSession(std::wstring root) : root_(std::move(root)) {}

    void SetQuoteContext(const std::wstring& keel_anchor) override {
        const auto parsed = fs::ParseFtpPath(keel_anchor);
        quote_id_ = parsed ? parsed->id : std::wstring();
    }

    FtpError Enumerate(const std::wstring& folder, const FtpBatchSink& sink,
                       const std::atomic_bool& cancel) override {
        const auto parsed = fs::ParseFtpPath(folder);
        if (!parsed) return FtpError::NotFound;
        if (!IdRootExists(root_, parsed->id)) return FtpError::NotFound;
        const std::wstring local = LocalDir(root_, *parsed);
        const DWORD folder_attrs = GetFileAttributesW(local.c_str());
        if (folder_attrs == INVALID_FILE_ATTRIBUTES || !(folder_attrs & FILE_ATTRIBUTE_DIRECTORY))
            return FtpError::NotFound;

        WIN32_FIND_DATAW data{};
        HANDLE find = FindFirstFileExW((local + L"\\*").c_str(), FindExInfoBasic, &data, FindExSearchNameMatch,
                                       nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (find == INVALID_HANDLE_VALUE) return FtpError::NotFound;

        std::vector<fs::DirEntry> batch;
        batch.reserve(kFtpBatchSize);
        FtpError result = FtpError::None;
        const auto flush = [&]() {
            if (batch.empty()) return true;
            if (cancel.load()) return false;
            const bool more = sink(std::move(batch));
            batch.clear();
            batch.reserve(kFtpBatchSize);
            return more;
        };
        do {
            if (cancel.load()) {
                result = FtpError::Cancelled;
                break;
            }
            if (wcscmp(data.cFileName, L".") == 0 || wcscmp(data.cFileName, L"..") == 0) continue;
            fs::DirEntry entry;
            entry.name = data.cFileName;
            entry.is_dir = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            entry.attrs = entry.is_dir ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
            if (data.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) entry.attrs |= FILE_ATTRIBUTE_HIDDEN;
            entry.size = entry.is_dir ? 0
                                      : (static_cast<uint64_t>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
            entry.mtime = data.ftLastWriteTime;
            entry.ctime = data.ftCreationTime;
            entry.full_path = fs::FormatFtpPath(fs::FtpChild(*parsed, entry.name));
            batch.push_back(std::move(entry));
            if (batch.size() >= kFtpBatchSize && !flush()) {
                result = cancel.load() ? FtpError::Cancelled : FtpError::None;
                batch.clear();
                break;
            }
        } while (FindNextFileW(find, &data));
        FindClose(find);
        if (result == FtpError::None && !flush() && cancel.load()) result = FtpError::Cancelled;
        if (result == FtpError::Cancelled || cancel.load()) return FtpError::Cancelled;
        return result;
    }

    FtpError Download(const std::wstring& remote_file, const std::wstring& local_path,
                      const std::atomic_bool& cancel) override {
        if (cancel.load()) return FtpError::Cancelled;
        const auto parsed = fs::ParseFtpPath(remote_file);
        if (!parsed || parsed->IsRoot()) return FtpError::NotFound;
        if (!IdRootExists(root_, parsed->id)) return FtpError::NotFound;
        const std::wstring src = LocalDir(root_, *parsed);
        if (!CopyFileW(src.c_str(), local_path.c_str(), FALSE)) return FtpError::Failed;
        return cancel.load() ? FtpError::Cancelled : FtpError::None;
    }

    FtpError Upload(const std::wstring& local_file, const std::wstring& remote_file,
                    const std::atomic_bool& cancel) override {
        if (cancel.load()) return FtpError::Cancelled;
        const auto parsed = fs::ParseFtpPath(remote_file);
        if (!parsed || parsed->IsRoot()) return FtpError::NotFound;
        if (!IdRootExists(root_, parsed->id)) return FtpError::NotFound;
        const std::wstring dest = LocalDir(root_, *parsed);
        const std::wstring parent = dest.substr(0, dest.find_last_of(L'\\'));
        if (!parent.empty()) SHCreateDirectoryExW(nullptr, parent.c_str(), nullptr);
        if (!CopyFileW(local_file.c_str(), dest.c_str(), FALSE)) return FtpError::Failed;
        return cancel.load() ? FtpError::Cancelled : FtpError::None;
    }

    FtpError Quote(const std::vector<std::string>& commands, std::string& server_reply,
                   const std::atomic_bool& cancel) override {
        if (cancel.load()) return FtpError::Cancelled;
        if (quote_id_.empty()) return FtpError::Failed;
        server_reply.clear();
        std::wstring rnfr_local;
        auto local_for_remote = [&](std::string_view remote) -> std::wstring {
            const std::wstring tail = RemotePartsFromQuote(remote);
            if (tail.empty()) return L"";
            return root_ + L"\\" + quote_id_ + L"\\" + tail;
        };
        for (const std::string& command : commands) {
            if (cancel.load()) return FtpError::Cancelled;
            if (command.rfind("RNFR ", 0) == 0) {
                rnfr_local = local_for_remote(command.substr(5));
                if (rnfr_local.empty() || GetFileAttributesW(rnfr_local.c_str()) == INVALID_FILE_ATTRIBUTES)
                    return FtpError::NotFound;
                server_reply += "350 Accepted\r\n";
            } else if (command.rfind("RNTO ", 0) == 0) {
                const std::wstring dest = local_for_remote(command.substr(5));
                if (rnfr_local.empty() || dest.empty()) return FtpError::Failed;
                const std::wstring dest_parent = dest.substr(0, dest.find_last_of(L'\\'));
                if (!dest_parent.empty()) SHCreateDirectoryExW(nullptr, dest_parent.c_str(), nullptr);
                if (!MoveFileW(rnfr_local.c_str(), dest.c_str())) return FtpError::Failed;
                rnfr_local.clear();
                server_reply += "250 RNTO complete\r\n";
            } else if (command.rfind("DELE ", 0) == 0) {
                const std::wstring path = local_for_remote(command.substr(5));
                if (path.empty() || !DeleteFileW(path.c_str())) return FtpError::Failed;
                server_reply += "250 DELE complete\r\n";
            } else if (command.rfind("RMD ", 0) == 0) {
                const std::wstring path = local_for_remote(command.substr(4));
                if (path.empty() || !RemoveDirectoryW(path.c_str())) return FtpError::Failed;
                server_reply += "250 RMD complete\r\n";
            } else if (command.rfind("MKD ", 0) == 0) {
                const std::wstring path = local_for_remote(command.substr(4));
                if (path.empty() || SHCreateDirectoryExW(nullptr, path.c_str(), nullptr) != ERROR_SUCCESS)
                    return FtpError::Failed;
                server_reply += "257 MKD complete\r\n";
            } else {
                return FtpError::Failed;
            }
        }
        return cancel.load() ? FtpError::Cancelled : FtpError::None;
    }

private:
    std::wstring root_;
    std::wstring quote_id_;
};

} // namespace

std::string FtpSession::EncodeRemoteAbsolute(std::wstring_view abs) const {
    return EncodeFtpAbsolutePath(abs, WireEncoding());
}

std::unique_ptr<FtpSession> MakeFakeFtpSession(const std::wstring& root) {
    return std::make_unique<FakeFtpSession>(root);
}

} // namespace keel::net