// ftp_session.h - Remote FTP folder listing (libcurl or fake test backend).
#pragma once
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "../app/ftp_connections.h"
#include "../fs/fs_enum.h"

namespace keel::net {

enum class FtpError : uint8_t { None, NotFound, AuthFailed, Cancelled, Failed, TimedOut };

using FtpBatchSink = std::function<bool(std::vector<keel::fs::DirEntry>&& batch)>;
// total == 0 means unknown.
using FtpProgressSink = std::function<void(uint64_t done, uint64_t total)>;

class FtpSession {
public:
    virtual ~FtpSession() = default;
    // folder is a keel:ftp: path; DirEntry::full_path uses FormatFtpPath.
    virtual FtpError Enumerate(const std::wstring& folder, const FtpBatchSink& sink,
                               const std::atomic_bool& cancel) = 0;
    // Future transfer/quote hooks (default: not implemented yet).
    virtual FtpError Download(const std::wstring& /*remote_file*/, const std::wstring& /*local_path*/,
                              const std::atomic_bool& /*cancel*/) {
        return FtpError::Failed;
    }
    virtual FtpError Upload(const std::wstring& /*local_file*/, const std::wstring& /*remote_file*/,
                            const std::atomic_bool& /*cancel*/) {
        return FtpError::Failed;
    }
    // Same as Download/Upload but reports byte progress; the default ignores progress.
    virtual FtpError DownloadWithProgress(const std::wstring& remote_file, const std::wstring& local_path,
                                          const std::atomic_bool& cancel, const FtpProgressSink& /*progress*/) {
        return Download(remote_file, local_path, cancel);
    }
    virtual FtpError UploadWithProgress(const std::wstring& local_file, const std::wstring& remote_file,
                                        const std::atomic_bool& cancel, const FtpProgressSink& /*progress*/) {
        return Upload(local_file, remote_file, cancel);
    }
    virtual FtpError Quote(const std::vector<std::string>& /*commands*/, std::string& /*server_reply*/,
                           const std::atomic_bool& /*cancel*/) {
        return FtpError::Failed;
    }
    // Fake backend maps RNFR paths to root\\<id>; set from a keel:ftp: anchor path.
    virtual void SetQuoteContext(const std::wstring& /*keel_anchor*/) {}
    // Wire encoding for remote paths (utf8 / ansi). Learned ANSI after a listing decode.
    virtual std::wstring WireEncoding() const { return L"utf8"; }
    // Absolute FTP path "/a/b" as on-the-wire bytes for RETR/STOR/QUOTE.
    virtual std::string EncodeRemoteAbsolute(std::wstring_view abs) const;
    // True once after Enumerate learns ansi; caller should persist and refresh the session.
    virtual bool TakeEncodingLearned(std::wstring& /*out_encoding*/) { return false; }
};

// One login + PWD against a connection record (the connect dialog's 测试连接 and sign-in check).
// Blocking: call from a worker thread. The password is only used for this call.
struct FtpProbeResult {
    FtpError error = FtpError::Failed;
    // TLS verification failed (or the saved pin no longer matches): cert_pin_sha256 is the
    // server's public-key SHA-256 (base64, the value of FtpConnection::pin_sha256) to show the user.
    bool cert_untrusted = false;
    bool cert_pin_mismatch = false;
    std::wstring cert_pin_sha256;
    std::wstring server_reply;  // last 4xx/5xx reply, else libcurl's message
    std::wstring current_dir;   // PWD on success
};
FtpProbeResult ProbeFtpConnection(const keel::app::FtpConnection& conn, const std::wstring& password,
                                  const std::atomic_bool& cancel);

std::unique_ptr<FtpSession> MakeFakeFtpSession(const std::wstring& root);
std::unique_ptr<FtpSession> MakeCurlFtpSession(const keel::app::FtpConnection& conn,
                                               const std::wstring& password);

} // namespace keel::net