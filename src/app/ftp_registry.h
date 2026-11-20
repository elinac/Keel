// ftp_registry.h - pulse:ftp: connections and folder listings.
#pragma once
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "ftp_connections.h"
#include "server_address.h"
#include "../fs/fs_enum.h"
#include "../net/ftp_session.h"

namespace pulse::app {

// What the network page shows for a saved connection. No control connection is kept (each
// operation logs in on its own), so this is the outcome of the latest operation.
enum class FtpStatus : uint8_t { NotConnected, Online, Failed };

// What navigating to a pulse:ftp: path needs first.
enum class FtpOpenState : uint8_t {
    Ready,         // credentials known (or anonymous): list it
    NeedsConnect,  // record exists, no password this session: show the connect dialog
    Missing,       // id is not in ftp_connections.json
};

struct FtpSaveRequest {
    FtpConnection connection;  // id is recomputed from host / port / security / user
    std::wstring password;     // empty keeps whatever is already known for the record
    bool remember_password = false;
    std::wstring replace_id;   // the record being edited; removed when its identity changed
};

class FtpRegistry {
public:
    static FtpRegistry& Instance();

    void Start();
    // Match or create a connection for a parsed ftp:// / ftps:// address.
    // Writes ftp_connections.json. Returns the pulse:ftp: navigation path.
    // When needs_password is set true, the caller must show the connect dialog.
    std::optional<std::wstring> OpenAddress(const ServerAddress& address, bool* needs_password);

    // UI thread, cheap: records for the network page and the connect dialog.
    std::vector<FtpConnection> List();
    std::optional<FtpConnection> Find(const std::wstring& id);
    std::optional<FtpConnection> FindForAddress(const ServerAddress& address);
    FtpStatus Status(const std::wstring& id);
    bool HasSavedPassword(const std::wstring& id);
    FtpOpenState OpenState(const std::wstring& pulse_path, FtpConnection* connection = nullptr);
    // Writes the record (JSON) and the credential (only when remember_password) and keeps the
    // password in memory for this session. Returns the record id.
    std::wstring SaveConnection(const FtpSaveRequest& request);
    // Forgets the in-memory password, session and status. A saved credential stays.
    void Disconnect(const std::wstring& id);
    // Deletes the record, its saved credential and its certificate pin.
    bool Remove(const std::wstring& id);
    // Blocking (worker thread): login + PWD. An empty password uses the session or saved one.
    net::FtpProbeResult TestConnection(const FtpConnection& connection, const std::wstring& password,
                                       const std::atomic_bool& cancel);

    // Any thread: rows of a pulse:ftp: folder (fake tree when PULSE_TEST_FAKE_FTP is set).
    net::FtpError ListFolder(const std::wstring& path, std::vector<fs::DirEntry>& out,
                             const std::function<bool()>& cancelled);
    net::FtpError Download(const std::wstring& remote_file, const std::wstring& local_path,
                           const std::function<bool()>& cancelled);
    net::FtpError Download(const std::wstring& remote_file, const std::wstring& local_path,
                           const std::function<bool()>& cancelled, const net::FtpProgressSink& progress);
    net::FtpError Upload(const std::wstring& local_file, const std::wstring& remote_file,
                         const std::function<bool()>& cancelled);
    net::FtpError Upload(const std::wstring& local_file, const std::wstring& remote_file,
                         const std::function<bool()>& cancelled, const net::FtpProgressSink& progress);
    net::FtpError Quote(const std::wstring& anchor_path, const std::vector<std::string>& commands,
                        std::string& server_reply, const std::function<bool()>& cancelled);
    net::FtpError Rename(const std::wstring& from, const std::wstring& to,
                         const std::function<bool()>& cancelled);
    net::FtpError Delete(const std::wstring& path, const std::function<bool()>& cancelled);
    net::FtpError MakeDirectory(const std::wstring& path, const std::function<bool()>& cancelled);
    // Tests only: route every path to this (non-owning) session; nullptr restores normal lookup.
    void SetSessionForTest(net::FtpSession* session);
    // Tests only: keep ftp_connections.json out of the user's profile; resets all loaded state.
    void SetConfigPathForTest(const std::wstring& path);

private:
    FtpRegistry() = default;
    net::FtpSession* SessionForPath(const std::wstring& pulse_path);
    bool PasswordFor(const FtpConnection& conn, std::wstring& user, std::wstring& password);
    void NoteResult(const std::wstring& pulse_path, net::FtpError error);
    void RetireSessionUnlocked(const std::wstring& id);
    void LoadUnlocked();
    void SaveUnlocked();
    std::wstring ConfigPath() const;
    std::wstring config_path_override_;

    std::mutex mutex_;
    bool loaded_ = false;
    FtpConnections connections_;
    std::wstring fake_root_;
    net::FtpSession* test_session_ = nullptr;
    std::unique_ptr<net::FtpSession> fake_session_;
    std::unordered_map<std::wstring, std::unique_ptr<net::FtpSession>> curl_sessions_;
    // Dropped sessions stay alive: a worker may still hold the raw pointer it was handed.
    std::vector<std::unique_ptr<net::FtpSession>> retired_sessions_;
    std::unordered_map<std::wstring, std::wstring> session_passwords_;  // memory only, never written to disk
    std::unordered_map<std::wstring, FtpStatus> status_;
};

} // namespace pulse::app
